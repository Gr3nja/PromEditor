/* small overview of the document, right of the editor */
#include <windows.h>
#include <windowsx.h>
#include "Scintilla.h"
#include "minimap.h"
#define THEME_AREA 1
#include "theme.h"

#define PITCH 3 /* pixels per line: 2 drawn + 1 gap */
#define PAD 8
#define LINE_BYTES 400
#define BACK RGB(18, 20, 24)

/* one map for each view of a split; g_edit and g_map are the pair in use */
static HWND g_edits[2], g_maps[2], g_edit, g_map, g_hot, g_drag;
static int g_dragY;
static sptr_t g_dragTop;

static sptr_t Sci(UINT m, uptr_t w, sptr_t l)
{
    return (sptr_t)SendMessageW(g_edit, m, (WPARAM)w, (LPARAM)l);
}

typedef struct
{
    sptr_t lines, screen, top; /* editor */
    sptr_t first;              /* first line shown in the map */
    sptr_t max;                /* largest editor top */
    int height;
} View;

static void GetView(View *v)
{
    RECT r;
    sptr_t fit;
    GetClientRect(g_map, &r);
    v->height = r.bottom;
    v->lines = Sci(SCI_GETLINECOUNT, 0, 0);
    {
        /* the map counts lines of the document; a wrapped line takes several rows */
        sptr_t row = Sci(SCI_GETFIRSTVISIBLELINE, 0, 0), rows = Sci(SCI_LINESONSCREEN, 0, 0);
        sptr_t total = Sci(SCI_VISIBLEFROMDOCLINE, v->lines - 1, 0) + Sci(SCI_WRAPCOUNT, v->lines - 1, 0);
        v->top = Sci(SCI_DOCLINEFROMVISIBLE, row, 0);
        v->screen = Sci(SCI_DOCLINEFROMVISIBLE, row + rows, 0) - v->top;
        v->max = total > rows ? Sci(SCI_DOCLINEFROMVISIBLE, total - rows, 0) : 0;
        if (v->screen < 1)
            v->screen = 1;
    }
    fit = v->height / PITCH;
    /* a long file scrolls the map in step with the editor */
    v->first = v->lines > fit && v->max ? v->top * (v->lines - fit) / v->max : 0;
}

/* 0x00RRGGBB, mixed from the background towards color */
static DWORD Mix(COLORREF color, int percent)
{
    int r = (GetRValue(color) * percent + GetRValue(BACK) * (100 - percent)) / 100;
    int g = (GetGValue(color) * percent + GetGValue(BACK) * (100 - percent)) / 100;
    int b = (GetBValue(color) * percent + GetBValue(BACK) * (100 - percent)) / 100;
    return (DWORD)(r << 16 | g << 8 | b);
}

static void DrawLines(DWORD *px, int width, const View *v)
{
    char cells[LINE_BYTES * 2 + 2];
    DWORD colors[256];
    char known[256] = {0};
    sptr_t last = v->first + v->height / PITCH + 1, line, end;

    if (last > v->lines)
        last = v->lines;
    /* lines below the editor may not be colored yet */
    end = Sci(SCI_GETLINEENDPOSITION, last - 1, 0);
    if (Sci(SCI_GETENDSTYLED, 0, 0) < end)
        Sci(SCI_COLOURISE, Sci(SCI_GETENDSTYLED, 0, 0), end);

    for (line = v->first; line < last; line++)
    {
        struct Sci_TextRangeFull range;
        int y = (int)(line - v->first) * PITCH, x = PAD, col = 0, i, n;

        range.chrg.cpMin = Sci(SCI_POSITIONFROMLINE, line, 0);
        range.chrg.cpMax = Sci(SCI_GETLINEENDPOSITION, line, 0);
        if (range.chrg.cpMax - range.chrg.cpMin > LINE_BYTES)
            range.chrg.cpMax = range.chrg.cpMin + LINE_BYTES;
        n = (int)(range.chrg.cpMax - range.chrg.cpMin);
        if (!n || y + 2 > v->height)
            continue;
        range.lpstrText = cells; /* pairs of character and style */
        Sci(SCI_GETSTYLEDTEXTFULL, 0, (sptr_t)&range);

        for (i = 0; i < n && x < width; i++)
        {
            unsigned char ch = (unsigned char)cells[i * 2], style = (unsigned char)cells[i * 2 + 1];
            int w;
            if ((ch & 0xC0) == 0x80)
                continue; /* rest of a UTF-8 character */
            w = ch == '\t' ? 4 - col % 4 : ch >= 0xE0 ? 2
                                                      : 1;
            col += w;
            if (ch != ' ' && ch != '\t')
            {
                int k;
                if (!known[style])
                {
                    colors[style] = Mix((COLORREF)Sci(SCI_STYLEGETFORE, style, 0), 65);
                    known[style] = 1;
                }
                for (k = 0; k < w && x + k < width; k++)
                    px[y * width + x + k] = px[(y + 1) * width + x + k] = colors[style];
            }
            x += w;
        }
    }
}

/* lighten the part that the editor is showing */
static void DrawSlider(DWORD *px, int width, const View *v)
{
    int add = g_drag == g_map ? 30 : g_hot == g_map ? 24
                                  : 15;
    int y = (int)(v->top - v->first) * PITCH, bottom = y + (int)v->screen * PITCH, x;

    for (y = y < 0 ? 0 : y; y < bottom && y < v->height; y++)
        for (x = 0; x < width; x++)
        {
            DWORD c = px[y * width + x];
            int r = (c >> 16 & 255) + add, g = (c >> 8 & 255) + add, b = (c & 255) + add;
            px[y * width + x] = (DWORD)((r > 255 ? 255 : r) << 16 | (g > 255 ? 255 : g) << 8 | (b > 255 ? 255 : b));
        }
}

static void Paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC screen = BeginPaint(hwnd, &ps), dc;
    BITMAPINFO info = {0};
    HBITMAP bmp;
    HGDIOBJ old;
    DWORD *px = NULL;
    RECT r;
    View v;
    int i;

    GetClientRect(hwnd, &r);
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = r.right;
    info.bmiHeader.biHeight = -r.bottom; /* top down */
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    bmp = r.right > 0 && r.bottom > 0
              ? CreateDIBSection(screen, &info, DIB_RGB_COLORS, (void **)&px, NULL, 0)
              : NULL;
    if (bmp)
    {
        for (i = 0; i < r.right * r.bottom; i++)
            px[i] = Mix(BACK, 100);
        GetView(&v);
        DrawLines(px, r.right, &v);
        DrawSlider(px, r.right, &v);
        dc = CreateCompatibleDC(screen);
        old = SelectObject(dc, bmp);
        BitBlt(screen, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old);
        DeleteDC(dc);
        DeleteObject(bmp);
    }
    EndPaint(hwnd, &ps);
}

static void ScrollTo(const View *v, sptr_t top)
{
    top = top > v->max ? v->max : top;
    Sci(SCI_SETFIRSTVISIBLELINE, Sci(SCI_VISIBLEFROMDOCLINE, top < 0 ? 0 : top, 0), 0);
    InvalidateRect(g_map, NULL, FALSE);
}

static void Press(int y)
{
    View v;
    sptr_t line;
    GetView(&v);
    line = v.first + y / PITCH;
    /* outside the slider: center the clicked line first */
    if (line < v.top || line >= v.top + v.screen)
        ScrollTo(&v, line - v.screen / 2);
    g_drag = g_map;
    g_dragY = y;
    g_dragTop = Sci(SCI_DOCLINEFROMVISIBLE, Sci(SCI_GETFIRSTVISIBLELINE, 0, 0), 0);
    SetCapture(g_map);
    InvalidateRect(g_map, NULL, FALSE);
}

static void Drag(int y)
{
    View v;
    sptr_t fit, travel;
    GetView(&v);
    fit = v.height / PITCH;
    /* how far the slider can move, in pixels */
    travel = v.lines < fit ? v.max * PITCH : (fit - v.screen) * PITCH;
    if (travel > 0)
        ScrollTo(&v, g_dragTop + (y - g_dragY) * v.max / travel);
}

static LRESULT CALLBACK MapProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    int i = hwnd == g_maps[1];
    g_map = hwnd;
    g_edit = g_edits[i];
    switch (msg)
    {
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_LBUTTONDOWN:
        Press(GET_Y_LPARAM(lp));
        return 0;
    case WM_MOUSEMOVE:
    {
        TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&track);
        if (g_drag)
            Drag(GET_Y_LPARAM(lp));
        else if (g_hot != hwnd)
        {
            g_hot = hwnd;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        g_hot = NULL;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_LBUTTONUP:
        if (g_drag)
            ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        g_drag = NULL;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_MOUSEWHEEL:
        return SendMessageW(g_edit, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void Minimap_Create(HWND main, HWND edit, HWND other, HINSTANCE inst)
{
    WNDCLASSW wc = {0};
    int i;
    g_edits[0] = edit;
    g_edits[1] = other;
    wc.lpfnWndProc = MapProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"PromEditorMinimap";
    RegisterClassW(&wc);
    for (i = 0; i < 2; i++)
        g_maps[i] = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD,
                                    0, 0, 0, 0, main, NULL, inst, NULL);
}

void Minimap_Show(int view, int x, int y, int height)
{
    MoveWindow(g_maps[view], x, y, MINIMAP_W, height, TRUE);
    ShowWindow(g_maps[view], SW_SHOW);
    InvalidateRect(g_maps[view], NULL, FALSE);
}

void Minimap_Hide(int view)
{
    ShowWindow(g_maps[view], SW_HIDE);
}

void Minimap_Update(void)
{
    int i;
    for (i = 0; i < 2; i++)
        if (g_maps[i])
            InvalidateRect(g_maps[i], NULL, FALSE);
}
