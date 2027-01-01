/* PowerShell sessions on Windows pseudo consoles (ConPTY), drawn with libvterm.
   The panel window draws the header and holds the tabs; every shell is a child "pane". */
#define _WIN32_WINNT 0x0A00
#define NTDDI_VERSION 0x0A000006
#include <windows.h>
#include <imm.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#undef small /* windows.h defines it as char; vterm.h has a field of that name */
#include "vterm.h"
#include "terminal.h"
#include "ui.h"
#include "errline.h"
#include "palette.h" /* WM_APP_JUMP */

#define HEAD 30 /* tab strip, as tall as the editor's; drag it to resize */
#define PAD 10  /* left and right margin inside a pane */
#define GAP 5   /* between split panes */
#define MAX_TABS 8
#define MAX_SPLIT 3
#define TERM_BG RGB(25, 28, 33)  /* the current tab and the shell */
#define STRIP_BG RGB(35, 38, 46) /* behind the tabs */
#define LINE_COLOR RGB(46, 50, 60)
#define HISTORY 2000 /* lines kept above the screen */
#define COLS_MAX 500
#define BUF_SIZE 65536
#define MSG_DATA (WM_APP + 1)
#define MSG_CLOSE (WM_APP + 2) /* to the panel: lParam = pane to close */
#define TIMER_DRAIN 1
#define TIMER_ALIVE 2

typedef struct
{
    int n;
    VTermScreenCell cells[1];
} Line;

typedef struct
{
    HWND hwnd;
    int rows, cols;

    /* the shell */
    HPCON pc;
    HANDLE in, out, process, thread;
    int exited;
    wchar_t startDir[MAX_PATH];

    /* bytes from the reader thread, waiting for the window */
    CRITICAL_SECTION lock;
    char buf[BUF_SIZE];
    int len, posted;
    volatile LONG closing;

    /* the screen */
    VTerm *vt;
    VTermScreen *screen;
    VTermPos cursor;
    int cursorOn, alt;
    Line *hist[HISTORY];
    int total, count; /* lines ever pushed / lines still kept */
    int scroll;       /* lines scrolled back from the bottom */

    /* selection, as (line number, column) */
    int hasSel, selecting, swallow;
    int aLine, aCol, bLine, bCol;
    WCHAR high;
    int inside, onClose; /* the mouse, for the close button of a split pane */
} Term;

typedef struct
{
    Term *pane[MAX_SPLIT];
    double share[MAX_SPLIT]; /* of the width; the sum is 1 */
    int n, focus, number;
} Tab;

enum
{
    HIT_NONE,
    HIT_TAB,
    HIT_TABCLOSE,
    HIT_NEW,
    HIT_SPLIT,
    HIT_HIDE
};

static HWND g_panel, g_parent;
static HINSTANCE g_inst;
static HFONT g_font, g_bold, g_wide, g_mark;
static int g_cw = 8, g_ch = 18;
static Tab g_tabs[MAX_TABS];
static int g_count, g_cur, g_number;
static int g_hot, g_hotIndex; /* header part under the mouse */
static int g_resizing, g_split = -1;

static void Select(int t);
static void Start(Term *s, const wchar_t *dir);

/* ---------- history ---------- */

static void ClearHistory(Term *s)
{
    int i;
    for (i = 0; i < HISTORY; i++)
    {
        free(s->hist[i]);
        s->hist[i] = NULL;
    }
    s->count = s->scroll = s->hasSel = 0;
}

static int PushLine(int cols, const VTermScreenCell *cells, void *user)
{
    Line *line = (Line *)malloc(sizeof(Line) + cols * sizeof(VTermScreenCell));
    Term *s = (Term *)user;
    if (!line)
        return 0;
    line->n = cols;
    memcpy(line->cells, cells, cols * sizeof(VTermScreenCell));
    free(s->hist[s->total % HISTORY]);
    s->hist[s->total % HISTORY] = line;
    s->total++;
    if (s->count < HISTORY)
        s->count++;
    if (s->scroll && s->scroll < s->count)
        s->scroll++; /* keep showing the same lines */
    return 1;
}

static int HistoryCleared(void *user)
{
    ClearHistory((Term *)user);
    return 1;
}

static int MoveCursor(VTermPos pos, VTermPos old, int visible, void *user)
{
    Term *s = (Term *)user;
    (void)old, (void)visible;
    s->cursor = pos;
    return 1;
}

static int TermProp(VTermProp prop, VTermValue *val, void *user)
{
    Term *s = (Term *)user;
    if (prop == VTERM_PROP_CURSORVISIBLE)
        s->cursorOn = val->boolean;
    else if (prop == VTERM_PROP_ALTSCREEN)
    {
        s->alt = val->boolean;
        s->scroll = s->hasSel = 0;
    }
    return 1;
}

static const VTermScreenCallbacks CALLBACKS = {
    .movecursor = MoveCursor,
    .settermprop = TermProp,
    .sb_pushline = PushLine,
    .sb_clear = HistoryCleared,
};

/* line numbers below s->total are history, the rest is the screen */
static int GetCell(Term *s, int line, int col, VTermScreenCell *cell)
{
    VTermPos pos;
    if (line >= s->total)
    {
        pos.row = line - s->total;
        pos.col = col;
        return pos.row < s->rows && vterm_screen_get_cell(s->screen, pos, cell);
    }
    if (line < s->total - s->count || col >= s->hist[line % HISTORY]->n)
        return 0;
    *cell = s->hist[line % HISTORY]->cells[col];
    return 1;
}

/* ---------- the shell ---------- */

static void Send(Term *s, const char *bytes, size_t len)
{
    DWORD done;
    if (s->in && !s->exited)
        WriteFile(s->in, bytes, (DWORD)len, &done, NULL);
}

static void Output(const char *bytes, size_t len, void *user)
{
    Send((Term *)user, bytes, len);
}

static DWORD WINAPI Reader(void *arg)
{
    char chunk[4096];
    DWORD n;
    Term *s = (Term *)arg;
    while (ReadFile(s->out, chunk, sizeof(chunk), &n, NULL) && n)
    {
        /* wait while the window is behind; drop everything while closing */
        while (!s->closing)
        {
            EnterCriticalSection(&s->lock);
            if (s->len + (int)n <= BUF_SIZE)
            {
                memcpy(s->buf + s->len, chunk, n);
                s->len += n;
                if (!s->posted)
                    s->posted = PostMessageW(s->hwnd, MSG_DATA, 0, 0);
                LeaveCriticalSection(&s->lock);
                break;
            }
            LeaveCriticalSection(&s->lock);
            Sleep(2);
        }
    }
    return 0;
}

static void Drain(Term *s)
{
    static char data[BUF_SIZE];
    int n;
    EnterCriticalSection(&s->lock);
    n = s->len;
    memcpy(data, s->buf, n);
    s->len = s->posted = 0;
    LeaveCriticalSection(&s->lock);
    if (n && s->vt)
    {
        vterm_input_write(s->vt, data, n);
        InvalidateRect(s->hwnd, NULL, FALSE);
    }
}

static void StopShell(Term *s)
{
    InterlockedExchange(&s->closing, 1);
    if (s->pc)
        ClosePseudoConsole(s->pc); /* ends the programs in it */
    if (s->thread)
    {
        if (WaitForSingleObject(s->thread, 2000) == WAIT_TIMEOUT)
        {
            CancelSynchronousIo(s->thread);
            WaitForSingleObject(s->thread, 1000);
        }
        CloseHandle(s->thread);
    }
    if (s->in)
        CloseHandle(s->in);
    if (s->out)
        CloseHandle(s->out);
    if (s->process)
        CloseHandle(s->process);
    s->pc = NULL;
    s->thread = s->in = s->out = s->process = NULL;
    s->len = s->posted = 0;
    InterlockedExchange(&s->closing, 0);
}

static int StartShell(Term *s, const wchar_t *dir)
{
    HANDLE inRead = NULL, outWrite = NULL;
    STARTUPINFOEXW si = {0};
    PROCESS_INFORMATION pi = {0};
    wchar_t cmd[] = L"powershell.exe -NoLogo";
    SIZE_T size = 0;
    COORD dim = {(SHORT)s->cols, (SHORT)s->rows};
    int ok = 0;

    if (!CreatePipe(&inRead, &s->in, NULL, 0) || !CreatePipe(&s->out, &outWrite, NULL, 0) ||
        FAILED(CreatePseudoConsole(dim, inRead, outWrite, 0, &s->pc)))
        goto done;
    si.StartupInfo.cb = sizeof(si);
    /* without this the shell could write to our own standard handles */
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    InitializeProcThreadAttributeList(NULL, 1, 0, &size);
    si.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)malloc(size);
    if (!si.lpAttributeList || !InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &size))
        goto done;
    if (UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
                                  s->pc, sizeof(s->pc), NULL, NULL))
    {
        SetConsoleCtrlHandler(NULL, FALSE); /* the shell must receive Ctrl+C */
        ok = CreateProcessW(NULL, cmd, NULL, NULL, FALSE, EXTENDED_STARTUPINFO_PRESENT, NULL,
                            dir[0] ? dir : NULL, &si.StartupInfo, &pi);
    }
    DeleteProcThreadAttributeList(si.lpAttributeList);
done:
    free(si.lpAttributeList);
    if (inRead)
        CloseHandle(inRead);
    if (outWrite)
        CloseHandle(outWrite);
    if (ok)
    {
        CloseHandle(pi.hThread);
        s->process = pi.hProcess;
        s->thread = CreateThread(NULL, 0, Reader, s, 0, NULL);
        ok = s->thread != NULL;
    }
    if (!ok)
        StopShell(s);
    return ok;
}

static void SetColors(Term *s)
{
    static const COLORREF ansi[16] = {
        RGB(63, 68, 81), RGB(224, 108, 117), RGB(152, 195, 121), RGB(229, 192, 123),
        RGB(97, 175, 239), RGB(198, 120, 221), RGB(86, 182, 194), RGB(200, 204, 212),
        RGB(110, 117, 133), RGB(255, 123, 134), RGB(177, 225, 140), RGB(255, 214, 140),
        RGB(128, 195, 255), RGB(222, 140, 245), RGB(110, 210, 222), RGB(240, 242, 245)};
    VTermState *state = vterm_obtain_state(s->vt);
    VTermColor fg, bg, c;
    int i;
    for (i = 0; i < 16; i++)
    {
        vterm_color_rgb(&c, GetRValue(ansi[i]), GetGValue(ansi[i]), GetBValue(ansi[i]));
        vterm_state_set_palette_color(state, i, &c);
    }
    vterm_color_rgb(&fg, 212, 212, 212);
    vterm_color_rgb(&bg, GetRValue(TERM_BG), GetGValue(TERM_BG), GetBValue(TERM_BG));
    vterm_screen_set_default_colors(s->screen, &fg, &bg);
}

static void Start(Term *s, const wchar_t *dir)
{
    const char *fail = "PowerShell を起動できませんでした。Enter で再試行します。\r\n";
    StopShell(s);
    ClearHistory(s);
    if (s->vt)
        vterm_free(s->vt);
    s->vt = vterm_new(s->rows, s->cols);
    vterm_set_utf8(s->vt, 1);
    vterm_output_set_callback(s->vt, Output, s);
    s->screen = vterm_obtain_screen(s->vt);
    vterm_screen_set_callbacks(s->screen, &CALLBACKS, s);
    vterm_screen_enable_altscreen(s->screen, 1);
    SetColors(s);
    vterm_screen_reset(s->screen, 1);
    s->cursorOn = 1;
    s->alt = 0;
    if (dir != s->startDir)
        wcscpy_s(s->startDir, MAX_PATH, dir);
    s->exited = !StartShell(s, s->startDir);
    if (s->exited)
        vterm_input_write(s->vt, fail, strlen(fail));
    InvalidateRect(s->hwnd, NULL, FALSE);
}

static void Resize(Term *s)
{
    RECT r;
    int rows, cols;
    GetClientRect(s->hwnd, &r);
    cols = (r.right - PAD * 2) / g_cw;
    rows = r.bottom / g_ch;
    cols = cols < 10 ? 10 : cols > COLS_MAX ? COLS_MAX
                                            : cols;
    rows = rows < 2 ? 2 : rows;
    if (rows == s->rows && cols == s->cols)
        return;
    s->rows = rows;
    s->cols = cols;
    s->hasSel = 0;
    if (s->vt)
        vterm_set_size(s->vt, rows, cols);
    if (s->pc)
    {
        COORD dim = {(SHORT)cols, (SHORT)rows};
        ResizePseudoConsole(s->pc, dim);
    }
}

/* ---------- drawing ---------- */

static void Fill(HDC dc, int x, int y, int w, int h, COLORREF color)
{
    RECT r = {x, y, x + w, y + h};
    SetBkColor(dc, color);
    ExtTextOutW(dc, 0, 0, ETO_OPAQUE, &r, NULL, 0, NULL);
}

static COLORREF Rgb(Term *s, VTermColor c)
{
    vterm_screen_convert_color_to_rgb(s->screen, &c);
    return RGB(c.rgb.red, c.rgb.green, c.rgb.blue);
}

static int Selected(Term *s, int line, int col)
{
    int l0 = s->aLine, c0 = s->aCol, l1 = s->bLine, c1 = s->bCol;
    if (!s->hasSel)
        return 0;
    if (l0 > l1 || (l0 == l1 && c0 > c1))
        l0 = s->bLine, c0 = s->bCol, l1 = s->aLine, c1 = s->aCol;
    return (line > l0 || (line == l0 && col >= c0)) && (line < l1 || (line == l1 && col <= c1));
}

static int Utf16(const VTermScreenCell *cell, wchar_t *out)
{
    int i, n = 0;
    for (i = 0; i < VTERM_MAX_CHARS_PER_CELL && cell->chars[i]; i++)
    {
        unsigned c = cell->chars[i];
        if (c > 0xFFFF)
        {
            c -= 0x10000;
            out[n++] = (wchar_t)(0xD800 + (c >> 10));
            out[n++] = (wchar_t)(0xDC00 + (c & 0x3FF));
        }
        else
            out[n++] = (wchar_t)c;
    }
    return n;
}

static void DrawScreen(Term *s, HDC dc)
{
    int row, col;
    VTermScreenCell cell;
    for (row = 0; row < s->rows; row++)
    {
        int line = s->total - s->scroll + row, y = row * g_ch;
        /* backgrounds first, so that no glyph is cut by the next cell */
        for (col = 0; col < s->cols; col++)
        {
            COLORREF bg;
            if (!GetCell(s, line, col, &cell))
                continue;
            bg = Rgb(s, cell.attrs.reverse ? cell.fg : cell.bg);
            if (Selected(s, line, col))
                bg = RGB(38, 79, 120);
            if (bg != TERM_BG)
                Fill(dc, PAD + col * g_cw, y, g_cw * (cell.width ? cell.width : 1), g_ch, bg);
        }
        SetBkMode(dc, TRANSPARENT);
        for (col = 0; col < s->cols; col++)
        {
            wchar_t text[VTERM_MAX_CHARS_PER_CELL * 2];
            int n, x = PAD + col * g_cw;
            if (!GetCell(s, line, col, &cell) || cell.chars[0] == (uint32_t)-1 || cell.attrs.conceal)
                continue;
            n = Utf16(&cell, text);
            if (!n)
                continue;
            SelectObject(dc, cell.width > 1 ? g_wide : cell.attrs.bold ? g_bold
                                                                       : g_font);
            SetTextColor(dc, Rgb(s, cell.attrs.reverse ? cell.bg : cell.fg));
            ExtTextOutW(dc, x, y + 1, 0, NULL, text, n, NULL);
            if (cell.attrs.underline)
                Fill(dc, x, y + g_ch - 2, g_cw * cell.width, 1, Rgb(s, cell.fg));
        }
        SetBkMode(dc, OPAQUE);
    }
}

/* drawn with lines: a font glyph does not sit in the middle of its box */
static void Stroke(HDC dc, int x0, int y0, int x1, int y1)
{
    MoveToEx(dc, x0, y0, NULL);
    LineTo(dc, x1, y1);
}

static void Button(HDC dc, int what, int cx, int cy, int half, int hot)
{
    if (hot)
        Fill(dc, cx - half, cy - half, half * 2 + 1, half * 2 + 1, RGB(52, 57, 68));
    SelectObject(dc, GetStockObject(DC_PEN));
    SetDCPenColor(dc, hot ? RGB(240, 242, 245) : RGB(150, 155, 165));
    switch (what) /* the end point of a line is not drawn */
    {
    case HIT_TABCLOSE:
        Stroke(dc, cx - 4, cy - 4, cx + 5, cy + 5);
        Stroke(dc, cx + 4, cy - 4, cx - 5, cy + 5);
        break;
    case HIT_NEW:
        Stroke(dc, cx - 5, cy, cx + 6, cy);
        Stroke(dc, cx, cy - 5, cx, cy + 6);
        break;
    case HIT_SPLIT:
        Stroke(dc, cx - 6, cy - 5, cx + 6, cy - 5);
        Stroke(dc, cx + 6, cy - 5, cx + 6, cy + 5);
        Stroke(dc, cx + 6, cy + 5, cx - 6, cy + 5);
        Stroke(dc, cx - 6, cy + 5, cx - 6, cy - 5);
        Stroke(dc, cx, cy - 5, cx, cy + 5);
        break;
    case HIT_HIDE: /* a chevron pointing down */
        Stroke(dc, cx - 5, cy - 2, cx, cy + 3);
        Stroke(dc, cx, cy + 3, cx + 6, cy - 3);
        break;
    }
}

/* the tab that holds a pane */
static Tab *Owner(const Term *s, int *index)
{
    int t, i;
    for (t = 0; t < s->count; t++)
        for (i = 0; i < g_tabs[t].n; i++)
            if (g_tabs[t].pane[i] == s)
            {
                if (index)
                    *index = i;
                return &g_tabs[t];
            }
    return NULL;
}

static void PaintPane(Term *s)
{
    PAINTSTRUCT ps;
    HDC screen = BeginPaint(s->hwnd, &ps), dc;
    RECT r;
    HBITMAP bmp;
    HGDIOBJ oldBmp, oldFont;
    Tab *tab = Owner(s, NULL);

    GetClientRect(s->hwnd, &r);
    dc = CreateCompatibleDC(screen);
    bmp = CreateCompatibleBitmap(screen, r.right, r.bottom);
    oldBmp = SelectObject(dc, bmp);
    oldFont = SelectObject(dc, g_font);
    Fill(dc, 0, 0, r.right, r.bottom, TERM_BG);
    if (s->vt)
    {
        DrawScreen(s, dc);
        if (s->cursorOn && !s->scroll && !s->exited)
        {
            int x = PAD + s->cursor.col * g_cw, y = s->cursor.row * g_ch;
            if (GetFocus() == s->hwnd)
                Fill(dc, x, y + 1, 2, g_ch - 2, RGB(220, 220, 220));
            else
                Fill(dc, x, y + g_ch - 2, g_cw, 1, RGB(130, 135, 145));
        }
    }
    if (tab && tab->n > 1 && s->inside)
    {
        Fill(dc, r.right - 24, 1, 21, 21, TERM_BG);
        Button(dc, HIT_TABCLOSE, r.right - 14, 11, 10, s->onClose);
    }
    BitBlt(screen, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
    EndPaint(s->hwnd, &ps);
}

/* ---------- clipboard and input ---------- */

static void Copy(Term *s)
{
    int l0 = s->aLine < s->bLine ? s->aLine : s->bLine;
    int l1 = s->aLine < s->bLine ? s->bLine : s->aLine;
    int line, col, n = 0, keep;
    VTermScreenCell cell;
    HGLOBAL mem;
    wchar_t *out;

    if (!s->hasSel)
        return;
    mem = GlobalAlloc(GMEM_MOVEABLE,
                      (size_t)(l1 - l0 + 1) * (s->cols * VTERM_MAX_CHARS_PER_CELL * 2 + 2) * sizeof(wchar_t) + 2);
    if (!mem)
        return;
    out = (wchar_t *)GlobalLock(mem);
    for (line = l0; line <= l1; line++)
    {
        keep = n;
        for (col = 0; col < s->cols; col++)
        {
            int len;
            if (!Selected(s, line, col) || !GetCell(s, line, col, &cell) || cell.chars[0] == (uint32_t)-1)
                continue;
            len = Utf16(&cell, out + n);
            if (!len)
                out[n++] = L' ';
            else
            {
                n += len;
                if (cell.chars[0] != ' ')
                    keep = n;
            }
        }
        n = keep; /* no trailing spaces */
        if (line < l1)
        {
            out[n++] = L'\r';
            out[n++] = L'\n';
        }
    }
    out[n] = 0;
    GlobalUnlock(mem);
    if (OpenClipboard(s->hwnd))
    {
        EmptyClipboard();
        if (SetClipboardData(CF_UNICODETEXT, mem))
            mem = NULL;
        CloseClipboard();
    }
    if (mem)
        GlobalFree(mem);
}

static void SendText(Term *s, const wchar_t *text, int len)
{
    int bytes = WideCharToMultiByte(CP_UTF8, 0, text, len, NULL, 0, NULL, NULL);
    char *utf8 = bytes > 0 ? (char *)malloc(bytes) : NULL;
    if (!utf8)
        return;
    WideCharToMultiByte(CP_UTF8, 0, text, len, utf8, bytes, NULL, NULL);
    Send(s, utf8, bytes);
    free(utf8);
}

static void Paste(Term *s)
{
    HANDLE mem;
    const wchar_t *src;
    wchar_t *text;
    int i, n = 0;

    if (!s->vt || !OpenClipboard(s->hwnd))
        return;
    mem = GetClipboardData(CF_UNICODETEXT);
    src = mem ? (const wchar_t *)GlobalLock(mem) : NULL;
    if (src)
    {
        text = (wchar_t *)malloc((wcslen(src) + 1) * sizeof(wchar_t));
        if (text)
        {
            /* a terminal expects Enter (CR) between lines */
            for (i = 0; src[i]; i++)
                if (src[i] != L'\n')
                    text[n++] = src[i];
                else if (!i || src[i - 1] != L'\r')
                    text[n++] = L'\r';
            vterm_keyboard_start_paste(s->vt);
            SendText(s, text, n);
            vterm_keyboard_end_paste(s->vt);
            free(text);
        }
        GlobalUnlock(mem);
    }
    CloseClipboard();
    s->scroll = 0;
}

static void Scroll(Term *s, int lines)
{
    if (s->alt)
        return;
    s->scroll += lines;
    s->scroll = s->scroll < 0 ? 0 : s->scroll > s->count ? s->count
                                                         : s->scroll;
    InvalidateRect(s->hwnd, NULL, FALSE);
}

static void KeyDown(Term *s, WPARAM vk)
{
    int ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    VTermModifier mod = (VTermModifier)((shift ? VTERM_MOD_SHIFT : 0) | (ctrl ? VTERM_MOD_CTRL : 0));
    VTermKey key = VTERM_KEY_NONE;

    s->swallow = 0;
    if (!s->vt)
        return;
    if (ctrl && shift && (vk == '5' || vk == 'W'))
    {
        s->swallow = 1;
        if (vk == '5')
            SendMessageW(g_parent, WM_APP_TERM, TERM_SPLIT, 0);
        else
            PostMessageW(g_panel, MSG_CLOSE, 0, (LPARAM)s->hwnd);
        return;
    }
    if (ctrl && (vk == VK_PRIOR || vk == VK_NEXT) && g_count > 1)
    {
        Select((g_cur + (vk == VK_NEXT ? 1 : g_count - 1)) % g_count);
        return;
    }
    if (s->exited)
    {
        if (vk == VK_RETURN)
        {
            s->swallow = 1;
            Start(s, s->startDir);
        }
        return;
    }
    if (ctrl && ((vk == 'C' && s->hasSel) || vk == 'V'))
    {
        if (vk == 'C')
            Copy(s);
        else
            Paste(s);
        s->hasSel = 0;
        s->swallow = 1; /* the control character that follows */
        InvalidateRect(s->hwnd, NULL, FALSE);
        return;
    }
    if (shift && vk == VK_INSERT)
    {
        Paste(s);
        return;
    }
    if (shift && (vk == VK_PRIOR || vk == VK_NEXT))
    {
        Scroll(s, vk == VK_PRIOR ? s->rows - 1 : 1 - s->rows);
        return;
    }
    switch (vk)
    {
    /* sent as plain bytes: the shell does not read libvterm's modified forms */
    case VK_RETURN:
        Send(s, "\r", 1);
        break;
    case VK_TAB:
        Send(s, shift ? "\x1b[Z" : "\t", shift ? 3 : 1);
        break;
    case VK_BACK:
        Send(s, ctrl ? "\b" : "\x7f", 1);
        break;
    case VK_ESCAPE:
        Send(s, "\x1b", 1);
        break;
    case VK_UP:
        key = VTERM_KEY_UP;
        break;
    case VK_DOWN:
        key = VTERM_KEY_DOWN;
        break;
    case VK_LEFT:
        key = VTERM_KEY_LEFT;
        break;
    case VK_RIGHT:
        key = VTERM_KEY_RIGHT;
        break;
    case VK_HOME:
        key = VTERM_KEY_HOME;
        break;
    case VK_END:
        key = VTERM_KEY_END;
        break;
    case VK_PRIOR:
        key = VTERM_KEY_PAGEUP;
        break;
    case VK_NEXT:
        key = VTERM_KEY_PAGEDOWN;
        break;
    case VK_INSERT:
        key = VTERM_KEY_INS;
        break;
    case VK_DELETE:
        key = VTERM_KEY_DEL;
        break;
    default:
        if (vk >= VK_F1 && vk <= VK_F12)
            key = (VTermKey)VTERM_KEY_FUNCTION(vk - VK_F1 + 1);
        else
            return; /* characters arrive as WM_CHAR */
    }
    if (key != VTERM_KEY_NONE)
        vterm_keyboard_key(s->vt, key, mod);
    s->scroll = s->hasSel = 0;
    InvalidateRect(s->hwnd, NULL, FALSE);
}

static void Char(Term *s, WCHAR c)
{
    wchar_t pair[2];
    if (s->swallow || c == 8 || c == 9 || c == 13 || c == 27 || s->exited)
    {
        s->swallow = 0;
        return; /* handled as a key */
    }
    if (IS_HIGH_SURROGATE(c))
    {
        s->high = c;
        return;
    }
    if (IS_LOW_SURROGATE(c))
    {
        pair[0] = s->high;
        pair[1] = c;
        SendText(s, pair, 2);
    }
    else
        SendText(s, &c, 1);
    s->scroll = s->hasSel = 0;
    InvalidateRect(s->hwnd, NULL, FALSE);
}

/* the Japanese input window follows the cursor */
static void PlaceIme(Term *s)
{
    HIMC imc = ImmGetContext(s->hwnd);
    COMPOSITIONFORM form = {CFS_POINT};
    LOGFONTW lf;
    if (!imc)
        return;
    form.ptCurrentPos.x = PAD + s->cursor.col * g_cw;
    form.ptCurrentPos.y = s->cursor.row * g_ch;
    ImmSetCompositionWindow(imc, &form);
    GetObjectW(g_wide, sizeof(lf), &lf);
    ImmSetCompositionFontW(imc, &lf);
    ImmReleaseContext(s->hwnd, imc);
}

static void PointToCell(Term *s, LPARAM lp, int *line, int *col)
{
    int x = ((short)LOWORD(lp) - PAD) / g_cw, y = (short)HIWORD(lp);
    int row = y < 0 ? 0 : y / g_ch;
    row = row >= s->rows ? s->rows - 1 : row;
    *col = x < 0 ? 0 : x >= s->cols ? s->cols - 1
                                    : x;
    *line = s->total - s->scroll + row;
}

/* the text of one row; returns 1 if it is filled to the right edge (it wraps) */
static int RowText(Term *s, int line, wchar_t *out, int *n, int cap)
{
    VTermScreenCell cell;
    int col = 0, full = 0;
    while (col < s->cols && *n + 2 * VTERM_MAX_CHARS_PER_CELL < cap && GetCell(s, line, col, &cell))
    {
        int len = Utf16(&cell, out + *n);
        full = len && out[*n] != L' ';
        if (!len)
            out[*n] = L' ', len = 1;
        *n += len;
        col += cell.width > 1 ? cell.width : 1;
    }
    out[*n] = 0;
    return full;
}

static int IsFile(const wchar_t *path)
{
    DWORD a = GetFileAttributesW(path);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

/* Ctrl+click on a message: open its file at that line. Returns 0 if there is none */
static int JumpToError(Term *s, int line)
{
    wchar_t text[4096], prompt[1024], cwd[MAX_PATH], path[MAX_PATH], full[MAX_PATH];
    int first = line, last = s->total + s->rows, oldest = s->total - s->count, n, i, number;

    for (i = 0; i < 4 && first > oldest; i++, first--)
    {
        n = 0;
        if (!RowText(s, first - 1, prompt, &n, ARRAYSIZE(prompt)))
            break;
    }
    for (n = 0, i = first; i < last && i < first + 8; i++)
        if (!RowText(s, i, text, &n, ARRAYSIZE(text)))
            break;
    /* relative names: the folder in the nearest PowerShell prompt above */
    wcsncpy_s(cwd, MAX_PATH, s->startDir, _TRUNCATE);
    for (i = first - 1; i >= oldest; i--)
    {
        wchar_t *end;
        n = 0;
        RowText(s, i, prompt, &n, ARRAYSIZE(prompt));
        if (!wcsncmp(prompt, L"PS ", 3) && (end = wcschr(prompt, L'>')) != NULL)
        {
            *end = 0;
            wcsncpy_s(cwd, MAX_PATH, prompt + 3, _TRUNCATE);
            break;
        }
    }
    if (!ErrLine_Parse(text, cwd, IsFile, path, MAX_PATH, &number))
        return 0;
    n = (int)GetFullPathNameW(path, MAX_PATH, full, NULL); /* removes ".." */
    if (!n || n >= MAX_PATH)
        return 0;
    SendMessageW(GetParent(g_panel), WM_APP_JUMP, number, (LPARAM)full);
    return 1;
}

static void FocusNeighbour(Term *s, int step)
{
    int i;
    Tab *tab = Owner(s, &i);
    if (tab && i + step >= 0 && i + step < tab->n)
        SetFocus(tab->pane[i + step]->hwnd);
}

static LRESULT CALLBACK PaneProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    Term *s = (Term *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    RECT r;
    int i;
    Tab *tab;

    if (!s)
        return DefWindowProcW(hwnd, msg, wp, lp);
    switch (msg)
    {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        PaintPane(s);
        return 0;
    case WM_SIZE:
        Resize(s);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case MSG_DATA:
        SetTimer(hwnd, TIMER_DRAIN, 10, NULL); /* timers never starve the keyboard */
        return 0;
    case WM_TIMER:
        if (wp == TIMER_DRAIN)
        {
            KillTimer(hwnd, TIMER_DRAIN);
            Drain(s);
        }
        else if (!s->exited && s->process && WaitForSingleObject(s->process, 0) == WAIT_OBJECT_0)
        {
            const char *bye = "\r\n[終了しました。Enter で再起動します]\r\n";
            DWORD code = 1;
            GetExitCodeProcess(s->process, &code);
            Drain(s);
            s->exited = 1;
            if (!code) /* "exit" closes the pane; a failure stays readable */
                PostMessageW(g_panel, MSG_CLOSE, 0, (LPARAM)hwnd);
            vterm_input_write(s->vt, bye, strlen(bye));
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_SETFOCUS:
        tab = Owner(s, &i);
        if (tab)
            tab->focus = i;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_KILLFOCUS:
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTALLKEYS;
    case WM_KEYDOWN:
        KeyDown(s, wp);
        return 0;
    case WM_SYSKEYDOWN:
        if (wp == VK_LEFT || wp == VK_RIGHT)
        {
            FocusNeighbour(s, wp == VK_LEFT ? -1 : 1);
            return 0;
        }
        break;
    case WM_CHAR:
        Char(s, (WCHAR)wp);
        return 0;
    case WM_IME_STARTCOMPOSITION:
        PlaceIme(s);
        break;
    case WM_MOUSEWHEEL:
        Scroll(s, GET_WHEEL_DELTA_WPARAM(wp) * 3 / WHEEL_DELTA);
        return 0;
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(NULL, s->onClose ? IDC_ARROW : IDC_IBEAM));
        return TRUE;
    case WM_LBUTTONDOWN:
        SetFocus(hwnd);
        if (s->onClose)
        {
            PostMessageW(g_panel, MSG_CLOSE, 0, (LPARAM)hwnd);
            return 0;
        }
        if (wp & MK_CONTROL)
        {
            int line, col;
            PointToCell(s, lp, &line, &col);
            if (JumpToError(s, line))
                return 0;
        }
        s->selecting = 1;
        s->hasSel = 0;
        PointToCell(s, lp, &s->aLine, &s->aCol);
        InvalidateRect(hwnd, NULL, FALSE);
        SetCapture(hwnd);
        return 0;
    case WM_MOUSEMOVE:
    {
        TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
        int on;
        if (s->selecting)
        {
            PointToCell(s, lp, &s->bLine, &s->bCol);
            s->hasSel = s->bLine != s->aLine || s->bCol != s->aCol;
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        GetClientRect(hwnd, &r);
        tab = Owner(s, NULL);
        on = tab && tab->n > 1 && (short)HIWORD(lp) < 22 && (short)LOWORD(lp) >= r.right - 24;
        if (!s->inside || on != s->onClose)
        {
            s->inside = 1;
            s->onClose = on;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        TrackMouseEvent(&track);
        return 0;
    }
    case WM_MOUSELEAVE:
        s->inside = s->onClose = 0;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_LBUTTONUP:
        if (s->selecting)
            ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        s->selecting = 0;
        return 0;
    case WM_RBUTTONUP:
        SetFocus(hwnd);
        if (s->hasSel)
            Copy(s);
        else
            Paste(s);
        s->hasSel = 0;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        StopShell(s);
        ClearHistory(s);
        if (s->vt)
            vterm_free(s->vt);
        DeleteCriticalSection(&s->lock);
        free(s);
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* ---------- panel: tabs and split ---------- */

/* places every pane, also in hidden tabs, so that all shells know their size */
static void Arrange(void)
{
    RECT r;
    int t, i;
    GetClientRect(g_panel, &r);
    for (t = 0; t < g_count; t++)
    {
        Tab *tab = &g_tabs[t];
        int room = r.right - 1 - GAP * (tab->n - 1), x = 1;
        double sum = 0;
        for (i = 0; i < tab->n; i++)
        {
            int end, w;
            sum += tab->share[i];
            end = i == tab->n - 1 ? room : (int)(room * sum);
            w = 1 + i * GAP + end - x;
            MoveWindow(tab->pane[i]->hwnd, x, HEAD, w, r.bottom - HEAD, TRUE);
            ShowWindow(tab->pane[i]->hwnd, t == g_cur ? SW_SHOW : SW_HIDE);
            x += w + GAP;
        }
    }
    InvalidateRect(g_panel, NULL, FALSE);
}

static void FocusCurrent(void)
{
    if (g_count)
        SetFocus(g_tabs[g_cur].pane[g_tabs[g_cur].focus]->hwnd);
}

static void Select(int t)
{
    g_cur = t;
    Arrange();
    FocusCurrent();
}

static Term *NewPane(void)
{
    Term *s = (Term *)calloc(1, sizeof(Term));
    if (!s)
        return NULL;
    InitializeCriticalSection(&s->lock);
    s->rows = 10;
    s->cols = 80;
    s->hwnd = CreateWindowExW(0, L"PromEditorTermPane", L"", WS_CHILD, 0, 0, 0, 0,
                              g_panel, NULL, g_inst, NULL);
    if (!s->hwnd)
    {
        DeleteCriticalSection(&s->lock);
        free(s);
        return NULL;
    }
    SetWindowLongPtrW(s->hwnd, GWLP_USERDATA, (LONG_PTR)s);
    return s;
}

/* the pane has its place already, so the shell starts with the right size */
static void Launch(Term *s, const wchar_t *dir)
{
    wchar_t home[MAX_PATH] = L"";
    if (!dir)
    {
        GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH);
        dir = home;
    }
    Start(s, dir);
    SetTimer(s->hwnd, TIMER_ALIVE, 200, NULL);
    SetFocus(s->hwnd);
}

void Terminal_New(const wchar_t *dir)
{
    Term *s;
    Tab *tab;
    if (g_count >= MAX_TABS || !(s = NewPane()))
    {
        MessageBeep(0);
        return;
    }
    if (!g_count)
        g_number = 0;
    tab = &g_tabs[g_count];
    memset(tab, 0, sizeof(*tab));
    tab->pane[0] = s;
    tab->share[0] = 1;
    tab->n = 1;
    tab->number = ++g_number;
    g_cur = g_count++;
    Arrange();
    Launch(s, dir);
}

/* a new pane to the right of the focused one; all get the same width */
void Terminal_Split(const wchar_t *dir)
{
    Term *s;
    Tab *tab;
    int i, at;
    if (!g_count)
    {
        Terminal_New(dir);
        return;
    }
    tab = &g_tabs[g_cur];
    if (tab->n >= MAX_SPLIT || !(s = NewPane()))
    {
        MessageBeep(0);
        return;
    }
    at = tab->focus + 1;
    for (i = tab->n; i > at; i--)
        tab->pane[i] = tab->pane[i - 1];
    tab->pane[at] = s;
    tab->n++;
    tab->focus = at;
    for (i = 0; i < tab->n; i++)
        tab->share[i] = 1.0 / tab->n;
    Arrange();
    Launch(s, dir);
}

/* takes a pane out of its tab and ends its shell */
static void ClosePane(int t, int i)
{
    Tab *tab = &g_tabs[t];
    HWND hwnd = tab->pane[i]->hwnd;
    int k;
    double share = tab->share[i];

    for (k = i; k < tab->n - 1; k++)
    {
        tab->pane[k] = tab->pane[k + 1];
        tab->share[k] = tab->share[k + 1];
    }
    tab->n--;
    if (tab->n)
    {
        tab->share[i ? i - 1 : 0] += share;
        if (tab->focus > i || tab->focus >= tab->n)
            tab->focus--;
    }
    else
    {
        memmove(tab, tab + 1, (g_count - t - 1) * sizeof(Tab));
        g_count--;
        if (g_cur > t || g_cur >= g_count)
            g_cur = g_cur ? g_cur - 1 : 0;
    }
    DestroyWindow(hwnd);
}

/* after closing: show what is left, or hide an empty panel */
static void Closed(int hadFocus)
{
    if (!g_count)
    {
        SendMessageW(g_parent, WM_APP_TERM, TERM_HIDE, 0);
        return;
    }
    Arrange();
    if (hadFocus)
        FocusCurrent();
}

static int TabWidth(int width)
{
    int w = g_count ? (width - 110) / g_count : 0;
    return w > 160 ? 160 : w < 40 ? 40
                                  : w;
}

static int HitHeader(int x, int y, int *index)
{
    RECT r;
    int w, end;
    GetClientRect(g_panel, &r);
    w = TabWidth(r.right);
    end = 1 + g_count * w;
    *index = 0;
    if (y < 0 || y >= HEAD)
        return HIT_NONE;
    if (x >= r.right - 32)
        return HIT_HIDE;
    if (x >= r.right - 60)
        return HIT_SPLIT;
    if (x >= 1 && x < end)
    {
        *index = (x - 1) / w;
        return x >= 1 + (*index + 1) * w - 22 ? HIT_TABCLOSE : HIT_TAB;
    }
    return x >= end + 2 && x < end + 28 ? HIT_NEW : HIT_NONE;
}

static void PaintPanel(void)
{
    PAINTSTRUCT ps;
    HDC screen = BeginPaint(g_panel, &ps), dc;
    RECT r, t;
    HBITMAP bmp;
    HGDIOBJ oldBmp, oldFont;
    int i, w, x;

    GetClientRect(g_panel, &r);
    dc = CreateCompatibleDC(screen);
    bmp = CreateCompatibleBitmap(screen, r.right, r.bottom);
    oldBmp = SelectObject(dc, bmp);
    oldFont = SelectObject(dc, Ui_Font());
    Fill(dc, 0, 0, r.right, r.bottom, TERM_BG);
    Fill(dc, 0, 0, r.right, HEAD, STRIP_BG);
    Fill(dc, 0, HEAD - 1, r.right, 1, LINE_COLOR);
    Fill(dc, 0, 0, r.right, 1, LINE_COLOR);
    Fill(dc, 0, 0, 1, r.bottom, LINE_COLOR); /* against the tree */

    w = TabWidth(r.right);
    for (i = 0; i < g_count; i++)
    {
        wchar_t label[40];
        int hot = (g_hot == HIT_TAB || g_hot == HIT_TABCLOSE) && g_hotIndex == i;
        x = 1 + i * w;
        /* the current tab runs into the shell below it */
        if (i == g_cur)
            Fill(dc, x, 1, w - 1, HEAD - 1, TERM_BG);
        else if (hot)
            Fill(dc, x, 1, w - 1, HEAD - 2, RGB(31, 34, 41));
        Fill(dc, x + w - 1, 0, 1, HEAD, LINE_COLOR);
        if (g_tabs[i].n > 1)
            swprintf_s(label, ARRAYSIZE(label), L"PowerShell %d (%d)", g_tabs[i].number, g_tabs[i].n);
        else
            swprintf_s(label, ARRAYSIZE(label), L"PowerShell %d", g_tabs[i].number);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, i == g_cur ? RGB(255, 255, 255) : RGB(145, 149, 160));
        SelectObject(dc, g_mark);
        SetRect(&t, x + 8, 0, x + 28, HEAD);
        DrawTextW(dc, L">_", -1, &t, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
        SelectObject(dc, Ui_Font());
        SetRect(&t, x + 34, 0, x + w - (hot ? 22 : 6), HEAD);
        DrawTextW(dc, label, -1, &t, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        SetBkMode(dc, OPAQUE);
        if (hot) /* like the editor tabs */
            Button(dc, HIT_TABCLOSE, x + w - 13, 15, 8, g_hot == HIT_TABCLOSE);
    }
    Button(dc, HIT_NEW, 1 + g_count * w + 17, 15, 11, g_hot == HIT_NEW);
    Button(dc, HIT_SPLIT, r.right - 46, 15, 11, g_hot == HIT_SPLIT);
    Button(dc, HIT_HIDE, r.right - 18, 15, 11, g_hot == HIT_HIDE);
    /* lines between split panes */
    if (g_count)
        for (i = 0; i < g_tabs[g_cur].n - 1; i++)
        {
            GetWindowRect(g_tabs[g_cur].pane[i]->hwnd, &t);
            MapWindowPoints(NULL, g_panel, (POINT *)&t, 2);
            Fill(dc, t.right + GAP / 2, HEAD, 1, r.bottom - HEAD, LINE_COLOR);
        }
    BitBlt(screen, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
    EndPaint(g_panel, &ps);
}

/* which split line is at x, or -1 */
static int HitSplit(int x, int y)
{
    int i;
    RECT t;
    if (!g_count || y < HEAD)
        return -1;
    for (i = 0; i < g_tabs[g_cur].n - 1; i++)
    {
        GetWindowRect(g_tabs[g_cur].pane[i]->hwnd, &t);
        MapWindowPoints(NULL, g_panel, (POINT *)&t, 2);
        if (x >= t.right && x < t.right + GAP)
            return i;
    }
    return -1;
}

static void DragSplit(int x)
{
    Tab *tab = &g_tabs[g_cur];
    RECT r, t;
    double room, pair, left, min;
    GetClientRect(g_panel, &r);
    GetWindowRect(tab->pane[g_split]->hwnd, &t);
    MapWindowPoints(NULL, g_panel, (POINT *)&t, 2);
    room = r.right - 1 - GAP * (tab->n - 1);
    if (room <= 0)
        return;
    pair = tab->share[g_split] + tab->share[g_split + 1];
    left = (x - t.left) / room;
    min = 80 / room;
    left = left > pair - min ? pair - min : left;
    left = left < min ? min : left;
    if (left >= pair)
        return;
    tab->share[g_split] = left;
    tab->share[g_split + 1] = pair - left;
    Arrange();
}

static void Hot(int hot, int index)
{
    if (hot == g_hot && index == g_hotIndex)
        return;
    g_hot = hot;
    g_hotIndex = index;
    InvalidateRect(g_panel, NULL, FALSE);
}

static LRESULT CALLBACK PanelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    int x = (short)LOWORD(lp), y = (short)HIWORD(lp), index, hit, t, i;
    RECT r;
    POINT pt;

    switch (msg)
    {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        PaintPanel();
        return 0;
    case WM_SIZE:
        Arrange();
        return 0;
    case WM_SETFOCUS:
        FocusCurrent();
        return 0;
    case MSG_CLOSE:
        for (t = 0; t < g_count; t++)
            for (i = 0; i < g_tabs[t].n; i++)
                if (g_tabs[t].pane[i]->hwnd == (HWND)lp)
                {
                    int had = GetFocus() == (HWND)lp;
                    ClosePane(t, i);
                    Closed(had);
                    return 0;
                }
        return 0;
    case WM_SETCURSOR:
        if ((HWND)wp != hwnd)
            break;
        GetCursorPos(&pt);
        ScreenToClient(hwnd, &pt);
        SetCursor(LoadCursorW(NULL, HitSplit(pt.x, pt.y) >= 0                       ? IDC_SIZEWE
                                    : pt.y < HEAD && !HitHeader(pt.x, pt.y, &index) ? IDC_SIZENS
                                                                                    : IDC_ARROW));
        return TRUE;
    case WM_LBUTTONDOWN:
        hit = HitHeader(x, y, &index);
        if (hit == HIT_TAB)
            Select(index);
        else if (hit == HIT_TABCLOSE)
        {
            int had = Terminal_HasFocus();
            for (i = g_tabs[index].n; i > 0; i--)
                ClosePane(index, i - 1);
            Hot(HIT_NONE, 0);
            Closed(had);
        }
        else if (hit == HIT_NEW || hit == HIT_SPLIT)
            SendMessageW(g_parent, WM_APP_TERM, hit == HIT_NEW ? TERM_NEW : TERM_SPLIT, 0);
        else if (hit == HIT_HIDE)
        {
            Hot(HIT_NONE, 0); /* no leave message once hidden */
            SendMessageW(g_parent, WM_APP_TERM, TERM_HIDE, 0);
        }
        else
        {
            g_split = HitSplit(x, y);
            g_resizing = g_split < 0 && y < HEAD;
            if (g_resizing || g_split >= 0)
                SetCapture(hwnd);
        }
        return 0;
    case WM_MBUTTONUP:
        hit = HitHeader(x, y, &index);
        if (hit == HIT_TAB || hit == HIT_TABCLOSE)
        {
            int had = Terminal_HasFocus();
            for (i = g_tabs[index].n; i > 0; i--)
                ClosePane(index, i - 1);
            Closed(had);
        }
        return 0;
    case WM_MOUSEMOVE:
        if (g_resizing)
        {
            GetClientRect(hwnd, &r);
            SendMessageW(g_parent, WM_APP_TERM, TERM_RESIZE, r.bottom - y);
        }
        else if (g_split >= 0)
            DragSplit(x);
        else
        {
            TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
            hit = HitHeader(x, y, &index);
            Hot(hit, index);
            TrackMouseEvent(&track);
        }
        return 0;
    case WM_MOUSELEAVE:
        Hot(HIT_NONE, 0);
        return 0;
    case WM_LBUTTONUP:
        if (g_resizing || g_split >= 0)
            ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        g_resizing = 0;
        g_split = -1;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

HWND Terminal_Create(HWND parent, HINSTANCE inst)
{
    WNDCLASSW wc = {0};
    HDC dc;
    HGDIOBJ old;
    TEXTMETRICW tm;
    SIZE size;

    wc.lpfnWndProc = PanelProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"PromEditorTerminal";
    RegisterClassW(&wc);
    wc.lpfnWndProc = PaneProc;
    wc.lpszClassName = L"PromEditorTermPane";
    RegisterClassW(&wc);
    g_inst = inst;
    g_font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                         0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
    g_bold = CreateFontW(-14, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET,
                         0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
    g_wide = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                         0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"MS Gothic");
    g_mark = CreateFontW(-11, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET,
                         0, 0, CLEARTYPE_QUALITY, 0, L"Consolas");
    dc = GetDC(NULL);
    old = SelectObject(dc, g_font);
    GetTextMetricsW(dc, &tm);
    GetTextExtentPoint32W(dc, L"0", 1, &size);
    SelectObject(dc, old);
    ReleaseDC(NULL, dc);
    g_cw = size.cx;
    g_ch = tm.tmHeight + 2;
    g_parent = parent;
    g_panel = CreateWindowExW(0, L"PromEditorTerminal", L"", WS_CHILD | WS_CLIPCHILDREN,
                              0, 0, 0, 0, parent, NULL, inst, NULL);
    return g_panel;
}

void Terminal_Start(const wchar_t *dir)
{
    if (!g_count)
        Terminal_New(dir);
}

int Terminal_HasFocus(void)
{
    HWND focus = GetFocus();
    return focus && (focus == g_panel || IsChild(g_panel, focus));
}

int Terminal_Wants(const MSG *msg)
{
    if (!IsChild(g_panel, msg->hwnd) || msg->message != WM_KEYDOWN)
        return 0;
    if (msg->wParam == VK_F5)
        return 0;
    return !(msg->wParam == VK_OEM_3 && GetKeyState(VK_CONTROL) < 0);
}

void Terminal_Shutdown(void)
{
    while (g_count)
        ClosePane(g_count - 1, g_tabs[g_count - 1].n - 1);
}