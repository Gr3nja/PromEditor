/* tab bar: one Scintilla document per tab, with back / forward buttons */
#include <windows.h>
#include <windowsx.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "tabs.h"
#include "ui.h"
#include "run.h"
#include "image.h"

#define TAB_MAX_W 240
#define NAV_W 56  /* back / forward buttons */
#define ICON_X 8
#define NAME_X 30 /* icon, then the name */
#define CLOSE_W 24
#define WIDE 90   /* narrower tabs drop the x */
#define CUR_W 120 /* the current tab is not squeezed below this, so it keeps its x */
#define HISTORY 64
#define EDGE RGB(46, 50, 60)

static HWND g_main, g_edit, g_bar;
static Tab g_tabs[TABS_MAX];
static int g_count, g_cur;
static int g_hot = -1, g_hotClose, g_hotRun;
static int g_hotNav;              /* -1 back, 1 forward, 0 none */
static sptr_t g_history[HISTORY]; /* documents in the order they were shown */
static int g_histCount, g_histPos, g_navigating;
static int g_press, g_moving, g_pressX; /* dragging the current tab */

static sptr_t Sci(UINT m, uptr_t w, sptr_t l)
{
    return (sptr_t)SendMessageW(g_edit, m, (WPARAM)w, (LPARAM)l);
}

int Tabs_Count(void) { return g_count; }
int Tabs_Current(void) { return g_cur; }
const Tab *Tabs_Get(int index) { return &g_tabs[index]; }
Tab *Tabs_Edit(int index) { return &g_tabs[index]; }
void Tabs_Changed(void) { g_tabs[g_cur].rev++; }

int Tabs_Find(const wchar_t *path)
{
    int i;
    for (i = 0; i < g_count; i++)
        if (g_tabs[i].path[0] && !_wcsicmp(g_tabs[i].path, path))
            return i;
    return -1;
}

int Tabs_Under(const wchar_t *path, const wchar_t *base)
{
    size_t n = wcslen(base);
    return n && !_wcsnicmp(path, base, n) && (path[n] == L'\0' || path[n] == L'\\');
}

static void Redraw(void)
{
    InvalidateRect(g_bar, NULL, FALSE);
}

void Tabs_Redraw(void) { Redraw(); }

void Tabs_Rename(const wchar_t *path, const wchar_t *newPath)
{
    int i;
    for (i = 0; i < g_count; i++)
        if (Tabs_Under(g_tabs[i].path, path))
        {
            wchar_t moved[MAX_PATH];
            if (_snwprintf_s(moved, MAX_PATH, _TRUNCATE, L"%s%s", newPath, g_tabs[i].path + wcslen(path)) >= 0)
                wcscpy_s(g_tabs[i].path, MAX_PATH, moved);
            g_tabs[i].rev++; /* the backup stores the path */
        }
    Redraw();
}

int Tabs_Add(void)
{
    Tab *t;
    if (g_count >= TABS_MAX)
        return -1;
    t = &g_tabs[g_count];
    memset(t, 0, sizeof(*t));
    t->doc = Sci(SCI_CREATEDOCUMENT, 0, 0);
    if (!t->doc)
        return -1;
    Redraw();
    return g_count++;
}

static void Remember(sptr_t doc)
{
    if (g_navigating || (g_histCount && g_history[g_histPos] == doc))
        return;
    if (g_histCount)
        g_histPos++;
    if (g_histPos >= HISTORY)
    {
        memmove(g_history, g_history + 1, (HISTORY - 1) * sizeof(g_history[0]));
        g_histPos = HISTORY - 1;
    }
    g_history[g_histPos] = doc;
    g_histCount = g_histPos + 1; /* going somewhere new drops the forward list */
}

/* a closed document leaves the history */
static void Forget(sptr_t doc)
{
    int i, n = 0, pos = 0;
    for (i = 0; i < g_histCount; i++)
    {
        if (g_history[i] != doc && (!n || g_history[n - 1] != g_history[i]))
            g_history[n++] = g_history[i];
        if (i == g_histPos)
            pos = n - 1;
    }
    g_histCount = n;
    g_histPos = pos < 0 ? 0 : pos;
}

/* tab index one step back (-1) or forward (1), or -1 */
static int Neighbor(int step)
{
    int h = g_histPos + step, i;
    if (h < 0 || h >= g_histCount)
        return -1;
    for (i = 0; i < g_count; i++)
        if (g_tabs[i].doc == g_history[h])
            return i;
    return -1;
}

void Tabs_SaveView(void)
{
    Tab *t = &g_tabs[g_cur];
    t->anchor = Sci(SCI_GETANCHOR, 0, 0);
    t->caret = Sci(SCI_GETCURRENTPOS, 0, 0);
    t->top = Sci(SCI_GETFIRSTVISIBLELINE, 0, 0);
    t->xoffset = Sci(SCI_GETXOFFSET, 0, 0);
}

void Tabs_Select(int index)
{
    Tab *t;
    if (index == g_cur || index < 0 || index >= g_count)
        return;
    Tabs_SaveView();

    g_cur = index;
    t = &g_tabs[g_cur];
    Sci(SCI_SETDOCPOINTER, 0, t->doc);
    Sci(SCI_SETSCROLLWIDTH, 1, 0);
    Sci(SCI_SETSEL, t->anchor, t->caret);
    Sci(SCI_SETFIRSTVISIBLELINE, t->top, 0);
    Sci(SCI_SETXOFFSET, t->xoffset, 0);
    Remember(t->doc);
    Redraw();
}

void Tabs_Remove(int index)
{
    if (index == g_cur || index < 0 || index >= g_count)
        return;
    Forget(g_tabs[index].doc);
    Sci(SCI_RELEASEDOCUMENT, 0, g_tabs[index].doc);
    memmove(&g_tabs[index], &g_tabs[index + 1], (g_count - index - 1) * sizeof(Tab));
    g_count--;
    if (g_cur > index)
        g_cur--;
    g_hot = -1;
    Redraw();
}

void Tabs_Update(const wchar_t *path, int bom, int modified)
{
    Tab *t = &g_tabs[g_cur];
    if (!g_count)
        return;
    wcscpy_s(t->path, MAX_PATH, path);
    t->bom = bom;
    t->modified = modified;
    Redraw();
}

static const wchar_t *NameOf(const Tab *t)
{
    const wchar_t *slash = wcsrchr(t->path, L'\\');
    return !t->path[0] ? L"無題" : slash ? slash + 1
                                         : t->path;
}

/* width of tab i when long names are cut to cap */
static int Width(const int *w, int i, int cap)
{
    int keep = i == g_cur ? (w[i] < CUR_W ? w[i] : CUR_W) : 0;
    int cut = w[i] < cap ? w[i] : cap;
    return cut > keep ? cut : keep;
}

/* tab i covers x[i] .. x[i + 1]: as wide as its name, shrunk when they do not fit */
static void Positions(int *x)
{
    int w[TABS_MAX], i, room, cap;
    RECT r;
    SIZE size;
    HDC dc = GetDC(g_bar);
    HGDIOBJ old = SelectObject(dc, Ui_Font());

    for (i = 0; i < g_count; i++)
    {
        const wchar_t *name = NameOf(&g_tabs[i]);
        GetTextExtentPoint32W(dc, name, (int)wcslen(name), &size);
        w[i] = NAME_X + size.cx + 6 + CLOSE_W;
        if (w[i] > TAB_MAX_W)
            w[i] = TAB_MAX_W;
        if (w[i] < WIDE)
            w[i] = WIDE; /* a short name still gets an x */
    }
    SelectObject(dc, old);
    ReleaseDC(g_bar, dc);
    GetClientRect(g_bar, &r);
    room = r.right - NAV_W;
    /* cut only the long ones, down to a common limit */
    for (cap = TAB_MAX_W; cap > 1; cap--)
    {
        int used = 0;
        for (i = 0; i < g_count; i++)
            used += Width(w, i, cap);
        if (used <= room)
            break;
    }
    x[0] = NAV_W;
    for (i = 0; i < g_count; i++)
        x[i + 1] = x[i] + Width(w, i, cap);
}

static int TabAt(LPARAM lp, int *onClose)
{
    int x[TABS_MAX + 1], mx = GET_X_LPARAM(lp), i;
    Positions(x);
    for (i = 0; i < g_count; i++)
        if (mx >= x[i] && mx < x[i + 1])
        {
            *onClose = x[i + 1] - x[i] >= WIDE && mx >= x[i + 1] - CLOSE_W;
            return i;
        }
    return -1;
}

/* the current tab shows the run mark in place of its icon */
static int HasRun(int i, int w)
{
    return i == g_cur && w >= WIDE && Run_Can(g_tabs[i].path);
}

/* the mark is a button */
static int OnRun(LPARAM lp)
{
    int x[TABS_MAX + 1], mx = GET_X_LPARAM(lp), onClose, i = TabAt(lp, &onClose);
    if (i < 0)
        return 0;
    Positions(x);
    return HasRun(i, x[i + 1] - x[i]) && mx >= x[i] + ICON_X - 2 && mx < x[i] + NAME_X - 2;
}

static int NavAt(LPARAM lp)
{
    int x = GET_X_LPARAM(lp);
    return x < 0 || x >= NAV_W ? 0 : x < NAV_W / 2 ? -1
                                                   : 1;
}

static void Fill(HDC dc, const RECT *r, COLORREF color)
{
    SetDCBrushColor(dc, color);
    FillRect(dc, r, (HBRUSH)GetStockObject(DC_BRUSH));
}

/* icon font for the marks */
static HFONT IconFont(void)
{
    static HFONT font;
    if (!font)
        font = CreateFontW(-12, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                           0, 0, CLEARTYPE_QUALITY, 0, L"Segoe MDL2 Assets");
    return font;
}

/* small letters used as file type icons */
static HFONT MarkFont(void)
{
    static HFONT font;
    if (!font)
        font = CreateFontW(-11, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET,
                           0, 0, CLEARTYPE_QUALITY, 0, L"Consolas");
    return font;
}

static void FileIcon(HDC dc, const wchar_t *path, RECT *r)
{
    static const struct
    {
        const wchar_t *ext, *mark;
    } marks[] = {
        {L".c", L"C"},
        {L".h", L"H"},
        {L".cpp", L"C+"},
        {L".hpp", L"H+"},
        {L".cs", L"C#"},
        {L".py", L"Py"},
        {L".js", L"JS"},
        {L".mjs", L"JS"},
        {L".jsx", L"JS"},
        {L".ts", L"TS"},
        {L".tsx", L"TS"},
        {L".html", L"<>"},
        {L".htm", L"<>"},
        {L".xml", L"<>"},
        {L".svg", L"<>"},
        {L".css", L"#"},
        {L".scss", L"#"},
        {L".less", L"#"},
        {L".json", L"{}"},
        {L".md", L"M"},
        {L".java", L"J"},
        {L".go", L"Go"},
        {L".rs", L"Rs"},
        {L".sql", L"DB"},
        {L".bat", L">_"},
        {L".cmd", L">_"},
        {L".ps1", L">_"},
    };
    const wchar_t *ext = wcsrchr(path, L'.'), *mark = NULL;
    int i;

    for (i = 0; ext && i < ARRAYSIZE(marks); i++)
        if (!_wcsicmp(ext, marks[i].ext))
            mark = marks[i].mark;
    SelectObject(dc, mark ? MarkFont() : IconFont());
    if (!mark)
        mark = Image_IsImage(path) ? L"\xEB9F" : L"\xE7C3"; /* picture, page */
    DrawTextW(dc, mark, -1, r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, Ui_Font());
}

static void Paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC screen = BeginPaint(hwnd, &ps), dc = CreateCompatibleDC(screen);
    RECT all, r, part;
    HBITMAP bmp;
    HGDIOBJ oldBmp, oldFont;
    int i, x[TABS_MAX + 1];

    Positions(x);
    GetClientRect(hwnd, &all);
    bmp = CreateCompatibleBitmap(screen, all.right, all.bottom);
    oldBmp = SelectObject(dc, bmp);
    oldFont = SelectObject(dc, Ui_Font());
    Fill(dc, &all, RGB(24, 26, 31));
    SetBkMode(dc, TRANSPARENT);
    SetRect(&part, 0, all.bottom - 1, all.right, all.bottom);
    Fill(dc, &part, EDGE);

    /* back and forward */
    SelectObject(dc, IconFont());
    for (i = 0; i < 2; i++)
    {
        int step = i ? 1 : -1, can = Neighbor(step) >= 0;
        SetRect(&r, i * NAV_W / 2 + 2, 4, (i + 1) * NAV_W / 2 - 2, all.bottom - 5);
        if (can && g_hotNav == step)
            Fill(dc, &r, RGB(52, 57, 69));
        SetTextColor(dc, can ? RGB(190, 194, 204) : RGB(78, 82, 94));
        DrawTextW(dc, i ? L"\xE72A" : L"\xE72B", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    SelectObject(dc, Ui_Font());
    SetRect(&part, NAV_W - 1, 0, NAV_W, all.bottom);
    Fill(dc, &part, EDGE);

    for (i = 0; i < g_count; i++)
    {
        const Tab *t = &g_tabs[i];
        int w = x[i + 1] - x[i], wide = w >= WIDE;
        COLORREF text = i == g_cur ? RGB(255, 255, 255) : RGB(145, 149, 160);

        /* the current tab joins the editor: no line under it */
        SetRect(&r, x[i], 0, x[i + 1] - 1, i == g_cur ? all.bottom : all.bottom - 1);
        if (i == g_cur || i == g_hot)
            Fill(dc, &r, i == g_cur ? RGB(35, 38, 46) : RGB(30, 33, 40));
        SetRect(&part, x[i + 1] - 1, 0, x[i + 1], all.bottom);
        Fill(dc, &part, EDGE);

        SetRect(&part, r.left + (wide ? ICON_X : 4), 5, r.left + (wide ? NAME_X - 4 : 22), all.bottom - 5);
        SetTextColor(dc, text);
        if (HasRun(i, w))
        {
            int running = Run_IsRunning(t->path);
            if (g_hotRun)
                Fill(dc, &part, RGB(62, 68, 80));
            SetTextColor(dc, running ? RGB(224, 90, 90) : RGB(0x82, 0xaf, 0x3c));
            SelectObject(dc, IconFont());
            DrawTextW(dc, running ? L"\xE73B" : L"\xF5B0", -1, &part, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dc, Ui_Font());
        }
        else if (!wide && t->modified)
            DrawTextW(dc, L"●", -1, &part, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        else if (w >= 50)
            FileIcon(dc, t->path, &part);

        SetTextColor(dc, text);
        SetRect(&part, r.left + (wide ? NAME_X : w >= 50 ? 26
                                                         : 4),
                0, r.right - (wide ? CLOSE_W : 2), all.bottom);
        DrawTextW(dc, NameOf(t), -1, &part, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

        /* unsaved: a dot where the x is, until the mouse is over the tab */
        if (wide && t->modified && i != g_hot)
        {
            SetRect(&part, r.right - CLOSE_W + 2, 0, r.right - 4, all.bottom);
            SetTextColor(dc, RGB(97, 175, 239));
            DrawTextW(dc, L"●", -1, &part, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        if (wide && i == g_hot)
        {
            SetRect(&part, r.right - CLOSE_W + 2, 6, r.right - 4, all.bottom - 6);
            if (g_hotClose)
                Fill(dc, &part, RGB(72, 78, 92));
            SelectObject(dc, IconFont());
            DrawTextW(dc, L"\xE711", -1, &part, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dc, Ui_Font()); /* for the next tab name */
        }
    }
    BitBlt(screen, 0, 0, all.right, all.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
    EndPaint(hwnd, &ps);
}

/* move the current tab once the mouse passes the middle of a neighbor */
static void Drag(int mx)
{
    int x[TABS_MAX + 1], to;
    Tab moved;
    if (!g_moving && abs(mx - g_pressX) < GetSystemMetrics(SM_CXDRAG))
        return;
    g_moving = 1;
    for (;;)
    {
        Positions(x);
        if (g_cur + 1 < g_count && mx > (x[g_cur + 1] + x[g_cur + 2]) / 2)
            to = g_cur + 1;
        else if (g_cur > 0 && mx < (x[g_cur - 1] + x[g_cur]) / 2)
            to = g_cur - 1;
        else
            return;
        moved = g_tabs[g_cur];
        g_tabs[g_cur] = g_tabs[to];
        g_tabs[to] = moved;
        g_cur = g_hot = to;
        Redraw();
    }
}

static LRESULT CALLBACK BarProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    int i, onClose = 0;
    switch (msg)
    {
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE:
    {
        TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&track);
        if (g_press && (wp & MK_LBUTTON))
        {
            Drag(GET_X_LPARAM(lp));
            return 0;
        }
        i = TabAt(lp, &onClose);
        if (i != g_hot || onClose != g_hotClose || OnRun(lp) != g_hotRun || NavAt(lp) != g_hotNav)
        {
            g_hotNav = NavAt(lp);
            g_hotRun = OnRun(lp);
            g_hot = i;
            g_hotClose = onClose;
            Redraw();
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        g_hot = -1;
        g_hotRun = 0;
        g_hotNav = 0;
        Redraw();
        return 0;
    case WM_LBUTTONDBLCLK:
    case WM_LBUTTONDOWN:
        if (NavAt(lp))
        {
            int step = NavAt(lp), to = Neighbor(step);
            if (to >= 0)
            {
                g_navigating = 1;
                g_histPos += step;
                SendMessageW(g_main, WM_APP_TAB, to, 0);
                g_navigating = 0;
                Redraw();
            }
            return 0;
        }
        if (OnRun(lp))
        {
            SendMessageW(g_main, WM_APP_RUN, 0, 0);
            return 0;
        }
        i = TabAt(lp, &onClose);
        if (i >= 0)
        {
            SendMessageW(g_main, WM_APP_TAB, i, onClose);
            if (!onClose)
            {
                g_press = 1;
                g_moving = 0;
                g_pressX = GET_X_LPARAM(lp);
                SetCapture(hwnd);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_press)
            ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        g_press = 0;
        return 0;
    case WM_MBUTTONUP:
        i = TabAt(lp, &onClose);
        if (i >= 0)
            SendMessageW(g_main, WM_APP_TAB, i, 1);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void Tabs_Create(HWND main, HWND edit, HINSTANCE inst)
{
    WNDCLASSW wc = {0};
    g_main = main;
    g_edit = edit;
    wc.style = CS_DBLCLKS; /* quick clicks on the arrows all count */
    wc.lpfnWndProc = BarProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"PromEditorTabs";
    RegisterClassW(&wc);
    g_bar = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD | WS_VISIBLE,
                            0, 0, 0, 0, main, NULL, inst, NULL);
    /* the first tab owns the document the editor started with */
    g_tabs[0].doc = Sci(SCI_GETDOCPOINTER, 0, 0);
    Sci(SCI_ADDREFDOCUMENT, 0, g_tabs[0].doc);
    g_count = 1;
    Remember(g_tabs[0].doc);
}

void Tabs_Move(int x, int y, int width)
{
    MoveWindow(g_bar, x, y, width, TABS_H, TRUE);
    Redraw(); /* the tab widths follow the bar width */
}