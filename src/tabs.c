/* tab bar: one Scintilla document per tab */
#include <windows.h>
#include <windowsx.h>
#include <string.h>
#include <wchar.h>
#include "tabs.h"
#include "ui.h"
#include "run.h"

#define TAB_W 180
#define CLOSE_W 26
#define RUN_W 22 /* run mark, left of the file name */

static HWND g_main, g_edit, g_bar;
static Tab g_tabs[TABS_MAX];
static int g_count, g_cur;
static int g_hot = -1, g_hotClose, g_hotRun;

static sptr_t Sci(UINT m, uptr_t w, sptr_t l)
{
    return (sptr_t)SendMessageW(g_edit, m, (WPARAM)w, (LPARAM)l);
}

int Tabs_Count(void) { return g_count; }
int Tabs_Current(void) { return g_cur; }
const Tab *Tabs_Get(int index) { return &g_tabs[index]; }

int Tabs_Find(const wchar_t *path)
{
    int i;
    for (i = 0; i < g_count; i++)
        if (g_tabs[i].path[0] && !_wcsicmp(g_tabs[i].path, path))
            return i;
    return -1;
}

static void Redraw(void)
{
    InvalidateRect(g_bar, NULL, FALSE);
}

void Tabs_Redraw(void) { Redraw(); }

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
    Redraw();
}

void Tabs_Remove(int index)
{
    if (index == g_cur || index < 0 || index >= g_count)
        return;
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

static int TabWidth(void)
{
    RECT r;
    int w;
    GetClientRect(g_bar, &r);
    w = g_count ? r.right / g_count : TAB_W;
    return w > TAB_W ? TAB_W : w < 1 ? 1
                                     : w;
}

static int TabAt(LPARAM lp, int *onClose)
{
    int w = TabWidth(), x = GET_X_LPARAM(lp), i = x < 0 ? -1 : x / w;
    if (i < 0 || i >= g_count)
        return -1;
    *onClose = w > 2 * CLOSE_W && x >= (i + 1) * w - CLOSE_W;
    return i;
}

/* narrow tabs drop the mark to keep room for the name */
static int HasRun(int i, int w)
{
    return i == g_cur && w > CLOSE_W + RUN_W + 40 && Run_Can(g_tabs[i].path);
}

/* the mark is a button */
static int OnRun(LPARAM lp)
{
    int w = TabWidth(), onClose = 0, i = TabAt(lp, &onClose);
    int x = GET_X_LPARAM(lp) - i * w;
    return i >= 0 && HasRun(i, w) && x >= 4 && x < 6 + RUN_W;
}

static void Fill(HDC dc, const RECT *r, COLORREF color)
{
    SetDCBrushColor(dc, color);
    FillRect(dc, r, (HBRUSH)GetStockObject(DC_BRUSH));
}

/* icon font for the close mark */
static HFONT IconFont(void)
{
    static HFONT font;
    if (!font)
        font = CreateFontW(-12, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                           0, 0, CLEARTYPE_QUALITY, 0, L"Segoe MDL2 Assets");
    return font;
}

static void Paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC screen = BeginPaint(hwnd, &ps), dc = CreateCompatibleDC(screen);
    RECT all, r, part;
    HBITMAP bmp;
    HGDIOBJ oldBmp, oldFont;
    int i, w = TabWidth();

    GetClientRect(hwnd, &all);
    bmp = CreateCompatibleBitmap(screen, all.right, all.bottom);
    oldBmp = SelectObject(dc, bmp);
    oldFont = SelectObject(dc, Ui_Font());
    Fill(dc, &all, RGB(24, 26, 31));
    SetBkMode(dc, TRANSPARENT);

    for (i = 0; i < g_count; i++)
    {
        const Tab *t = &g_tabs[i];
        const wchar_t *slash = wcsrchr(t->path, L'\\');
        const wchar_t *name = !t->path[0] ? L"無題" : slash ? slash + 1
                                                            : t->path;
        int close = w > 2 * CLOSE_W;

        SetRect(&r, i * w, 0, (i + 1) * w - 1, all.bottom);
        Fill(dc, &r, i == g_cur ? RGB(35, 38, 46) : i == g_hot ? RGB(30, 33, 40)
                                                               : RGB(24, 26, 31));
        if (i == g_cur)
        {
            SetRect(&part, r.left, all.bottom - 2, r.right, all.bottom);
            Fill(dc, &part, RGB(0x82, 0xaf, 0x3c));
        }
        SetTextColor(dc, i == g_cur ? RGB(255, 255, 255) : RGB(145, 145, 145));
        part = r;
        part.left += 10;
        if (HasRun(i, w))
        {
            RECT mark;
            int running = Run_IsRunning(t->path);
            SetRect(&mark, r.left + 6, 5, r.left + 6 + RUN_W, all.bottom - 5);
            if (g_hotRun)
                Fill(dc, &mark, RGB(62, 68, 80));
            SetTextColor(dc, running ? RGB(224, 90, 90) : RGB(0x82, 0xaf, 0x3c));
            SelectObject(dc, IconFont());
            DrawTextW(dc, running ? L"\xE73B" : L"\xF5B0", -1, &mark, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dc, Ui_Font());
            SetTextColor(dc, RGB(255, 255, 255));
            part.left = mark.right + 4;
        }
        part.right -= close ? CLOSE_W : 4;
        DrawTextW(dc, name, -1, &part, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

        if (close)
        {
            int overClose = i == g_hot && g_hotClose;
            /* a dot for unsaved tabs, otherwise the x */
            int dot = t->modified && i != g_hot;
            const wchar_t *mark = dot ? L"●" : i == g_hot || i == g_cur ? L"\xE711"
                                                                        : L"";
            SetRect(&part, r.right - CLOSE_W + 3, 5, r.right - 3, all.bottom - 5);
            if (overClose)
                Fill(dc, &part, RGB(100, 100, 106));
            SelectObject(dc, dot ? Ui_Font() : IconFont());
            DrawTextW(dc, mark, -1, &part, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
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
        i = TabAt(lp, &onClose);
        if (i != g_hot || onClose != g_hotClose || OnRun(lp) != g_hotRun)
        {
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
        Redraw();
        return 0;
    case WM_LBUTTONDOWN:
        if (OnRun(lp))
        {
            SendMessageW(g_main, WM_APP_RUN, 0, 0);
            return 0;
        }
        i = TabAt(lp, &onClose);
        if (i >= 0)
            SendMessageW(g_main, WM_APP_TAB, i, onClose);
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
}

void Tabs_Move(int x, int y, int width)
{
    MoveWindow(g_bar, x, y, width, TABS_H, TRUE);
    Redraw(); /* the tab widths follow the bar width */
}