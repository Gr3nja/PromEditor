/* Markdown is turned into RTF and shown by the Windows rich edit control */
#include <windows.h>
#include <richedit.h>
#include <uxtheme.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "Scintilla.h"
#include "preview.h"
#include "ui.h"
#include "theme.h"

#define BACK RGB(24, 26, 31) /* the same as the other side panels */
#define HEAD_H 30
#define DELAY_MS 250
#define MAX_TEXT (1024 * 1024) /* longer files are not rendered */
#define MAX_DEPTH 8

typedef struct
{
    char *data;
    size_t len, size;
    int failed;
} Out;

static HWND g_panel, g_view, g_source; /* g_panel holds the header and g_view */
static int g_closeHot;
static unsigned long long g_hash;

static void Put(Out *o, const char *s, size_t n)
{
    if (o->failed)
        return;
    if (o->len + n + 1 > o->size)
    {
        size_t size = (o->len + n + 1) * 2 + 4096;
        char *data = (char *)realloc(o->data, size);
        if (!data)
        {
            o->failed = 1;
            return;
        }
        o->data = data;
        o->size = size;
    }
    memcpy(o->data + o->len, s, n);
    o->len += n;
    o->data[o->len] = 0;
}

static void Add(Out *o, const char *s)
{
    Put(o, s, strlen(s));
}

/* plain text from UTF-8, escaped for RTF */
static void Chars(Out *o, const char *p, const char *end)
{
    wchar_t wide[2];
    char code[16];
    int i, n, count;
    while (p < end)
    {
        unsigned char c = (unsigned char)*p;
        if (c == '\\' || c == '{' || c == '}')
        {
            Put(o, "\\", 1);
            Put(o, p++, 1);
        }
        else if (c == '\t')
        {
            Add(o, "\\tab ");
            p++;
        }
        else if (c < 128)
            Put(o, p++, 1);
        else
        {
            n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3
                            : c >= 0xC0   ? 2
                                          : 1;
            if (n > end - p)
                n = (int)(end - p);
            count = MultiByteToWideChar(CP_UTF8, 0, p, n, wide, 2);
            for (i = 0; i < count; i++)
            {
                sprintf_s(code, sizeof(code), "\\u%d?", (int)(short)wide[i]);
                Add(o, code);
            }
            p += n;
        }
    }
}

static const char *Find(const char *p, const char *end, const char *mark)
{
    size_t n = strlen(mark);
    for (; p + n <= end; p++)
        if (!memcmp(p, mark, n))
            return p;
    return NULL;
}

/* bold, italic, strike, code, links and images inside one block */
static void Inline(Out *o, const char *p, const char *end, int depth)
{
    static const struct
    {
        const char *mark, *open;
    } pairs[] = {{"**", "{\\b "}, {"__", "{\\b "}, {"~~", "{\\strike "}, {"*", "{\\i "}};
    const char *plain = p, *close, *mid;
    int i;

    while (p < end)
    {
        int image = *p == '!' && p + 1 < end && p[1] == '[';
        if (*p == '\\' && p + 1 < end && strchr("\\`*_{}[]()#+-.!|~>", p[1]))
        {
            Chars(o, plain, p);
            Chars(o, p + 1, p + 2);
            plain = p += 2;
            continue;
        }
        if (*p == '`' && (close = Find(p + 1, end, "`")) != NULL)
        {
            Chars(o, plain, p);
            Add(o, "{\\f1\\cf3\\highlight4 ");
            Chars(o, p + 1, close);
            Add(o, "}");
            plain = p = close + 1;
            continue;
        }
        if ((*p == '[' || image) && depth < MAX_DEPTH && (mid = Find(p, end, "](")) != NULL &&
            (close = Find(mid + 2, end, ")")) != NULL)
        {
            static const char label[] = "\xE7\x94\xBB\xE5\x83\x8F: "; /* "image: " in Japanese */
            Chars(o, plain, p);
            if (image)
            {
                Add(o, "{\\cf6 [");
                Chars(o, label, label + sizeof(label) - 1);
                Chars(o, p + 2, mid);
                Add(o, "]}");
            }
            else
            {
                Add(o, "{\\cf5\\ul ");
                Inline(o, p + 1, mid, depth + 1);
                Add(o, "}");
            }
            plain = p = close + 1;
            continue;
        }
        for (i = 0; i < 4 && depth < MAX_DEPTH; i++)
        {
            size_t n = strlen(pairs[i].mark);
            if (p + n < end && !memcmp(p, pairs[i].mark, n) && p[n] != ' ' &&
                (close = Find(p + n + 1, end, pairs[i].mark)) != NULL && close[-1] != ' ')
                break;
        }
        if (i < 4 && depth < MAX_DEPTH)
        {
            size_t n = strlen(pairs[i].mark);
            Chars(o, plain, p);
            Add(o, pairs[i].open);
            Inline(o, p + n, close, depth + 1);
            Add(o, "}");
            plain = p = close + n;
            continue;
        }
        p++;
    }
    Chars(o, plain, end);
}

/* the line at p without its end; returns where the next one starts */
static const char *Line(const char *p, const char **end)
{
    const char *stop = p + strcspn(p, "\n");
    *end = stop > p && stop[-1] == '\r' ? stop - 1 : stop;
    return *stop ? stop + 1 : stop;
}

static const char *Skip(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t'))
        p++;
    return p;
}

/* only this character (and spaces), at least min times */
static int Rule(const char *p, const char *end, char c, int min)
{
    int n = 0;
    for (p = Skip(p, end); p < end; p++)
        if (*p == c)
            n++;
        else if (*p != ' ')
            return 0;
    return n >= min;
}

static int IsHr(const char *p, const char *end)
{
    return Rule(p, end, '-', 3) || Rule(p, end, '*', 3) || Rule(p, end, '_', 3);
}

static int Heading(const char *p, const char *end)
{
    int n = 0;
    while (p + n < end && p[n] == '#')
        n++;
    return n >= 1 && n <= 6 && (p + n == end || p[n] == ' ') ? n : 0;
}

/* the text after a list marker, or NULL; number gets "1." and the like */
static const char *Item(const char *p, const char *end, char *number, size_t size)
{
    const char *d = p;
    number[0] = 0;
    if (end - p >= 2 && strchr("-*+", *p) && p[1] == ' ')
        return p + 2;
    while (d < end && *d >= '0' && *d <= '9' && d - p < 9)
        d++;
    if (d > p && end - d >= 2 && (*d == '.' || *d == ')') && d[1] == ' ')
    {
        sprintf_s(number, size, "%.*s.", (int)(d - p), p);
        return d + 2;
    }
    return NULL;
}

static int Fence(const char *p, const char *end)
{
    return end - p >= 3 && (!memcmp(p, "```", 3) || !memcmp(p, "~~~", 3));
}

/* does this line begin something other than running text? */
static int Starts(const char *p, const char *end)
{
    char number[16];
    p = Skip(p, end);
    return p == end || *p == '>' || *p == '|' || Fence(p, end) || IsHr(p, end) || Heading(p, end) ||
           Item(p, end, number, sizeof(number));
}

static void Title(Out *o, int level, const char *p, const char *end)
{
    static const int sizes[6] = {38, 31, 26, 23, 21, 21};
    char head[64];
    sprintf_s(head, sizeof(head), "\\pard\\sb200\\sa100{\\b\\cf2\\fs%d ", sizes[level - 1]);
    Add(o, head);
    Inline(o, p, end, 0);
    Add(o, "}\\par\n");
    if (level <= 2)
        Add(o, "\\pard\\sa120{\\cf4\\fs8 \\u9472?\\u9472?\\u9472?\\u9472?\\u9472?\\u9472?\\u9472?\\u9472?"
               "\\u9472?\\u9472?\\u9472?\\u9472?\\u9472?\\u9472?\\u9472?\\u9472?}\\par\n");
}

static void Row(Out *o, const char *p, const char *end, int header)
{
    const char *cell, *q;
    int column = 0;
    int i;
    char stop[24];
    Add(o, "\\pard\\sa40");
    for (i = 1; i <= 10; i++)
    {
        sprintf_s(stop, sizeof(stop), "\\tx%d", i * 1700);
        Add(o, stop);
    }
    Add(o, header ? "{\\b\\cf2 " : "{ ");
    p = Skip(p, end);
    if (p < end && *p == '|')
        p++;
    for (cell = p; cell < end; cell = q + 1)
    {
        const char *last;
        for (q = cell; q < end && (*q != '|' || (q > cell && q[-1] == '\\')); q++)
            ;
        cell = Skip(cell, q);
        for (last = q; last > cell && last[-1] == ' '; last--)
            ;
        if (column++)
            Add(o, "\\tab ");
        Inline(o, cell, last, 0);
    }
    Add(o, "}\\par\n");
}

/* |---|:--:| */
static int Separator(const char *p, const char *end)
{
    int dash = 0;
    for (; p < end; p++)
        if (*p == '-')
            dash = 1;
        else if (!strchr("|: \t", *p))
            return 0;
    return dash;
}

static void Render(Out *o, const char *p)
{
    int code = 0, table = 0;
    char number[16], text[96];

    Add(o, "{\\rtf1\\ansi\\deff0{\\fonttbl{\\f0 Yu Gothic UI;}{\\f1 Consolas;}}{\\colortbl;");
    {
        const COLORREF colors[] = {RGB(212, 214, 220), RGB(245, 246, 248), RGB(206, 145, 120),
                                   RGB(44, 48, 60), RGB(86, 156, 214), RGB(145, 149, 160)};
        int i;
        for (i = 0; i < ARRAYSIZE(colors); i++)
        {
            snprintf(text, sizeof(text), "\\red%d\\green%d\\blue%d;",
                     GetRValue(colors[i]), GetGValue(colors[i]), GetBValue(colors[i]));
            Add(o, text);
        }
    }
    Add(o, "}\\f0\\fs21\\cf1\n");
    while (*p)
    {
        const char *end, *next = Line(p, &end), *s = Skip(p, end), *item, *nextEnd;
        int level;

        if (Fence(s, end))
        {
            code = !code;
            Add(o, "\\pard\\sa60{\\fs8  }\\par\n");
        }
        else if (code)
        {
            Add(o, "\\pard\\li200{\\f1\\fs20\\highlight4  ");
            Chars(o, p, end);
            Add(o, " }\\par\n");
        }
        else if (s == end)
            table = 0;
        else if (end - s >= 4 && !memcmp(s, "<!--", 4))
        {
            const char *close = strstr(s, "-->");
            if (!close)
                break;
            Line(close, &end);
            next = Line(close, &end);
        }
        else if ((level = Heading(s, end)) != 0)
            Title(o, level, Skip(s + level, end), end);
        else if (*s == '|')
        {
            if (!Separator(s, end))
                Row(o, s, end, !table);
            table = 1;
        }
        else if (IsHr(s, end))
        {
            int i;
            Add(o, "\\pard\\sa120{\\cf6 ");
            for (i = 0; i < 24; i++)
                Add(o, "\\u9472?");
            Add(o, "}\\par\n");
        }
        else if (*s == '>')
        {
            while (s < end && (*s == '>' || *s == ' '))
                s++;
            Add(o, "\\pard\\li300\\sa60{\\cf6 \\u9615? ");
            Inline(o, s, end, 0);
            Add(o, "}\\par\n");
        }
        else if ((item = Item(s, end, number, sizeof(number))) != NULL)
        {
            int depth = (int)(s - p) / 2;
            sprintf_s(text, sizeof(text), "\\pard\\fi-300\\li%d\\tx%d\\sa40 ", (depth > 6 ? 6 : depth) * 360 + 400,
                      (depth > 6 ? 6 : depth) * 360 + 400);
            Add(o, text);
            if (end - item >= 3 && item[0] == '[' && item[2] == ']' && strchr(" xX", item[1]))
            {
                Add(o, item[1] == ' ' ? "\\u9633?" : "\\u9632?");
                item = Skip(item + 3, end);
            }
            else
                Add(o, number[0] ? number : "\\u8226?");
            Add(o, "\\tab ");
            Inline(o, item, end, 0);
            Add(o, "\\par\n");
        }
        else
        {
            /* a paragraph: the following lines of running text belong to it */
            Out joined = {0};
            int underline = 0;
            const char *from = s, *to = end;
            for (;;)
            {
                int hard = to - from >= 2 && to[-1] == ' ' && to[-2] == ' ';
                const char *q;
                while (to > from && to[-1] == ' ')
                    to--;
                Put(&joined, from, to - from);
                if (!*next)
                    break;
                q = Line(next, &nextEnd);
                if (Rule(next, nextEnd, '=', 1) || Rule(next, nextEnd, '-', 2))
                {
                    underline = Rule(next, nextEnd, '=', 1) ? 1 : 2;
                    next = q;
                    break;
                }
                if (Starts(next, nextEnd))
                    break;
                from = Skip(next, nextEnd);
                /* a line break reads as a space, but not between Japanese characters */
                if (hard)
                    Put(&joined, "\n", 1);
                else if (joined.len && !((unsigned char)joined.data[joined.len - 1] & 128 && (unsigned char)*from & 128))
                    Put(&joined, " ", 1);
                to = nextEnd;
                next = q;
            }
            if (joined.data && underline)
                Title(o, underline, joined.data, joined.data + joined.len);
            else if (joined.data)
            {
                const char *part = joined.data, *stop;
                Add(o, "\\pard\\sa140 ");
                for (;;)
                {
                    stop = part + strcspn(part, "\n");
                    Inline(o, part, stop, 0);
                    if (!*stop)
                        break;
                    Add(o, "\\line ");
                    part = stop + 1;
                }
                Add(o, "\\par\n");
            }
            free(joined.data);
        }
        p = next;
    }
    Add(o, "}");
}

static void Update(void)
{
    Out out = {0};
    SETTEXTEX how = {ST_DEFAULT, CP_ACP};
    POINT scroll = {0, 0};
    unsigned long long hash = 1469598103934665603ULL;
    LRESULT len, i;
    char *text;

    if (!g_source)
        return;
    len = SendMessageW(g_source, SCI_GETLENGTH, 0, 0);
    if (len > MAX_TEXT)
    {
        SetWindowTextW(g_view, L"ファイルが大きいため、プレビューできません。");
        g_hash = 0;
        return;
    }
    text = (char *)malloc((size_t)len + 1);
    if (!text)
        return;
    SendMessageW(g_source, SCI_GETTEXT, (WPARAM)len + 1, (LPARAM)text);
    text[len] = 0;
    for (i = 0; i < len; i++)
        hash = (hash ^ (unsigned char)text[i]) * 1099511628211ULL;
    if (hash != g_hash) /* unchanged text keeps its place and selection */
    {
        Render(&out, text);
        if (!out.failed && out.data)
        {
            g_hash = hash;
            SendMessageW(g_view, EM_GETSCROLLPOS, 0, (LPARAM)&scroll);
            SendMessageW(g_view, WM_SETREDRAW, FALSE, 0);
            SendMessageW(g_view, EM_SETTEXTEX, (WPARAM)&how, (LPARAM)out.data);
            SendMessageW(g_view, EM_SETSCROLLPOS, 0, (LPARAM)&scroll);
            SendMessageW(g_view, WM_SETREDRAW, TRUE, 0);
            InvalidateRect(g_view, NULL, TRUE);
        }
        free(out.data);
    }
    free(text);
}

static void CALLBACK Tick(HWND hwnd, UINT msg, UINT_PTR id, DWORD time)
{
    (void)msg;
    (void)time;
    KillTimer(hwnd, id);
    Update();
}

static RECT CloseRect(HWND hwnd)
{
    RECT r;
    GetClientRect(hwnd, &r);
    SetRect(&r, r.right - 28, 3, r.right - 4, 27);
    return r;
}

static void PaintHeader(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT c, r, close = CloseRect(hwnd);
    HGDIOBJ oldFont = SelectObject(dc, Ui_Font()), oldPen = SelectObject(dc, GetStockObject(DC_PEN));
    int x = (close.left + close.right) / 2, y = (close.top + close.bottom) / 2;

    GetClientRect(hwnd, &c);
    SetDCBrushColor(dc, BACK);
    FillRect(dc, &c, (HBRUSH)GetStockObject(DC_BRUSH));
    if (g_closeHot)
    {
        SetDCBrushColor(dc, RGB(52, 57, 69));
        FillRect(dc, &close, (HBRUSH)GetStockObject(DC_BRUSH));
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(170, 175, 186));
    SetRect(&r, 12, 0, close.left - 4, HEAD_H);
    DrawTextW(dc, L"プレビュー", -1, &r, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SetDCPenColor(dc, RGB(204, 204, 204));
    MoveToEx(dc, x - 4, y - 4, NULL);
    LineTo(dc, x + 5, y + 5);
    MoveToEx(dc, x + 4, y - 4, NULL);
    LineTo(dc, x - 5, y + 5);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldFont);
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK PanelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    POINT pt = {(short)LOWORD(lp), (short)HIWORD(lp)};
    RECT close;
    switch (msg)
    {
    case WM_PAINT:
        PaintHeader(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        if (g_view)
        {
            RECT r;
            int w = LOWORD(lp), h = HIWORD(lp) - HEAD_H;
            MoveWindow(g_view, 0, HEAD_H, w, h > 0 ? h : 0, TRUE);
            SetRect(&r, 12, 6, w - 20, h - 4); /* margins around the text */
            SendMessageW(g_view, EM_SETRECT, 0, (LPARAM)&r);
        }
        return 0;
    case WM_MOUSEMOVE:
    case WM_MOUSELEAVE:
    {
        int hot = 0;
        close = CloseRect(hwnd);
        if (msg == WM_MOUSEMOVE)
        {
            TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&track);
            hot = PtInRect(&close, pt);
        }
        if (hot != g_closeHot)
        {
            g_closeHot = hot;
            InvalidateRect(hwnd, &close, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONUP:
        close = CloseRect(hwnd);
        if (PtInRect(&close, pt))
        {
            g_closeHot = 0;
            PostMessageW(GetParent(hwnd), WM_APP_PREVIEWCLOSE, 0, 0);
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

HWND Preview_Create(HWND parent, HINSTANCE inst)
{
    WNDCLASSW wc = {0};
    if (!LoadLibraryW(L"Msftedit.dll"))
        return NULL;
    wc.lpfnWndProc = PanelProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"PromEditorPreview";
    RegisterClassW(&wc);
    g_panel = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent, NULL, inst, NULL);
    if (!g_panel)
        return NULL;
    g_view = CreateWindowExW(0, MSFTEDIT_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY,
                             0, 0, 0, 0, g_panel, NULL, inst, NULL);
    if (!g_view)
        return NULL;
    SetWindowTheme(g_view, L"DarkMode_Explorer", NULL);
    SendMessageW(g_view, EM_SETBKGNDCOLOR, 0, BACK);
    SendMessageW(g_view, EM_EXLIMITTEXT, 0, 16 * 1024 * 1024);
    SendMessageW(g_view, EM_SETTARGETDEVICE, 0, 0); /* wrap at the window's width */
    return g_panel;
}

int Preview_IsMarkdown(const wchar_t *path)
{
    const wchar_t *dot = wcsrchr(path, L'.');
    return dot && (!_wcsicmp(dot, L".md") || !_wcsicmp(dot, L".markdown"));
}

void Preview_Move(int x, int y, int width, int height)
{
    if (!g_panel)
        return;
    if (width <= 0)
    {
        ShowWindow(g_panel, SW_HIDE);
        return;
    }
    MoveWindow(g_panel, x, y, width, height, TRUE);
    ShowWindow(g_panel, SW_SHOW);
}

void Preview_Changed(HWND edit)
{
    g_source = edit;
    if (g_view)
        SetTimer(g_view, 1, DELAY_MS, Tick);
}

void Preview_Sync(HWND edit)
{
    SCROLLINFO si = {sizeof(si), SIF_ALL};
    POINT at = {0, 0};
    LRESULT first, lines, page;
    if (!g_view || !IsWindowVisible(g_view) || !GetScrollInfo(g_view, SB_VERT, &si))
        return;
    first = SendMessageW(edit, SCI_GETFIRSTVISIBLELINE, 0, 0);
    page = SendMessageW(edit, SCI_LINESONSCREEN, 0, 0);
    lines = SendMessageW(edit, SCI_GETLINECOUNT, 0, 0);
    /* wrapped rows back to lines of the document */
    page = SendMessageW(edit, SCI_DOCLINEFROMVISIBLE, first + page, 0) -
           SendMessageW(edit, SCI_DOCLINEFROMVISIBLE, first, 0);
    first = SendMessageW(edit, SCI_DOCLINEFROMVISIBLE, first, 0);
    if (lines > page && si.nMax > (int)si.nPage)
    {
        double part = (double)first / (double)(lines - page);
        at.y = (LONG)((part > 1 ? 1 : part) * (si.nMax - (int)si.nPage));
    }
    SendMessageW(g_view, EM_SETSCROLLPOS, 0, (LPARAM)&at);
}

void Preview_Retheme(void)
{
    SetWindowTheme(g_view, Theme_Dark(0) ? L"DarkMode_Explorer" : L"Explorer", NULL);
    SendMessageW(g_view, EM_SETBKGNDCOLOR, 0, BACK);
}
