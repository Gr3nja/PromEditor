#include <windows.h>
#include <windowsx.h>
#include "caption.h"
#include "ui.h"
#include "theme.h"

#define ICON_W 36
#define BTN_W 46
#define PANEL_W 32 /* the three buttons left of minimize */

static HMENU g_bar;
static int g_hot;           /* HTMINBUTTON, HTMAXBUTTON, HTCLOSE or 0 */
static int g_menuHot = -1;  /* menu under the mouse, or -1 */
static int g_menuOpen = -1; /* menu whose popup is open, or -1 */
static int g_shown[3], g_panelHot = -1;
#define SETTINGS_W 52
/* settings is a plain button left of the menus */
static const RECT g_settings = {ICON_W, 0, ICON_W + SETTINGS_W, CAPTION};
static int g_settingsHot;
static const RECT g_menus[2] = {{ICON_W + SETTINGS_W, 0, ICON_W + SETTINGS_W + 70, CAPTION},
                                {ICON_W + SETTINGS_W + 70, 0, ICON_W + SETTINGS_W + 126, CAPTION}};
static const wchar_t *g_names[2] = {L"ファイル", L"表示"};

void Caption_Redraw(HWND hwnd)
{
    RECT r;
    GetClientRect(hwnd, &r);
    r.bottom = CAPTION;
    InvalidateRect(hwnd, &r, FALSE);
}

void Caption_SetPanels(int explorer, int terminal, int git)
{
    g_shown[2] = git;
    g_shown[0] = explorer;
    g_shown[1] = terminal;
}

static RECT PanelRect(int width, int i)
{
    RECT r;
    int slot = i == 2 ? 0 : i + 1; /* git, explorer, terminal */
    int x = width - 3 * BTN_W - (3 - slot) * PANEL_W - 4;
    SetRect(&r, x, 3, x + PANEL_W, CAPTION - 3);
    return r;
}

static int PanelAt(HWND hwnd, POINT pt)
{
    RECT c, r;
    int i;
    GetClientRect(hwnd, &c);
    for (i = 0; i < 3; i++)
    {
        r = PanelRect(c.right, i);
        if (PtInRect(&r, pt))
            return i;
    }
    return -1;
}

/* a window with the side bar (0) or the bottom panel (1), filled while shown */
static void PanelIcon(HDC dc, RECT b, int i)
{
    int x = (b.left + b.right) / 2 - 7, y = (b.top + b.bottom) / 2 - 7;
    HGDIOBJ pen = SelectObject(dc, GetStockObject(DC_PEN)), brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    RECT part;

    SetDCPenColor(dc, RGB(204, 204, 204));
    if (i == 2)
    {
        /* a branch; the circles are filled while the panel is shown */
        SetDCBrushColor(dc, RGB(204, 204, 204));
        SelectObject(dc, GetStockObject(g_shown[2] ? DC_BRUSH : NULL_BRUSH));
        MoveToEx(dc, x + 4, y + 4, NULL);
        LineTo(dc, x + 4, y + 10);
        MoveToEx(dc, x + 11, y + 5, NULL);
        LineTo(dc, x + 11, y + 7);
        LineTo(dc, x + 8, y + 10);
        LineTo(dc, x + 4, y + 10);
        Ellipse(dc, x + 2, y, x + 7, y + 5);
        Ellipse(dc, x + 2, y + 10, x + 7, y + 15);
        Ellipse(dc, x + 9, y + 1, x + 14, y + 6);
        SelectObject(dc, pen);
        SelectObject(dc, brush);
        return;
    }
    RoundRect(dc, x, y, x + 15, y + 14, 4, 4);
    if (i == 0)
    {
        MoveToEx(dc, x + 5, y, NULL);
        LineTo(dc, x + 5, y + 14);
        SetRect(&part, x + 1, y + 1, x + 5, y + 13);
    }
    else
    {
        MoveToEx(dc, x, y + 9, NULL);
        LineTo(dc, x + 15, y + 9);
        SetRect(&part, x + 1, y + 10, x + 14, y + 13);
    }
    if (g_shown[i])
    {
        SetDCBrushColor(dc, RGB(204, 204, 204));
        FillRect(dc, &part, (HBRUSH)GetStockObject(DC_BRUSH));
    }
    SelectObject(dc, pen);
    SelectObject(dc, brush);
}

void Caption_SearchRect(int width, RECT *r)
{
    int w = width - SEARCH_X - 3 * BTN_W - 3 * PANEL_W - 40;
    if (w > SEARCH_W)
        w = SEARCH_W;
    if (w < 160)
        w = 0; /* too narrow: hidden */
    SetRect(r, SEARCH_X, 4, SEARCH_X + w, CAPTION - 4);
}

void Caption_Init(HWND hwnd, HMENU bar)
{
    g_bar = bar;
    SetWindowPos(hwnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
}

void Caption_OpenMenu(HWND hwnd, int index)
{
    POINT pt = {g_menus[index].left, CAPTION};
    ClientToScreen(hwnd, &pt);
    g_menuOpen = index;
    Caption_Redraw(hwnd);
    UpdateWindow(hwnd); /* paint the highlight before the menu loop starts */
    TrackPopupMenu(GetSubMenu(g_bar, index), TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd, NULL);
    g_menuOpen = -1;
    g_menuHot = -1;
    Caption_Redraw(hwnd);
}

static int MenuAt(POINT pt)
{
    int i;
    for (i = 0; i < 2; i++)
        if (PtInRect(&g_menus[i], pt))
            return i;
    return -1;
}

static void SetMenuHot(HWND hwnd, int index)
{
    if (index != g_menuHot)
    {
        g_menuHot = index;
        Caption_Redraw(hwnd);
    }
}

static void Text(HDC dc, const wchar_t *s, RECT r, UINT flags)
{
    DrawTextW(dc, s, -1, &r, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | flags);
}

void Caption_Paint(HWND hwnd, HDC screen)
{
    static const int codes[3] = {HTCLOSE, HTMAXBUTTON, HTMINBUTTON};
    const wchar_t *glyphs[3] = {L"\xE8BB", IsZoomed(hwnd) ? L"\xE923" : L"\xE922", L"\xE921"};
    RECT all, r;
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bmp;
    HGDIOBJ oldBmp, oldFont;
    HFONT icons = CreateFontW(-10, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                              0, 0, CLEARTYPE_QUALITY, 0, L"Segoe MDL2 Assets");
    wchar_t title[MAX_PATH + 32];
    int i;

    GetClientRect(hwnd, &all);
    all.bottom = CAPTION;
    bmp = CreateCompatibleBitmap(screen, all.right, CAPTION);
    oldBmp = SelectObject(dc, bmp);
    SetDCBrushColor(dc, RGB(16, 18, 22));
    FillRect(dc, &all, (HBRUSH)GetStockObject(DC_BRUSH));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetForegroundWindow() == hwnd ? RGB(220, 220, 220) : RGB(130, 130, 130));
    DrawIconEx(dc, 10, (CAPTION - 16) / 2, (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, LR_SHARED), 16, 16, 0, NULL, DI_NORMAL);

    oldFont = SelectObject(dc, Ui_Font());
    if (g_settingsHot)
    {
        SetDCBrushColor(dc, RGB(62, 62, 66));
        FillRect(dc, &g_settings, (HBRUSH)GetStockObject(DC_BRUSH));
    }
    Text(dc, L"設定", g_settings, DT_CENTER);
    for (i = 0; i < 2; i++)
    {
        if (i == g_menuHot || i == g_menuOpen)
        {
            SetDCBrushColor(dc, RGB(62, 62, 66));
            FillRect(dc, &g_menus[i], (HBRUSH)GetStockObject(DC_BRUSH));
        }
        Text(dc, g_names[i], g_menus[i], DT_CENTER);
    }
    GetWindowTextW(hwnd, title, ARRAYSIZE(title));
    Caption_SearchRect(all.right, &r);
    SetRect(&r, (r.right > r.left ? r.right : g_menus[1].right) + 16, 0, all.right - 3 * BTN_W - 3 * PANEL_W - 16, CAPTION);
    if (r.right > r.left)
        Text(dc, title, r, DT_CENTER | DT_END_ELLIPSIS);

    for (i = 0; i < 3; i++)
    {
        r = PanelRect(all.right, i);
        if (i == g_panelHot)
        {
            SetDCBrushColor(dc, RGB(62, 62, 66));
            FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
        }
        PanelIcon(dc, r, i);
    }

    SelectObject(dc, icons);
    for (i = 0; i < 3; i++)
    {
        SetRect(&r, all.right - (i + 1) * BTN_W, 0, all.right - i * BTN_W, CAPTION);
        if (g_hot == codes[i])
        {
            SetDCBrushColor(dc, i == 0 ? RGB(196, 43, 28) : RGB(62, 62, 66));
            FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
        }
        Text(dc, glyphs[i], r, DT_CENTER);
    }
    BitBlt(screen, 0, 0, all.right, CAPTION, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBmp);
    DeleteObject(icons);
    DeleteObject(bmp);
    DeleteDC(dc);
}

static int IsButton(WPARAM code)
{
    return code == HTMINBUTTON || code == HTMAXBUTTON || code == HTCLOSE;
}

static int HitTest(HWND hwnd, LPARAM lp)
{
    POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    RECT r;
    ScreenToClient(hwnd, &pt);
    GetClientRect(hwnd, &r);
    if (!IsZoomed(hwnd) && pt.y < 5)
        return pt.x < 8 ? HTTOPLEFT : pt.x >= r.right - 8 ? HTTOPRIGHT
                                                          : HTTOP;
    if (pt.y >= CAPTION)
        return HTCLIENT;
    if (pt.x >= r.right - BTN_W)
        return HTCLOSE;
    if (pt.x >= r.right - 2 * BTN_W)
        return HTMAXBUTTON;
    if (pt.x >= r.right - 3 * BTN_W)
        return HTMINBUTTON;
    if (pt.x < ICON_W)
        return HTSYSMENU;
    return pt.x < g_menus[1].right || PanelAt(hwnd, pt) >= 0 ? HTCLIENT : HTCAPTION;
}

int Caption_Message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT *result)
{
    *result = 0;
    switch (msg)
    {
    case WM_NCCALCSIZE:
    {
        /* keep the normal side and bottom borders, take over the title bar */
        RECT *r = (RECT *)lp;
        LONG top = r->top;
        if (!wp)
            return 0;
        *result = DefWindowProcW(hwnd, msg, wp, lp);
        r->top = top;
        if (IsZoomed(hwnd))
            r->top += GetSystemMetrics(SM_CYSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
        return 1;
    }
    case WM_NCHITTEST:
        *result = DefWindowProcW(hwnd, msg, wp, lp);
        if (*result == HTCLIENT)
            *result = HitTest(hwnd, lp);
        return 1;
    case WM_NCMOUSEMOVE:
    {
        TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE | TME_NONCLIENT, hwnd, 0};
        int hot = IsButton(wp) ? (int)wp : 0;
        TrackMouseEvent(&track);
        if (hot != g_hot)
        {
            g_hot = hot;
            Caption_Redraw(hwnd);
        }
        return 0;
    }
    case WM_NCMOUSELEAVE:
        g_hot = 0;
        Caption_Redraw(hwnd);
        return 0;
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONDBLCLK:
        return IsButton(wp);
    case WM_NCLBUTTONUP:
        if (!IsButton(wp))
            return 0;
        g_hot = 0;
        if (wp == HTMINBUTTON)
            ShowWindow(hwnd, SW_MINIMIZE);
        else if (wp == HTMAXBUTTON)
            ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
        else
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        return 1;
    case WM_LBUTTONDOWN:
    {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int i;
        if (pt.y >= CAPTION)
            return 0;
        i = MenuAt(pt);
        if (PtInRect(&g_settings, pt))
            SendMessageW(hwnd, WM_APP_PANEL, PANEL_SETTINGS, 0);
        else if (i >= 0)
            Caption_OpenMenu(hwnd, i);
        else if (PanelAt(hwnd, pt) >= 0)
            SendMessageW(hwnd, WM_APP_PANEL, PanelAt(hwnd, pt), 0);
        return 1;
    }
    case WM_MOUSEMOVE:
    {
        TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        TrackMouseEvent(&track);
        SetMenuHot(hwnd, MenuAt(pt));
        if (PtInRect(&g_settings, pt) != g_settingsHot)
        {
            g_settingsHot = !g_settingsHot;
            Caption_Redraw(hwnd);
        }
        if (PanelAt(hwnd, pt) != g_panelHot)
        {
            g_panelHot = PanelAt(hwnd, pt);
            Caption_Redraw(hwnd);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        SetMenuHot(hwnd, -1);
        g_panelHot = -1;
        g_settingsHot = 0;
        Caption_Redraw(hwnd);
        return 0;
    case WM_ACTIVATE:
        Caption_Redraw(hwnd);
        return 0;
    }
    return 0;
}