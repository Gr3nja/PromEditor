/* one file's changes, over the editor: a header and a read-only view */
#include <windows.h>
#include <windowsx.h>
#include <uxtheme.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "diffview.h"
#include "gitdiff.h"
#include "git.h"
#include "ui.h"
#include "tree.h" /* WM_APP_OPENFILE */
#include "tabs.h" /* TABS_H */
#define THEME_AREA 1
#include "theme.h"

#define HEAD_H TABS_H
#define OPEN_W 116
#define CLOSE_W 34
#define MARK_ADD 1
#define MARK_DEL 2
#define MARK_HUNK 3
#define INDIC_HUNK 8
#define BAR 10 /* the strips for our thin scroll bars */

static HWND g_view, g_text;
static CreateLexerFn g_create;
static wchar_t g_path[MAX_PATH];
static Diff g_diff;
static int g_hot;                     /* 1 open, 2 close */
static char g_commit[64], g_next[64]; /* "" for the working file */
static int g_drag;                    /* 1 the vertical bar, 2 the horizontal */

static sptr_t Sci(UINT m, uptr_t w, sptr_t l)
{
    return SendMessageW(g_text, m, w, l);
}

const wchar_t *DiffView_Path(void)
{
    return g_path;
}

static const char *Message(int status)
{
    return status == DIFF_SAME      ? "最後のコミットとの違いはありません。"
           : status == DIFF_BINARY  ? "バイナリファイルのため表示できません。"
           : status == DIFF_TOO_BIG ? "差分が大きすぎるため表示できません。"
                                    : "差分を読み込めませんでした。";
}

/* colors and margins; after Lang_Apply, which clears the styles */
static void Style(void)
{
    int i;
    Sci(SCI_SETMARGINTYPEN, 0, SC_MARGIN_RTEXT);
    Sci(SCI_SETMARGINMASKN, 0, 0);
    Sci(SCI_SETMARGINWIDTHN, 0, Sci(SCI_TEXTWIDTH, STYLE_LINENUMBER, (sptr_t) " 99999 99999  + "));
    Sci(SCI_SETMARGINMASKN, 1, 0);
    Sci(SCI_SETMARGINWIDTHN, 1, 10);
    Sci(SCI_SETMARGINCURSORN, 0, SC_CURSORARROW); /* not the mirrored arrow */
    Sci(SCI_SETMARGINCURSORN, 1, SC_CURSORARROW);
    for (i = MARK_ADD; i <= MARK_HUNK; i++)
        Sci(SCI_MARKERDEFINE, i, SC_MARK_BACKGROUND);
    Sci(SCI_MARKERSETBACK, MARK_ADD, RGB(22, 62, 40));
    Sci(SCI_MARKERSETBACK, MARK_DEL, RGB(80, 26, 32));
    Sci(SCI_MARKERSETBACK, MARK_HUNK, RGB(31, 38, 52));
    Sci(SCI_INDICSETSTYLE, INDIC_HUNK, INDIC_TEXTFORE);
    Sci(SCI_INDICSETFORE, INDIC_HUNK, RGB(130, 140, 160));
}

static void Fill(void)
{
    char numbers[48], before[12], after[12];
    int i;

    Lang_Apply(g_text, g_create, g_path);
    Style();
    Sci(SCI_SETREADONLY, 0, 0);
    Sci(SCI_CLEARALL, 0, 0);
    Sci(SCI_MARGINTEXTCLEARALL, 0, 0);
    Sci(SCI_MARKERDELETEALL, (uptr_t)-1, 0);
    if (g_diff.status != DIFF_OK)
    {
        const char *s = Message(g_diff.status);
        Sci(SCI_APPENDTEXT, strlen(s), (sptr_t)s);
        Sci(SCI_SETINDICATORCURRENT, INDIC_HUNK, 0);
        Sci(SCI_INDICATORFILLRANGE, 0, strlen(s));
    }
    else
    {
        Sci(SCI_APPENDTEXT, g_diff.length, (sptr_t)g_diff.text);
        for (i = 0; i < g_diff.count; i++)
        {
            const DiffLine *line = &g_diff.lines[i];
            before[0] = after[0] = 0;
            if (line->before >= 0)
                sprintf_s(before, sizeof(before), "%d", line->before);
            if (line->after >= 0)
                sprintf_s(after, sizeof(after), "%d", line->after);
            sprintf_s(numbers, sizeof(numbers), "%5s %5s  %c ", before, after,
                      line->kind == '@' ? ' ' : line->kind);
            Sci(SCI_MARGINSETTEXT, i, (sptr_t)numbers);
            Sci(SCI_MARGINSETSTYLE, i, STYLE_LINENUMBER);
            if (line->kind == ' ')
                continue;
            Sci(SCI_MARKERADD, i, line->kind == '+' ? MARK_ADD : line->kind == '-' ? MARK_DEL
                                                                                   : MARK_HUNK);
            if (line->kind == '@')
            {
                sptr_t start = Sci(SCI_POSITIONFROMLINE, i, 0);
                Sci(SCI_SETINDICATORCURRENT, INDIC_HUNK, 0);
                Sci(SCI_INDICATORFILLRANGE, start, Sci(SCI_GETLINEENDPOSITION, i, 0) - start);
            }
        }
    }
    Sci(SCI_SETREADONLY, 1, 0);
}

static int Same(const Diff *a, const Diff *b)
{
    return a->status == b->status && a->count == b->count && a->length == b->length &&
           (!a->length || !memcmp(a->text, b->text, a->length)) &&
           (!a->count || !memcmp(a->lines, b->lines, a->count * sizeof(DiffLine)));
}

void DiffView_NextCommit(const char *id)
{
    strncpy_s(g_next, sizeof(g_next), id, _TRUNCATE);
}

void DiffView_Open(const wchar_t *path)
{
    wcsncpy_s(g_path, MAX_PATH, path, _TRUNCATE);
    GitDiff_Free(&g_diff);
    strcpy_s(g_commit, sizeof(g_commit), g_next);
    g_next[0] = 0;
    if (g_commit[0])
        GitDiff_ReadCommit(g_path, g_commit, &g_diff);
    else
        GitDiff_Read(g_path, &g_diff);
    Fill();
    Sci(SCI_GOTOPOS, 0, 0);
    Sci(SCI_SETXOFFSET, 0, 0);
    Sci(SCI_SETSCROLLWIDTH, 1, 0);
    ShowWindow(g_view, SW_SHOW);
    InvalidateRect(g_view, NULL, FALSE);
}

void DiffView_Close(void)
{
    if (!g_path[0])
        return;
    g_path[0] = 0;
    GitDiff_Free(&g_diff);
    ShowWindow(g_view, SW_HIDE);
}

void DiffView_Refresh(void)
{
    Diff now;
    sptr_t top;
    if (!g_path[0] || g_commit[0]) /* a commit does not change */
        return;
    GitDiff_Read(g_path, &now);
    if (Same(&now, &g_diff))
    {
        GitDiff_Free(&now);
        return;
    }
    top = Sci(SCI_GETFIRSTVISIBLELINE, 0, 0);
    GitDiff_Free(&g_diff);
    g_diff = now;
    Fill();
    Sci(SCI_SETFIRSTVISIBLELINE, top, 0);
    InvalidateRect(g_view, NULL, FALSE);
}

void DiffView_Move(int x, int y, int width, int height)
{
    MoveWindow(g_view, x, y, width, height, TRUE);
}

void DiffView_Focus(void)
{
    SetFocus(g_text);
}

static RECT Button(int which) /* 1 open, 2 close */
{
    RECT r;
    GetClientRect(g_view, &r);
    r.right -= which == 2 ? 6 : 6 + CLOSE_W + 6;
    r.left = r.right - (which == 2 ? CLOSE_W : OPEN_W);
    r.top = 3;
    r.bottom = HEAD_H - 3;
    return r;
}

/* position, visible part and whole of one direction */
static void Range(int axis, int *pos, int *page, int *total)
{
    RECT c;
    GetClientRect(g_text, &c);
    if (axis == 1)
    {
        *pos = (int)Sci(SCI_GETFIRSTVISIBLELINE, 0, 0);
        *page = (int)Sci(SCI_LINESONSCREEN, 0, 0);
        *total = (int)Sci(SCI_GETLINECOUNT, 0, 0);
    }
    else
    {
        *pos = (int)Sci(SCI_GETXOFFSET, 0, 0);
        *page = c.right - (int)Sci(SCI_GETMARGINWIDTHN, 0, 0) - (int)Sci(SCI_GETMARGINWIDTHN, 1, 0);
        *total = (int)Sci(SCI_GETSCROLLWIDTH, 0, 0);
    }
}

/* the track and the thumb; 0 if everything fits */
static int Bar(int axis, RECT *track, RECT *thumb)
{
    int pos, page, total, length, size, at;
    RECT c;
    GetClientRect(g_view, &c);
    if (axis == 1)
        SetRect(track, c.right - BAR, HEAD_H, c.right, c.bottom - BAR);
    else
        SetRect(track, 0, c.bottom - BAR, c.right - BAR, c.bottom);
    Range(axis, &pos, &page, &total);
    length = axis == 1 ? track->bottom - track->top : track->right - track->left;
    if (page <= 0 || total <= page || length <= 24)
        return 0;
    size = MulDiv(length, page, total);
    size = size < 24 ? 24 : size;
    at = MulDiv(length - size, pos > total - page ? total - page : pos, total - page);
    *thumb = *track;
    if (axis == 1)
    {
        thumb->left += 3, thumb->right -= 3;
        thumb->top += at, thumb->bottom = thumb->top + size;
    }
    else
    {
        thumb->top += 3, thumb->bottom -= 3;
        thumb->left += at, thumb->right = thumb->left + size;
    }
    return 1;
}

static void Drag(LPARAM lp)
{
    RECT track, thumb;
    int pos, page, total, length, size, at;
    if (!Bar(g_drag, &track, &thumb))
        return;
    Range(g_drag, &pos, &page, &total);
    length = g_drag == 1 ? track.bottom - track.top : track.right - track.left;
    size = g_drag == 1 ? thumb.bottom - thumb.top : thumb.right - thumb.left;
    at = (g_drag == 1 ? GET_Y_LPARAM(lp) - track.top : GET_X_LPARAM(lp) - track.left) - size / 2;
    if (length <= size)
        return;
    at = at < 0 ? 0 : at > length - size ? length - size
                                         : at;
    Sci(g_drag == 1 ? SCI_SETFIRSTVISIBLELINE : SCI_SETXOFFSET, MulDiv(at, total - page, length - size), 0);
    InvalidateRect(g_view, NULL, FALSE);
}

static void Paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT all, r;
    const wchar_t *name = g_path, *root = Git_Root();
    int i;

    GetClientRect(hwnd, &all);
    SetDCBrushColor(dc, RGB(18, 20, 24)); /* the text's background */
    FillRect(dc, &all, (HBRUSH)GetStockObject(DC_BRUSH));
    for (i = 1; i <= 2; i++)
    {
        RECT track, thumb;
        if (Bar(i, &track, &thumb))
        {
            SetDCBrushColor(dc, RGB(82, 90, 106));
            FillRect(dc, &thumb, (HBRUSH)GetStockObject(DC_BRUSH));
        }
    }
    all.bottom = HEAD_H;
    SetDCBrushColor(dc, RGB(24, 26, 31));
    FillRect(dc, &all, (HBRUSH)GetStockObject(DC_BRUSH));
    SetBkMode(dc, TRANSPARENT);
    SelectObject(dc, Ui_Font());
    if (root[0] && !_wcsnicmp(name, root, wcslen(root)))
        name += wcslen(root);
    SetRect(&r, 12, 0, Button(1).left - 10, HEAD_H);
    SetTextColor(dc, RGB(220, 222, 228));
    {
        wchar_t title[MAX_PATH + 32];
        if (g_commit[0])
            swprintf_s(title, ARRAYSIZE(title), L"%s  （コミット %.7hs）", name, g_commit);
        else
            wcsncpy_s(title, ARRAYSIZE(title), name, _TRUNCATE);
        DrawTextW(dc, title, -1, &r, DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_NOPREFIX);
    }
    for (i = 1; i <= 2; i++)
    {
        static HFONT icons; /* the same x as on the tabs */
        HGDIOBJ before = NULL;
        r = Button(i);
        if (g_hot == i) /* otherwise only the text, on the header's own color */
        {
            SetDCBrushColor(dc, RGB(62, 68, 80));
            FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
        }
        SetTextColor(dc, RGB(204, 204, 204));
        if (i == 2)
        {
            if (!icons)
                icons = CreateFontW(-12, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                                    0, 0, CLEARTYPE_QUALITY, 0, L"Segoe MDL2 Assets");
            before = SelectObject(dc, icons);
        }
        DrawTextW(dc, i == 1 ? L"ファイルを開く" : L"\xE711", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (before)
            SelectObject(dc, before);
    }
    EndPaint(hwnd, &ps);
}

static int ButtonAt(LPARAM lp)
{
    POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    RECT open = Button(1), close = Button(2);
    return PtInRect(&open, pt) ? 1 : PtInRect(&close, pt) ? 2
                                                          : 0;
}

static LRESULT CALLBACK ViewProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_SIZE:
        MoveWindow(g_text, 0, HEAD_H, LOWORD(lp) > BAR ? LOWORD(lp) - BAR : 0,
                   HIWORD(lp) > HEAD_H + BAR ? HIWORD(lp) - HEAD_H - BAR : 0, TRUE);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_NOTIFY:
    {
        UINT code = ((const NMHDR *)lp)->code;
        if (code == SCN_UPDATEUI || code == SCN_PAINTED)
        {
            static int last[6];
            int now[6];
            Range(1, &now[0], &now[1], &now[2]);
            Range(2, &now[3], &now[4], &now[5]);
            if (memcmp(now, last, sizeof(now)))
            {
                memcpy(last, now, sizeof(now));
                InvalidateRect(hwnd, NULL, FALSE);
            }
        }
        return 0;
    }
    case WM_LBUTTONDOWN:
    {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        RECT track, thumb;
        int i;
        for (i = 1; i <= 2; i++)
            if (Bar(i, &track, &thumb) && PtInRect(&track, pt))
            {
                g_drag = i;
                SetCapture(hwnd);
                Drag(lp);
            }
        return 0;
    }
    case WM_CAPTURECHANGED:
        g_drag = 0;
        return 0;
    case WM_MOUSEMOVE:
    case WM_MOUSELEAVE:
    {
        int hot = msg == WM_MOUSEMOVE ? ButtonAt(lp) : 0;
        if (g_drag && msg == WM_MOUSEMOVE)
        {
            Drag(lp);
            return 0;
        }
        if (msg == WM_MOUSEMOVE)
        {
            TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&track);
        }
        if (hot != g_hot)
        {
            g_hot = hot;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONUP:
        if (g_drag)
        {
            ReleaseCapture();
            return 0;
        }
        if (ButtonAt(lp) == 2)
            PostMessageW(GetParent(hwnd), WM_APP_DIFFCLOSE, 0, 0);
        else if (ButtonAt(lp) == 1)
        {
            wchar_t *copy;
            /* a deleted file has nothing to open */
            if (GetFileAttributesW(g_path) & FILE_ATTRIBUTE_DIRECTORY)
                return 0;
            copy = _wcsdup(g_path);
            if (copy && !PostMessageW(GetParent(hwnd), WM_APP_OPENFILE, 0, (LPARAM)copy))
                free(copy);
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void Colors(void)
{
    Sci(SCI_STYLESETBACK, STYLE_DEFAULT, RGB(18, 20, 24));
    Sci(SCI_STYLESETFORE, STYLE_DEFAULT, RGB(212, 212, 212));
    Sci(SCI_SETCARETFORE, RGB(220, 220, 220), 0);
    Sci(SCI_SETSELBACK, 1, RGB(38, 79, 120));
}

void DiffView_Retheme(void)
{
    Colors(); /* the rest is set each time a diff is opened */
}

HWND DiffView_Create(HWND parent, HINSTANCE inst, CreateLexerFn create)
{
    WNDCLASSW wc = {0};
    g_create = create;
    wc.lpfnWndProc = ViewProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"PromDiffView";
    RegisterClassW(&wc);
    g_view = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent, NULL,
                             inst, NULL);
    if (!g_view)
        return NULL;
    g_text = CreateWindowExW(0, L"Scintilla", L"", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, g_view, NULL, inst, NULL);
    if (!g_text)
        return NULL;
    Sci(SCI_SETTECHNOLOGY, SC_TECHNOLOGY_DIRECTWRITE, 0);
    Sci(SCI_SETCODEPAGE, SC_CP_UTF8, 0);
    Sci(SCI_STYLESETFONT, STYLE_DEFAULT, (sptr_t) "Consolas");
    Sci(SCI_STYLESETSIZEFRACTIONAL, STYLE_DEFAULT, 1050);
    Colors();
    Sci(SCI_SETTABWIDTH, 4, 0);
    Sci(SCI_SETEXTRAASCENT, 1, 0);
    Sci(SCI_SETEXTRADESCENT, 1, 0);
    Sci(SCI_SETUNDOCOLLECTION, 0, 0);
    Sci(SCI_SETSCROLLWIDTH, 1, 0);
    Sci(SCI_SETSCROLLWIDTHTRACKING, 1, 0);
    Sci(SCI_SETVSCROLLBAR, 0, 0);
    Sci(SCI_SETHSCROLLBAR, 0, 0);
    return g_view;
}