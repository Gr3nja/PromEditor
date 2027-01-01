#include <windows.h>
#include <dwmapi.h>
#include <windowsx.h>
#include <commctrl.h>
#include "ui.h"

HFONT Ui_Font(void)
{
    static HFONT font;
    if (!font)
        font = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                           0, 0, CLEARTYPE_QUALITY, 0, L"Yu Gothic UI");
    return font;
}

/* GDI does not smooth edges: draw four times as enlarged, then shrink */
#define SS 4
void Ui_Smooth(HDC dc, const RECT *r, int radius, COLORREF fill, COLORREF border, const POINT *line, int points,
               COLORREF ink)
{
    int w = r->right - r->left, h = r->bottom - r->top, i, x, y, sx, sy, c;
    BITMAPINFO info = {{sizeof(BITMAPINFOHEADER), 0, 0, 1, 32, BI_RGB}};
    BYTE *enlarged = NULL, *shrunk = NULL;
    HDC big, out;
    HBITMAP bigBmp, outBmp;
    HGDIOBJ oldBig, oldOut, oldPen, oldBrush;
    HPEN pen;
    if (w <= 0 || h <= 0)
        return;
    big = CreateCompatibleDC(dc);
    out = CreateCompatibleDC(dc);
    info.bmiHeader.biWidth = w * SS;
    info.bmiHeader.biHeight = -h * SS;
    bigBmp = CreateDIBSection(dc, &info, DIB_RGB_COLORS, (void **)&enlarged, NULL, 0);
    info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = -h;
    outBmp = CreateDIBSection(dc, &info, DIB_RGB_COLORS, (void **)&shrunk, NULL, 0);
    if (bigBmp && outBmp)
    {
        oldBig = SelectObject(big, bigBmp);
        oldOut = SelectObject(out, outBmp);
        /* what is behind, so the corners blend into it */
        SetStretchBltMode(big, COLORONCOLOR);
        StretchBlt(big, 0, 0, w * SS, h * SS, dc, r->left, r->top, w, h, SRCCOPY);
        pen = CreatePen(PS_INSIDEFRAME, SS, border);
        oldPen = SelectObject(big, pen);
        oldBrush = SelectObject(big, GetStockObject(DC_BRUSH));
        SetDCBrushColor(big, fill);
        RoundRect(big, 0, 0, w * SS, h * SS, radius * 2 * SS, radius * 2 * SS);
        SelectObject(big, oldPen);
        DeleteObject(pen);
        if (points > 1) /* a check mark or an arrow; in r's own coordinates */
        {
            pen = CreatePen(PS_SOLID, SS * 3 / 2, ink);
            oldPen = SelectObject(big, pen);
            MoveToEx(big, line[0].x * SS, line[0].y * SS, NULL);
            for (i = 1; i < points; i++)
                LineTo(big, line[i].x * SS, line[i].y * SS);
            SelectObject(big, oldPen);
            DeleteObject(pen);
        }
        GdiFlush();
        /* average each SS x SS block; HALFTONE does not do this everywhere */
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++)
                for (c = 0; c < 4; c++)
                {
                    int sum = 0;
                    for (sy = 0; sy < SS; sy++)
                        for (sx = 0; sx < SS; sx++)
                            sum += enlarged[((y * SS + sy) * w * SS + x * SS + sx) * 4 + c];
                    shrunk[(y * w + x) * 4 + c] = (BYTE)((sum + SS * SS / 2) / (SS * SS));
                }
        BitBlt(dc, r->left, r->top, w, h, out, 0, 0, SRCCOPY);
        SelectObject(big, oldBrush);
        SelectObject(big, oldBig);
        SelectObject(out, oldOut);
    }
    DeleteObject(bigBmp);
    DeleteObject(outBmp);
    DeleteDC(big);
    DeleteDC(out);
}

void Ui_InitDarkMode(int dark)
{
    /* uxtheme ordinal 135 (Windows 10 1903+): dark menus and scroll bars */
    typedef int(WINAPI * SetModeFn)(int);
    HMODULE ux = LoadLibraryW(L"uxtheme.dll");
    SetModeFn setMode = ux ? (SetModeFn)GetProcAddress(ux, MAKEINTRESOURCEA(135)) : NULL;
    if (setMode)
        setMode(dark ? 2 : 3);
    {
        /* ordinal 136: menus made earlier take the new mode */
        typedef void(WINAPI * FlushFn)(void);
        FlushFn flush = ux ? (FlushFn)GetProcAddress(ux, MAKEINTRESOURCEA(136)) : NULL;
        if (flush)
            flush();
    }
}

void Ui_DarkTitleBar(HWND hwnd)
{
    BOOL on = TRUE;
    DwmSetWindowAttribute(hwnd, 20, &on, sizeof(on));
}

/* a list box with a thin bar of our own instead of the system's */
static int Thumb(HWND list, RECT *t, int *rows, int *count)
{
    RECT c;
    int item = (int)SendMessageW(list, LB_GETITEMHEIGHT, 0, 0), h, size, top;
    GetClientRect(list, &c);
    *count = (int)SendMessageW(list, LB_GETCOUNT, 0, 0);
    *rows = item > 0 ? c.bottom / item : 0;
    if (*rows <= 0 || *count <= *rows)
        return 0;
    h = c.bottom;
    size = h * *rows / *count;
    if (size < 24)
        size = 24;
    top = (h - size) * (int)SendMessageW(list, LB_GETTOPINDEX, 0, 0) / (*count - *rows);
    SetRect(t, c.right - 6, top, c.right - 2, top + size);
    return 1;
}

static LRESULT CALLBACK ListProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR unused)
{
    static HWND drag;
    RECT t, c;
    int rows, count;
    LRESULT result;
    (void)id;
    (void)unused;
    GetClientRect(hwnd, &c);
    if (msg == WM_LBUTTONDOWN && GET_X_LPARAM(lp) >= c.right - 10 && Thumb(hwnd, &t, &rows, &count))
    {
        drag = hwnd;
        SetCapture(hwnd);
        msg = WM_MOUSEMOVE;
    }
    if (drag == hwnd && (msg == WM_MOUSEMOVE || msg == WM_LBUTTONUP))
    {
        if (msg == WM_LBUTTONUP || !Thumb(hwnd, &t, &rows, &count))
        {
            drag = NULL;
            ReleaseCapture();
        }
        else if (c.bottom > t.bottom - t.top)
        {
            int y = GET_Y_LPARAM(lp) - (t.bottom - t.top) / 2;
            SendMessageW(hwnd, LB_SETTOPINDEX, y > 0 ? y * (count - rows) / (c.bottom - (t.bottom - t.top)) : 0, 0);
            InvalidateRect(hwnd, NULL, TRUE);
        }
        return 0;
    }
    if (msg == WM_MOUSEWHEEL)
    {
        int top = (int)SendMessageW(hwnd, LB_GETTOPINDEX, 0, 0) - GET_WHEEL_DELTA_WPARAM(wp) * 3 / WHEEL_DELTA;
        SendMessageW(hwnd, LB_SETTOPINDEX, top > 0 ? top : 0, 0);
        InvalidateRect(hwnd, NULL, TRUE);
        return 0;
    }
    if (msg == WM_KEYDOWN)
        InvalidateRect(hwnd, NULL, TRUE);
    result = DefSubclassProc(hwnd, msg, wp, lp);
    /* redrawn after whatever repaints rows */
    if ((msg == WM_PAINT || msg == WM_MOUSEMOVE || msg == LB_SETCURSEL || msg == WM_SETFOCUS || msg == WM_KILLFOCUS) &&
        Thumb(hwnd, &t, &rows, &count))
    {
        HDC dc = GetDC(hwnd);
        SetDCBrushColor(dc, RGB(82, 90, 106));
        FillRect(dc, &t, (HBRUSH)GetStockObject(DC_BRUSH));
        ReleaseDC(hwnd, dc);
    }
    return result;
}

void Ui_ThinList(HWND list)
{
    SetWindowSubclass(list, ListProc, 2, 0);
}