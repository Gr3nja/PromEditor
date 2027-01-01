/* read-only image view, shown in place of the editor (decoded by Windows Imaging Component) */
#define COBJMACROS
#include <windows.h>
#include <windowsx.h>
#include <wincodec.h>
#include <stdio.h>
#include <wchar.h>
#include "image.h"
#include "tabs.h" /* TABS_MAX */
#include "ui.h"
#define THEME_AREA 1
#include "theme.h"

#define MAX_PIXELS 100000000
#define ZOOM_MIN 0.02
#define ZOOM_MAX 32.0

static HWND g_main, g_view;
static IWICImagingFactory *g_factory;
static IWICBitmap *g_source; /* the decoded image */
static HBITMAP g_dib;        /* g_source at g_dibW x g_dibH */
static int g_width, g_height, g_dibW, g_dibH;
static double g_zoom;         /* 0 = fit to the window */
static double g_panX, g_panY; /* offset from the center */
static POINT g_grab;
static int g_drag;

/* files that are not text: their tab shows a message in this view instead */
static wchar_t g_unreadable[TABS_MAX + 1][MAX_PATH];
static int g_nextUnreadable, g_message;

int Image_IsUnreadable(const wchar_t *path)
{
    int i;
    for (i = 0; path[0] && i < ARRAYSIZE(g_unreadable); i++)
        if (!_wcsicmp(g_unreadable[i], path))
            return 1;
    return 0;
}

void Image_SetUnreadable(const wchar_t *path, int on)
{
    int i;
    for (i = 0; i < ARRAYSIZE(g_unreadable); i++)
        if (!_wcsicmp(g_unreadable[i], path))
            g_unreadable[i][0] = 0;
    if (!on)
        return;
    for (i = 0; i < ARRAYSIZE(g_unreadable) && g_unreadable[i][0]; i++)
        ;
    if (i == ARRAYSIZE(g_unreadable)) /* full: the oldest slot goes */
        i = g_nextUnreadable = (g_nextUnreadable + 1) % ARRAYSIZE(g_unreadable);
    wcsncpy_s(g_unreadable[i], MAX_PATH, path, _TRUNCATE);
}

int Image_IsImage(const wchar_t *path)
{
    static const wchar_t *TYPES[] = {L".png", L".jpg", L".jpeg", L".gif", L".bmp", L".ico", L".tif", L".tiff", L".webp"};
    const wchar_t *ext = wcsrchr(path, L'.');
    int i;
    if (Image_IsUnreadable(path))
        return 1; /* view only, like an image */
    for (i = 0; ext && i < ARRAYSIZE(TYPES); i++)
        if (!_wcsicmp(ext, TYPES[i]))
            return 1;
    return 0;
}

static void Unload(void)
{
    if (g_dib)
        DeleteObject(g_dib);
    if (g_source)
        IWICBitmap_Release(g_source);
    g_dib = NULL;
    g_source = NULL;
    g_width = g_height = g_dibW = g_dibH = 0;
}

int Image_Load(const wchar_t *path)
{
    IWICBitmapDecoder *decoder = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICFormatConverter *convert = NULL;
    UINT w = 0, h = 0;

    Unload();
    g_zoom = g_panX = g_panY = 0;
    InvalidateRect(g_view, NULL, FALSE);
    g_message = Image_IsUnreadable(path);
    if (g_message)
        return 1;
    if (!g_factory &&
        FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IWICImagingFactory, (void **)&g_factory)))
        return 0;
    if (SUCCEEDED(IWICImagingFactory_CreateDecoderFromFilename(g_factory, path, NULL, GENERIC_READ,
                                                               WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(IWICBitmapDecoder_GetFrame(decoder, 0, &frame)) &&
        SUCCEEDED(IWICBitmapFrameDecode_GetSize(frame, &w, &h)) &&
        w && h && (unsigned long long)w * h <= MAX_PIXELS &&
        SUCCEEDED(IWICImagingFactory_CreateFormatConverter(g_factory, &convert)) &&
        SUCCEEDED(IWICFormatConverter_Initialize(convert, (IWICBitmapSource *)frame,
                                                 &GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                                 NULL, 0.0, WICBitmapPaletteTypeCustom)) &&
        /* copy everything now so that the file is not kept open */
        SUCCEEDED(IWICImagingFactory_CreateBitmapFromSource(g_factory, (IWICBitmapSource *)convert,
                                                            WICBitmapCacheOnLoad, &g_source)))
    {
        g_width = (int)w;
        g_height = (int)h;
    }
    if (convert)
        IWICFormatConverter_Release(convert);
    if (frame)
        IWICBitmapFrameDecode_Release(frame);
    if (decoder)
        IWICBitmapDecoder_Release(decoder);
    return g_source != NULL;
}

static double Scale(void)
{
    RECT r;
    double x, y, fit;
    if (g_zoom > 0 || !g_width)
        return g_zoom > 0 ? g_zoom : 1.0;
    GetClientRect(g_view, &r);
    x = (double)(r.right - 32) / g_width;
    y = (double)(r.bottom - 32) / g_height;
    fit = x < y ? x : y;
    /* small images are not enlarged */
    return fit > 1.0 ? 1.0 : fit < ZOOM_MIN ? ZOOM_MIN
                                            : fit;
}

/* a shrunk copy is resampled smoothly; enlarged views stretch the original pixels */
static int MakeDib(int w, int h)
{
    BITMAPINFO info = {0};
    IWICBitmapScaler *scaler = NULL;
    void *bits = NULL;
    int ok = 0;

    if (g_dib && g_dibW == w && g_dibH == h)
        return 1;
    if (g_dib)
        DeleteObject(g_dib);
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = -h;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    g_dib = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!g_dib)
        return 0;
    if (w == g_width && h == g_height)
        ok = SUCCEEDED(IWICBitmap_CopyPixels(g_source, NULL, w * 4, w * h * 4, (BYTE *)bits));
    else if (SUCCEEDED(IWICImagingFactory_CreateBitmapScaler(g_factory, &scaler)) &&
             SUCCEEDED(IWICBitmapScaler_Initialize(scaler, (IWICBitmapSource *)g_source, w, h,
                                                   WICBitmapInterpolationModeFant)))
        ok = SUCCEEDED(IWICBitmapScaler_CopyPixels(scaler, NULL, w * 4, w * h * 4, (BYTE *)bits));
    if (scaler)
        IWICBitmapScaler_Release(scaler);
    if (!ok)
    {
        DeleteObject(g_dib);
        g_dib = NULL;
        return 0;
    }
    g_dibW = w;
    g_dibH = h;
    return 1;
}

static void Fill(HDC dc, const RECT *r, COLORREF color)
{
    SetDCBrushColor(dc, color);
    FillRect(dc, r, (HBRUSH)GetStockObject(DC_BRUSH));
}

/* checkerboard behind transparent parts */
static void Checker(HDC dc, const RECT *image, const RECT *view)
{
    RECT seen, cell, part;
    int x, y;
    if (!IntersectRect(&seen, image, view))
        return;
    Fill(dc, &seen, RGB(52, 56, 66));
    for (y = seen.top / 12; y * 12 < seen.bottom; y++)
        for (x = seen.left / 12; x * 12 < seen.right; x++)
            if ((x + y) & 1)
            {
                SetRect(&cell, x * 12, y * 12, x * 12 + 12, y * 12 + 12);
                if (IntersectRect(&part, &cell, &seen))
                    Fill(dc, &part, RGB(66, 70, 82));
            }
}

static void Paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC screen = BeginPaint(hwnd, &ps), dc = CreateCompatibleDC(screen), mem;
    RECT all, to;
    HBITMAP back;
    HGDIOBJ oldBack, old;
    double scale = Scale();
    int w, h, srcW, srcH;

    GetClientRect(hwnd, &all);
    back = CreateCompatibleBitmap(screen, all.right, all.bottom);
    oldBack = SelectObject(dc, back);
    Fill(dc, &all, RGB(18, 20, 24));

    w = (int)(g_width * scale + 0.5);
    h = (int)(g_height * scale + 0.5);
    w = w < 1 ? 1 : w;
    h = h < 1 ? 1 : h;
    srcW = scale < 1.0 ? w : g_width;
    srcH = scale < 1.0 ? h : g_height;
    if (g_source && MakeDib(srcW, srcH))
    {
        BLENDFUNCTION blend = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        to.left = (all.right - w) / 2 + (int)g_panX;
        to.top = (all.bottom - h) / 2 + (int)g_panY;
        to.right = to.left + w;
        to.bottom = to.top + h;
        Checker(dc, &to, &all);
        mem = CreateCompatibleDC(screen);
        old = SelectObject(mem, g_dib);
        AlphaBlend(dc, to.left, to.top, w, h, mem, 0, 0, srcW, srcH, blend);
        SelectObject(mem, old);
        DeleteDC(mem);
    }
    else
    {
        old = SelectObject(dc, Ui_Font());
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(170, 175, 186));
        DrawTextW(dc, g_message ? L"文字コードを判別できません(バイナリなど)。" : L"画像を表示できません", -1, &all, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, old);
    }
    BitBlt(screen, 0, 0, all.right, all.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldBack);
    DeleteObject(back);
    DeleteDC(dc);
    EndPaint(hwnd, &ps);
}

static void Changed(void)
{
    InvalidateRect(g_view, NULL, FALSE);
    SendMessageW(g_main, WM_APP_IMAGE, 0, 0);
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
    case WM_SIZE:
        Changed(); /* the fitted zoom follows the window */
        return 0;
    case WM_MOUSEWHEEL:
    {
        double before = Scale(), after = before * (GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1.25 : 0.8);
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        RECT r;
        after = after < ZOOM_MIN ? ZOOM_MIN : after > ZOOM_MAX ? ZOOM_MAX
                                                               : after;
        ScreenToClient(hwnd, &pt);
        GetClientRect(hwnd, &r);
        /* keep the point under the mouse in place */
        g_panX = (pt.x - r.right / 2) - (pt.x - r.right / 2 - g_panX) * after / before;
        g_panY = (pt.y - r.bottom / 2) - (pt.y - r.bottom / 2 - g_panY) * after / before;
        g_zoom = after;
        Changed();
        return 0;
    }
    case WM_LBUTTONDBLCLK:
        g_zoom = g_zoom > 0 ? 0 : 1.0;
        g_panX = g_panY = 0;
        Changed();
        return 0;
    case WM_LBUTTONDOWN:
        g_drag = 1;
        g_grab.x = GET_X_LPARAM(lp);
        g_grab.y = GET_Y_LPARAM(lp);
        SetFocus(hwnd);
        SetCapture(hwnd);
        return 0;
    case WM_MOUSEMOVE:
        if (g_drag)
        {
            g_panX += GET_X_LPARAM(lp) - g_grab.x;
            g_panY += GET_Y_LPARAM(lp) - g_grab.y;
            g_grab.x = GET_X_LPARAM(lp);
            g_grab.y = GET_Y_LPARAM(lp);
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_drag)
            ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        g_drag = 0;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void Image_Create(HWND main, HINSTANCE inst)
{
    WNDCLASSW wc = {0};
    g_main = main;
    wc.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = ViewProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"PromEditorImage";
    RegisterClassW(&wc);
    g_view = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD, 0, 0, 0, 0, main, NULL, inst, NULL);
}

void Image_Show(int x, int y, int width, int height)
{
    MoveWindow(g_view, x, y, width, height, TRUE);
    ShowWindow(g_view, SW_SHOW);
}

void Image_Hide(void)
{
    ShowWindow(g_view, SW_HIDE);
}

void Image_Info(wchar_t *text, int count)
{
    if (g_source)
        swprintf_s(text, count, L"%d × %d      %d%%      画像", g_width, g_height, (int)(Scale() * 100 + 0.5));
    else
        wcscpy_s(text, count, g_message ? L"" : L"画像");
}