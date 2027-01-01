#define COBJMACROS
#include <windows.h>
#include <shellapi.h>
#include <wincodec.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "account.h"
#include "github.h"
#include "gitsync.h"
#include "ui.h"
#include "theme.h"

#define SIZE_PX 28
#define WM_APP_USER (WM_APP + 3)
#define BACK RGB(24, 26, 31)

typedef struct
{
    int in;
    wchar_t name[64], error[256];
    HBITMAP avatar;
} User;

static HWND g_view;
static User g_user;
static int g_busy, g_waiting, g_again, g_hot, g_retry;
static volatile LONG g_cancel;

/* the picture as a round, smooth-edged bitmap for AlphaBlend */
static HBITMAP Round(const BYTE *data, DWORD size)
{
    IWICImagingFactory *factory = NULL;
    IWICStream *stream = NULL;
    IWICBitmapDecoder *decoder = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICBitmapScaler *scaler = NULL;
    IWICFormatConverter *converter = NULL;
    BITMAPINFO info = {{sizeof(BITMAPINFOHEADER), SIZE_PX, -SIZE_PX, 1, 32, BI_RGB}};
    HBITMAP bitmap = NULL;
    BYTE *bits;
    int x, y, i, j, n, c;

    if (SUCCEEDED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                   &IID_IWICImagingFactory, (void **)&factory)) &&
        SUCCEEDED(IWICImagingFactory_CreateStream(factory, &stream)) &&
        SUCCEEDED(IWICStream_InitializeFromMemory(stream, (BYTE *)data, size)) &&
        SUCCEEDED(IWICImagingFactory_CreateDecoderFromStream(factory, (IStream *)stream, NULL,
                                                             WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(IWICBitmapDecoder_GetFrame(decoder, 0, &frame)) &&
        SUCCEEDED(IWICImagingFactory_CreateBitmapScaler(factory, &scaler)) &&
        SUCCEEDED(IWICBitmapScaler_Initialize(scaler, (IWICBitmapSource *)frame, SIZE_PX, SIZE_PX,
                                              WICBitmapInterpolationModeFant)) &&
        SUCCEEDED(IWICImagingFactory_CreateFormatConverter(factory, &converter)) &&
        SUCCEEDED(IWICFormatConverter_Initialize(converter, (IWICBitmapSource *)scaler,
                                                 &GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                                 NULL, 0.0, WICBitmapPaletteTypeCustom)) &&
        (bitmap = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, (void **)&bits, NULL, 0)) != NULL &&
        SUCCEEDED(IWICFormatConverter_CopyPixels(converter, NULL, SIZE_PX * 4, SIZE_PX * SIZE_PX * 4, bits)))
    {
        for (y = 0; y < SIZE_PX; y++)
            for (x = 0; x < SIZE_PX; x++)
            {
                for (n = 0, i = 0; i < 4; i++) /* how much of the pixel is inside */
                    for (j = 0; j < 4; j++)
                    {
                        int dx = x * 8 + i * 2 + 1 - SIZE_PX * 4, dy = y * 8 + j * 2 + 1 - SIZE_PX * 4;
                        n += dx * dx + dy * dy <= SIZE_PX * SIZE_PX * 16;
                    }
                for (c = 0; c < 4; c++)
                    bits[(y * SIZE_PX + x) * 4 + c] = (BYTE)(bits[(y * SIZE_PX + x) * 4 + c] * n / 16);
            }
    }
    if (converter)
        IWICFormatConverter_Release(converter);
    if (scaler)
        IWICBitmapScaler_Release(scaler);
    if (frame)
        IWICBitmapFrameDecode_Release(frame);
    if (decoder)
        IWICBitmapDecoder_Release(decoder);
    if (stream)
        IWICStream_Release(stream);
    if (factory)
        IWICImagingFactory_Release(factory);
    return bitmap;
}

/* logs in first if asked to, then reads who the token belongs to */
static DWORD WINAPI Worker(LPVOID login)
{
    User *user = (User *)calloc(1, sizeof(User));
    static BYTE picture[1 << 20];
    DWORD size = 0;
    const wchar_t *failed = NULL;

    if (!user)
        return 0;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (login)
        failed = GitHub_Login(g_view, &g_cancel);
    if (failed)
        wcsncpy_s(user->error, ARRAYSIZE(user->error), failed, _TRUNCATE);
    user->in = GitHub_User(user->name, ARRAYSIZE(user->name), picture, sizeof(picture), &size);
    if (size)
        user->avatar = Round(picture, size);
    CoUninitialize();
    if (!PostMessageW(g_view, WM_APP_USER, 0, (LPARAM)user))
        free(user);
    return 0;
}

static void Start(int login)
{
    HANDLE thread;
    if (g_busy)
    {
        g_again = 1;
        return;
    }
    g_busy = 1;
    g_waiting = login;
    g_cancel = 0;
    thread = CreateThread(NULL, 0, Worker, (LPVOID)(INT_PTR)login, 0, NULL);
    if (thread)
        CloseHandle(thread);
    else
        g_busy = g_waiting = 0;
    InvalidateRect(g_view, NULL, FALSE);
}

/* a full-width blue button: a small head and shoulders, then the text */
static void DrawLogin(HDC dc, const RECT *all)
{
    const wchar_t *label = L"GitHubにログイン";
    COLORREF blue = g_hot ? RGB(31, 122, 230) : RGB(3, 102, 214);
    RECT b = {6, 7, all->right - 6, all->bottom - 5}, text;
    HPEN pen = CreatePen(PS_SOLID, 1, RAW_RGB(255, 255, 255));
    HGDIOBJ old;
    SIZE size = {0};
    int x, y = (b.top + b.bottom) / 2;

    SelectObject(dc, GetStockObject(DC_BRUSH));
    SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, blue);
    SetDCPenColor(dc, blue);
    RoundRect(dc, b.left, b.top, b.right, b.bottom, 10, 10);

    SelectObject(dc, Ui_Font());
    GetTextExtentPoint32W(dc, label, (int)wcslen(label), &size);
    x = (b.left + b.right - size.cx - 20) / 2; /* icon and text, centered */
    if (x < b.left + 6)
        x = b.left + 6;
    old = SelectObject(dc, pen);
    SelectObject(dc, GetStockObject(NULL_BRUSH));
    Ellipse(dc, x + 3, y - 8, x + 11, y);
    Arc(dc, x, y + 1, x + 15, y + 15, x + 14, y + 7, x, y + 7);
    SelectObject(dc, old);
    DeleteObject(pen);

    text = b;
    text.left = x + 20;
    text.right -= 4;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RAW_RGB(255, 255, 255));
    DrawTextW(dc, label, -1, &text, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
}

static void Paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT all, line, text;
    const wchar_t *label;

    GetClientRect(hwnd, &all);
    line = all;
    line.bottom = 1;
    text = all;
    text.left = 44;
    text.right -= 8;
    SetDCBrushColor(dc, g_hot && g_user.in ? RGB(42, 46, 55) : BACK);
    FillRect(dc, &all, (HBRUSH)GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, RGB(46, 50, 62));
    FillRect(dc, &line, (HBRUSH)GetStockObject(DC_BRUSH));
    if (!g_user.in && (g_waiting || !g_busy))
    {
        DrawLogin(dc, &all);
        EndPaint(hwnd, &ps);
        return;
    }
    if (g_user.avatar)
    {
        HDC memory = CreateCompatibleDC(dc);
        HGDIOBJ old = SelectObject(memory, g_user.avatar);
        BLENDFUNCTION blend = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        AlphaBlend(dc, 8, 7, SIZE_PX, SIZE_PX, memory, 0, 0, SIZE_PX, SIZE_PX, blend);
        SelectObject(memory, old);
        DeleteDC(memory);
    }
    else /* a head and shoulders */
    {
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(170, 175, 186));
        HGDIOBJ old = SelectObject(dc, pen);
        SelectObject(dc, GetStockObject(NULL_BRUSH));
        Ellipse(dc, 9, 8, 35, 34);
        Ellipse(dc, 18, 13, 27, 22);
        Arc(dc, 13, 23, 32, 41, 30, 30, 14, 30);
        SelectObject(dc, old);
        DeleteObject(pen);
    }
    label = g_user.in ? g_user.name : L"確認中…";
    SelectObject(dc, Ui_Font());
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(214, 217, 224));
    DrawTextW(dc, label, -1, &text, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    EndPaint(hwnd, &ps);
}

static void Menu(HWND hwnd)
{
    HMENU menu = CreatePopupMenu();
    POINT pt;
    int id;
    AppendMenuW(menu, MF_STRING, 1, L"GitHubのプロフィールを開く");
    AppendMenuW(menu, MF_STRING, 2, L"ログアウト");
    GetCursorPos(&pt);
    id = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd, NULL);
    DestroyMenu(menu);
    if (id == 1)
    {
        wchar_t url[128];
        swprintf_s(url, ARRAYSIZE(url), L"https://github.com/%s", g_user.name);
        ShellExecuteW(hwnd, L"open", url, NULL, NULL, SW_SHOWNORMAL);
    }
    else if (id == 2)
    {
        GitHub_Forget();
        if (g_user.avatar)
            DeleteObject(g_user.avatar);
        memset(&g_user, 0, sizeof(g_user));
        InvalidateRect(hwnd, NULL, FALSE);
    }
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
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_MOUSEMOVE:
    {
        TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&track);
        if (!g_hot)
        {
            g_hot = 1;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        g_hot = 0;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_LBUTTONUP:
        if (g_waiting) /* clicked again: a new code */
        {
            g_retry = 1;
            InterlockedExchange(&g_cancel, 1);
        }
        else if (g_user.in)
            Menu(hwnd);
        else if (!g_busy)
            Start(1);
        return 0;
    case WM_APP_SYNCCODE:
        if (GitHub_ShowCode(GetAncestor(hwnd, GA_ROOT), (const wchar_t *)lp))
            return 1;
        InterlockedExchange(&g_cancel, 1); /* no message for this */
        return 0;
    case WM_APP_USER:
    {
        User *user = (User *)lp;
        if (g_user.avatar)
            DeleteObject(g_user.avatar);
        g_user = *user;
        free(user);
        g_busy = g_waiting = 0;
        InvalidateRect(hwnd, NULL, FALSE);
        if (g_user.error[0] && !g_cancel)
            MessageBeep(MB_ICONWARNING), GitHub_Error(GetAncestor(hwnd, GA_ROOT), g_user.error);
        if (g_again || g_retry)
        {
            int login = g_retry && !g_user.in;
            g_again = g_retry = 0;
            Start(login);
        }
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void Account_Create(HWND parent, HINSTANCE inst)
{
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = ViewProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_HAND);
    wc.lpszClassName = L"PromAccount";
    RegisterClassW(&wc);
    g_view = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD, 0, 0, 0, 0, parent, NULL, inst, NULL);
    Start(0);
}

void Account_Move(int show, int x, int y, int width)
{
    if (show)
        MoveWindow(g_view, x, y, width, ACCOUNT_H, TRUE);
    ShowWindow(g_view, show ? SW_SHOW : SW_HIDE);
}

void Account_Refresh(void)
{
    if (g_view)
        Start(0);
}
