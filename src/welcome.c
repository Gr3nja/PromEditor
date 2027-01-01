/* the welcome page, shown in place of the editor */
#include <windows.h>
#include <windowsx.h>
#include "welcome.h"
#include "ui.h"
#define THEME_AREA 1
#include "theme.h"

#define BACK RGB(18, 20, 24) /* the editor's color */
#define ITEMS 4
#define ITEM_W 320
#define ITEM_H 36
#define TITLE_H 80
#define LOGO 40
#define LOGO_GAP 14
#define FADE_MS 140

static HWND g_main, g_view;
static int g_ids[ITEMS], g_hot = -1;
static HFONT g_title;
static HICON g_logo;
static ULONGLONG g_shown; /* when the page appeared, for the fade */

static RECT Item(int i)
{
    RECT all, r;
    int left, top;
    GetClientRect(g_view, &all);
    left = (all.right - ITEM_W) / 2;
    top = (all.bottom - TITLE_H - ITEMS * ITEM_H) / 2;
    top = (top < 0 ? 0 : top) + TITLE_H + i * ITEM_H;
    SetRect(&r, left, top, left + ITEM_W, top + ITEM_H - 4);
    return r;
}

static int ItemAt(LPARAM lp)
{
    POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    int i;
    for (i = 0; i < ITEMS; i++)
    {
        RECT r = Item(i);
        if (PtInRect(&r, pt))
            return i;
    }
    return -1;
}

static void Paint(HWND hwnd)
{
    static const wchar_t *names[ITEMS] = {L"新規ファイル", L"ファイルを開く", L"フォルダーを開く", L"カスタマイズする"};
    static const wchar_t *keys[ITEMS] = {L"Ctrl+N", L"Ctrl+O", L"", L""};
    PAINTSTRUCT ps;
    HDC screen = BeginPaint(hwnd, &ps), dc = CreateCompatibleDC(screen);
    RECT all, r, text;
    HBITMAP bmp;
    HGDIOBJ oldBmp, oldFont;
    int i;

    GetClientRect(hwnd, &all);
    bmp = CreateCompatibleBitmap(screen, all.right, all.bottom);
    oldBmp = SelectObject(dc, bmp);
    oldFont = SelectObject(dc, g_title);
    SetDCBrushColor(dc, BACK);
    FillRect(dc, &all, (HBRUSH)GetStockObject(DC_BRUSH));
    SetBkMode(dc, TRANSPARENT);

    r = Item(0);
    {
        /* the logo and the name, centered together */
        SIZE size;
        int x, y = r.top - TITLE_H;
        GetTextExtentPoint32W(dc, L"PromEditor", 10, &size);
        x = (all.right - LOGO - LOGO_GAP - size.cx) / 2;
        DrawIconEx(dc, x, y + (TITLE_H - 16 - LOGO) / 2, g_logo, LOGO, LOGO, 0, NULL, DI_NORMAL);
        SetRect(&text, x + LOGO + LOGO_GAP, y, all.right, r.top - 16);
        SetTextColor(dc, RGB(212, 212, 212));
        DrawTextW(dc, L"PromEditor", -1, &text, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    SelectObject(dc, Ui_Font());
    for (i = 0; i < ITEMS; i++)
    {
        r = Item(i);
        if (i == g_hot)
        {
            SetDCBrushColor(dc, RGB(42, 46, 55));
            FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
        }
        text = r;
        InflateRect(&text, -14, 0);
        SetTextColor(dc, RGB(97, 175, 239));
        DrawTextW(dc, names[i], -1, &text, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SetTextColor(dc, RGB(133, 133, 133));
        DrawTextW(dc, keys[i], -1, &text, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }
    {
        /* fade in: blend the finished page over the plain background */
        ULONGLONG age = GetTickCount64() - g_shown;
        if (age < FADE_MS)
        {
            BLENDFUNCTION blend = {AC_SRC_OVER, 0, (BYTE)(255 * age / FADE_MS), 0};
            HDC out = CreateCompatibleDC(screen);
            HBITMAP frame = CreateCompatibleBitmap(screen, all.right, all.bottom);
            HGDIOBJ before = SelectObject(out, frame);
            SetDCBrushColor(out, BACK);
            FillRect(out, &all, (HBRUSH)GetStockObject(DC_BRUSH));
            AlphaBlend(out, 0, 0, all.right, all.bottom, dc, 0, 0, all.right, all.bottom, blend);
            BitBlt(screen, 0, 0, all.right, all.bottom, out, 0, 0, SRCCOPY);
            SelectObject(out, before);
            DeleteObject(frame);
            DeleteDC(out);
        }
        else
            BitBlt(screen, 0, 0, all.right, all.bottom, dc, 0, 0, SRCCOPY);
    }
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
    EndPaint(hwnd, &ps);
}

static void SetHot(int i)
{
    if (i == g_hot)
        return;
    g_hot = i;
    InvalidateRect(g_view, NULL, FALSE);
}

static LRESULT CALLBACK ViewProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_TIMER:
        if (GetTickCount64() - g_shown >= FADE_MS)
            KillTimer(hwnd, 1);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_SIZE:
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_MOUSEMOVE:
    {
        TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&track);
        SetHot(ItemAt(lp));
        return 0;
    }
    case WM_MOUSELEAVE:
        SetHot(-1);
        return 0;
    case WM_SETCURSOR:
        if (g_hot >= 0)
        {
            SetCursor(LoadCursorW(NULL, IDC_HAND));
            return TRUE;
        }
        break;
    case WM_LBUTTONUP:
    {
        int i = ItemAt(lp);
        if (i >= 0)
        {
            SetHot(-1);
            PostMessageW(g_main, WM_COMMAND, g_ids[i], 0);
        }
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void Welcome_Create(HWND main, HINSTANCE inst, int newId, int openId, int folderId, int settingsId)
{
    WNDCLASSW wc = {0};
    g_main = main;
    g_ids[0] = newId;
    g_ids[1] = openId;
    g_ids[2] = folderId;
    g_ids[3] = settingsId;
    wc.lpfnWndProc = ViewProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"PromEditorWelcome";
    RegisterClassW(&wc);
    g_title = CreateFontW(-34, 0, 0, 0, FW_LIGHT, 0, 0, 0, DEFAULT_CHARSET,
                          0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_logo = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, LOGO, LOGO, 0); /* see app.rc */
    g_view = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD, 0, 0, 0, 0, main, NULL, inst, NULL);
}

void Welcome_Show(int x, int y, int width, int height)
{
    MoveWindow(g_view, x, y, width, height, TRUE);
    if (!(GetWindowLongW(g_view, GWL_STYLE) & WS_VISIBLE))
    {
        g_shown = GetTickCount64();
        SetTimer(g_view, 1, 15, NULL);
    }
    SetWindowPos(g_view, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void Welcome_Hide(void)
{
    ShowWindow(g_view, SW_HIDE);
}
