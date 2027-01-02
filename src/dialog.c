#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <wchar.h>
#include "dialog.h"
#include "ui.h"
#include "theme.h"

#define PAD 16
#define TEXT_MIN 220
#define TEXT_W 300
#define MARK 16 /* room for the colored dot of a warning or an error */
#define BTN_W 76
#define BTN_H 26
#define GAP 6
#define CHECK_H 28
#define BACK RGB(30, 33, 40)

typedef struct
{
    int id[3];
    const wchar_t *label[3];
    int count, focus, hot, pressed, escape, result, done; /* escape: 0 = cannot be dismissed */
    UINT icon;
    wchar_t head[1024];
    const wchar_t *body; /* after the first empty line, or NULL */
    int headH, bodyH, textX, textW, width, height;
    const wchar_t *check; /* the checkbox's label, or NULL */
    int checked;
} Box;

static HFONT MakeFont(int height, int weight, const wchar_t *face)
{
    return CreateFontW(-height, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET,
                       0, 0, CLEARTYPE_QUALITY, 0, face);
}

static HFONT HeadFont(void)
{
    static HFONT font;
    if (!font)
        font = MakeFont(15, FW_SEMIBOLD, L"Yu Gothic UI");
    return font;
}

#define WRAP (DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX)

static HFONT BodyFont(void)
{
    static HFONT font;
    if (!font)
        font = MakeFont(13, FW_NORMAL, L"Yu Gothic UI");
    return font;
}

/* the size of the text wrapped to the given width */
static SIZE Measure(HDC dc, HFONT font, const wchar_t *text, int width)
{
    RECT r = {0, 0, width, 0};
    SIZE size;
    SelectObject(dc, font);
    DrawTextW(dc, text, -1, &r, WRAP | DT_CALCRECT);
    size.cx = r.right;
    size.cy = r.bottom;
    return size;
}

static RECT ButtonRect(const Box *b, int i)
{
    RECT r;
    r.right = b->width - PAD - (b->count - 1 - i) * (BTN_W + GAP);
    r.left = r.right - BTN_W;
    r.top = b->height - PAD + 4 - BTN_H;
    r.bottom = r.top + BTN_H;
    return r;
}

/* the row between the text and the buttons */
static RECT CheckRect(const Box *b)
{
    RECT r = {PAD, b->height - PAD + 4 - BTN_H - CHECK_H - 6, b->width - PAD, b->height - PAD + 4 - BTN_H - 6};
    return r;
}

static int OnCheck(const Box *b, POINT pt)
{
    RECT r = CheckRect(b);
    return b->check && PtInRect(&r, pt);
}

static int ButtonAt(const Box *b, LPARAM lp)
{
    POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    int i;
    for (i = 0; i < b->count; i++)
    {
        RECT r = ButtonRect(b, i);
        if (PtInRect(&r, pt))
            return i;
    }
    return -1;
}

static void Fill(HDC dc, const RECT *r, COLORREF color)
{
    SetDCBrushColor(dc, color);
    FillRect(dc, r, (HBRUSH)GetStockObject(DC_BRUSH));
}

static void Paint(HWND hwnd, const Box *b)
{
    PAINTSTRUCT ps;
    HDC screen = BeginPaint(hwnd, &ps);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, b->width, b->height);
    HGDIOBJ oldBmp = SelectObject(dc, bmp), oldFont = SelectObject(dc, HeadFont());
    RECT all = {0, 0, b->width, b->height}, r;
    int i, top = PAD;

    Fill(dc, &all, BACK);
    SelectObject(dc, GetStockObject(NULL_PEN));
    SelectObject(dc, GetStockObject(DC_BRUSH));
    if (b->textX > PAD)
    {
        SetDCBrushColor(dc, b->icon == MB_ICONERROR ? RGB(224, 90, 90) : RGB(229, 181, 75));
        Ellipse(dc, PAD, PAD + 6, PAD + 9, PAD + 15);
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(235, 237, 242));
    SetRect(&r, b->textX, top, b->textX + b->textW, top + b->headH);
    DrawTextW(dc, b->head, -1, &r, WRAP);
    if (b->body)
    {
        SelectObject(dc, BodyFont());
        SetTextColor(dc, RGB(160, 166, 180));
        SetRect(&r, b->textX, top + b->headH + 6, b->textX + b->textW, top + b->headH + 6 + b->bodyH);
        DrawTextW(dc, b->body, -1, &r, WRAP);
    }

    SelectObject(dc, BodyFont());
    SelectObject(dc, GetStockObject(NULL_PEN));
    SelectObject(dc, GetStockObject(DC_BRUSH));
    if (b->check)
    {
        RECT row = CheckRect(b), mark;
        int y = (row.top + row.bottom) / 2;
        SetRect(&mark, row.left, y - 7, row.left + 15, y + 8);
        SetDCBrushColor(dc, b->checked ? RGB(3, 102, 214) : RGB(68, 74, 89));
        RoundRect(dc, mark.left, mark.top, mark.right + 1, mark.bottom + 1, 4, 4);
        SetTextColor(dc, RGB(255, 255, 255));
        if (b->checked)
            DrawTextW(dc, L"\u2713", -1, &mark, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SetTextColor(dc, RGB(200, 204, 214));
        row.left = mark.right + 8;
        DrawTextW(dc, b->check, -1, &row, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    for (i = 0; i < b->count; i++)
    {
        /* blue: the button that Enter presses */
        int focus = i == b->focus, hot = i == b->hot;
        r = ButtonRect(b, i);
        SetDCBrushColor(dc, focus ? (hot ? RGB(31, 122, 230) : RGB(3, 102, 214))
                                  : (hot ? RGB(68, 74, 89) : RGB(52, 57, 69)));
        RoundRect(dc, r.left, r.top, r.right + 1, r.bottom + 1, 8, 8);
        SetTextColor(dc, focus ? RGB(255, 255, 255) : RGB(225, 227, 232));
        DrawTextW(dc, b->label[i], -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    BitBlt(screen, 0, 0, b->width, b->height, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
    EndPaint(hwnd, &ps);
}

static void Finish(HWND hwnd, Box *b, int result)
{
    b->result = result;
    b->done = 1;
    PostMessageW(hwnd, WM_NULL, 0, 0); /* wake the loop */
}

static void Key(HWND hwnd, Box *b, WPARAM key, int repeated)
{
    int i, back = GetKeyState(VK_SHIFT) < 0;

    if (key == VK_TAB || key == VK_LEFT || key == VK_RIGHT)
    {
        int step = key == VK_LEFT || (key == VK_TAB && back) ? b->count - 1 : 1;
        b->focus = (b->focus + step) % b->count;
        InvalidateRect(hwnd, NULL, FALSE);
        return;
    }
    if (repeated) /* a key held down since before the box opened must not answer it */
        return;
    if (key == VK_RETURN || key == VK_SPACE)
        Finish(hwnd, b, b->id[b->focus]);
    else if (key == VK_ESCAPE && b->escape)
        Finish(hwnd, b, b->escape);
    else if (key == 'Y' || key == 'N')
        for (i = 0; i < b->count; i++)
            if (b->id[i] == (key == 'Y' ? IDYES : IDNO))
                Finish(hwnd, b, b->id[i]);
}

static LRESULT CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    Box *b = (Box *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    int i;

    if (msg == WM_NCCREATE)
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW *)lp)->lpCreateParams);
    if (!b)
        return DefWindowProcW(hwnd, msg, wp, lp);
    switch (msg)
    {
    case WM_PAINT:
        Paint(hwnd, b);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_NCHITTEST:
    {
        /* no title bar: drag the box by anything but its buttons */
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd, &pt);
        return ButtonAt(b, MAKELPARAM(pt.x, pt.y)) < 0 && !OnCheck(b, pt) ? HTCAPTION : HTCLIENT;
    }
    case WM_MOUSEMOVE:
    {
        TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&track);
        i = ButtonAt(b, lp);
        if (i != b->hot)
        {
            b->hot = i;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
    case WM_NCMOUSEMOVE:
        if (b->hot >= 0)
        {
            b->hot = -1;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        break;
    case WM_LBUTTONDOWN:
    {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (OnCheck(b, pt))
        {
            b->checked = !b->checked;
            InvalidateRect(hwnd, NULL, FALSE);
        }
    }
        b->pressed = ButtonAt(b, lp);
        if (b->pressed >= 0)
            SetCapture(hwnd);
        return 0;
    case WM_LBUTTONUP:
        i = ButtonAt(b, lp);
        if (GetCapture() == hwnd)
            ReleaseCapture();
        if (i >= 0 && i == b->pressed)
            Finish(hwnd, b, b->id[i]);
        b->pressed = -1;
        return 0;
    case WM_KEYDOWN:
        Key(hwnd, b, wp, (lp >> 30) & 1);
        return 0;
    case WM_CLOSE: /* Alt+F4 */
        if (b->escape)
            Finish(hwnd, b, b->escape);
        return 0;
    case WM_DESTROY: /* the owner was destroyed */
        b->done = 1;
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void AddButton(Box *b, int id, const wchar_t *label)
{
    b->id[b->count] = id;
    b->label[b->count++] = label;
}

static void Setup(Box *b, const wchar_t *text, UINT flags)
{
    wchar_t *split;
    HDC dc = GetDC(NULL);
    HGDIOBJ old = SelectObject(dc, HeadFont());
    int h, buttons;

    switch (flags & MB_TYPEMASK)
    {
    case MB_YESNO:
    case MB_YESNOCANCEL:
        AddButton(b, IDYES, L"はい");
        AddButton(b, IDNO, L"いいえ");
        if ((flags & MB_TYPEMASK) == MB_YESNOCANCEL)
        {
            AddButton(b, IDCANCEL, L"キャンセル");
            b->escape = IDCANCEL;
        }
        break;
    case MB_OKCANCEL:
        AddButton(b, IDOK, L"OK");
        AddButton(b, IDCANCEL, L"キャンセル");
        b->escape = IDCANCEL;
        break;
    default:
        AddButton(b, IDOK, L"OK");
        b->escape = IDOK;
    }
    b->focus = (int)((flags & MB_DEFMASK) >> 8);
    if (b->focus >= b->count)
        b->focus = 0;
    b->hot = b->pressed = -1;
    b->icon = flags & MB_ICONMASK;
    b->result = b->escape ? b->escape : IDNO;

    /* the first paragraph is the headline, the rest is smaller */
    wcsncpy_s(b->head, ARRAYSIZE(b->head), text, _TRUNCATE);
    split = wcsstr(b->head, L"\n\n");
    if (split)
    {
        *split = L'\0';
        b->body = split + 2;
    }
    b->textX = PAD + (b->icon == MB_ICONERROR || b->icon == MB_ICONWARNING ? MARK : 0);
    {
        /* only as wide as the text needs */
        SIZE head = Measure(dc, HeadFont(), b->head, TEXT_W), body = {0, 0};
        if (b->body)
            body = Measure(dc, BodyFont(), b->body, TEXT_W);
        b->textW = head.cx > body.cx ? head.cx : body.cx;
        b->textW = b->textW < TEXT_MIN ? TEXT_MIN : b->textW > TEXT_W ? TEXT_W : b->textW;
        b->headH = Measure(dc, HeadFont(), b->head, b->textW).cy;
        b->bodyH = b->body ? Measure(dc, BodyFont(), b->body, b->textW).cy : 0;
    }
    SelectObject(dc, old);
    ReleaseDC(NULL, dc);

    h = b->headH + (b->body ? 6 + b->bodyH : 0);
    b->width = b->textX + b->textW + PAD;
    buttons = 2 * PAD + b->count * (BTN_W + GAP);
    if (b->width < buttons)
        b->width = buttons;
    b->height = PAD + h + 14 + BTN_H + PAD - 4;
}

static int Show(HWND owner, const wchar_t *text, const wchar_t *title, UINT flags,
                const wchar_t *ok, const wchar_t *check, int *checked)
{
    static int registered;
    Box b = {0};
    HWND hwnd, focus = GetFocus();
    HINSTANCE inst = GetModuleHandleW(NULL);
    MONITORINFO mi = {sizeof(mi)};
    RECT area;
    MSG msg;
    int x, y, enabled = owner && IsWindowEnabled(owner);
    DWORD corner = 2;                     /* rounded (Windows 11) */
    COLORREF border = RGB(58, 63, 75);    /* likewise */

    if (!registered)
    {
        WNDCLASSW wc = {0};
        wc.style = CS_DROPSHADOW;
        wc.lpfnWndProc = DialogProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.lpszClassName = L"PromEditorDialog";
        registered = RegisterClassW(&wc) != 0;
    }
    Setup(&b, text, flags);
    if (ok)
        b.label[0] = ok;
    if (check)
    {
        b.check = check;
        b.height += CHECK_H;
    }

    GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTOPRIMARY), &mi);
    if (!owner || IsIconic(owner) || !GetWindowRect(owner, &area))
        area = mi.rcWork;
    x = (area.left + area.right - b.width) / 2;
    y = (area.top + area.bottom - b.height) / 2;
    if (x > mi.rcWork.right - b.width)
        x = mi.rcWork.right - b.width;
    if (y > mi.rcWork.bottom - b.height)
        y = mi.rcWork.bottom - b.height;
    if (x < mi.rcWork.left)
        x = mi.rcWork.left;
    if (y < mi.rcWork.top)
        y = mi.rcWork.top;

    if (GetCapture())
        ReleaseCapture();
    hwnd = CreateWindowExW(0, L"PromEditorDialog", title, WS_POPUP,
                           x, y, b.width, b.height, owner, NULL, inst, &b);
    if (!hwnd) /* never lose a question */
        return MessageBoxW(owner, text, title, flags);
    DwmSetWindowAttribute(hwnd, 33, &corner, sizeof(corner));
    DwmSetWindowAttribute(hwnd, 34, &border, sizeof(border));
    if (enabled)
        EnableWindow(owner, FALSE);
    if (b.icon == MB_ICONERROR || b.icon == MB_ICONWARNING)
        MessageBeep(b.icon);
    ShowWindow(hwnd, SW_SHOW);
    SetFocus(hwnd);

    while (!b.done)
    {
        BOOL got = GetMessageW(&msg, NULL, 0, 0);
        if (got <= 0)
        {
            if (!got)
                PostQuitMessage((int)msg.wParam); /* for the main loop */
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (enabled)
        EnableWindow(owner, TRUE); /* before closing, so that the owner gets activated */
    if (IsWindow(hwnd))
        DestroyWindow(hwnd);
    if (focus && IsWindow(focus))
        SetFocus(focus);
    if (checked)
        *checked = b.checked;
    return b.result;
}

int Dialog_Box(HWND owner, const wchar_t *text, const wchar_t *title, UINT flags)
{
    return Show(owner, text, title, flags, NULL, NULL, NULL);
}

int Dialog_Check(HWND owner, const wchar_t *text, const wchar_t *title, UINT flags,
                 const wchar_t *ok, const wchar_t *check, int *checked)
{
    *checked = 0;
    return Show(owner, text, title, flags, ok, check, checked);
}
