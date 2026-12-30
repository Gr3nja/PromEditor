#include <windows.h>
#include <dwmapi.h>
#include "ui.h"

/* undocumented menu bar drawing messages */
#define WM_UAHDRAWMENU 0x0091
#define WM_UAHDRAWMENUITEM 0x0092
typedef struct
{
    HMENU hmenu;
    HDC hdc;
    DWORD flags;
} UAHMENU;
typedef struct
{
    DRAWITEMSTRUCT dis;
    UAHMENU um;
    int position;
} UAHDRAWITEM;

static void Fill(HDC dc, const RECT *r, COLORREF color)
{
    SetDCBrushColor(dc, color);
    FillRect(dc, r, (HBRUSH)GetStockObject(DC_BRUSH));
}

HFONT Ui_Font(void)
{
    static HFONT font;
    if (!font)
        font = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                           0, 0, CLEARTYPE_QUALITY, 0, L"Yu Gothic UI");
    return font;
}

void Ui_InitDarkMode(void)
{
    /* uxtheme ordinal 135 (Windows 10 1903+): dark menus and scroll bars */
    typedef int(WINAPI * SetModeFn)(int);
    HMODULE ux = LoadLibraryW(L"uxtheme.dll");
    SetModeFn setMode = ux ? (SetModeFn)GetProcAddress(ux, MAKEINTRESOURCEA(135)) : NULL;
    if (setMode)
        setMode(2);
}

void Ui_DarkTitleBar(HWND hwnd)
{
    BOOL on = TRUE;
    DwmSetWindowAttribute(hwnd, 20, &on, sizeof(on));
}

int Ui_MenuMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT *result)
{
    *result = 0;
    if (msg == WM_UAHDRAWMENU)
    {
        UAHMENU *um = (UAHMENU *)lp;
        MENUBARINFO info = {sizeof(info)};
        RECT win, r;
        GetMenuBarInfo(hwnd, OBJID_MENU, 0, &info);
        GetWindowRect(hwnd, &win);
        r = info.rcBar;
        OffsetRect(&r, -win.left, -win.top);
        Fill(um->hdc, &r, RGB(37, 37, 38));
        return 1;
    }
    if (msg == WM_UAHDRAWMENUITEM)
    {
        UAHDRAWITEM *item = (UAHDRAWITEM *)lp;
        wchar_t text[64] = L"";
        UINT state = item->dis.itemState;
        DWORD flags = DT_CENTER | DT_VCENTER | DT_SINGLELINE;
        GetMenuStringW(item->um.hmenu, item->position, text, 64, MF_BYPOSITION);
        if (state & ODS_NOACCEL)
            flags |= DT_HIDEPREFIX;
        Fill(item->um.hdc, &item->dis.rcItem,
             (state & (ODS_HOTLIGHT | ODS_SELECTED)) ? RGB(62, 62, 66) : RGB(37, 37, 38));
        SetBkMode(item->um.hdc, TRANSPARENT);
        SetTextColor(item->um.hdc, RGB(220, 220, 220));
        DrawTextW(item->um.hdc, text, -1, &item->dis.rcItem, flags);
        return 1;
    }
    if (msg == WM_NCPAINT || msg == WM_NCACTIVATE)
    {
        /* paint over the bright line under the menu bar */
        RECT client, win;
        HDC dc;
        *result = DefWindowProcW(hwnd, msg, wp, lp);
        GetClientRect(hwnd, &client);
        MapWindowPoints(hwnd, NULL, (POINT *)&client, 2);
        GetWindowRect(hwnd, &win);
        OffsetRect(&client, -win.left, -win.top);
        client.bottom = client.top;
        client.top--;
        dc = GetWindowDC(hwnd);
        Fill(dc, &client, RGB(37, 37, 38));
        ReleaseDC(hwnd, dc);
        return 1;
    }
    return 0;
}