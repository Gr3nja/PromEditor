/* find / replace bar above the editor */
#include <windows.h>
#include <windowsx.h>
#include <wchar.h>
#include "Scintilla.h"
#include "find.h"
#include "ui.h"
#include "caption.h"
#include "theme.h"

#define ROW 34
#define TEXT_MAX 256

enum
{
    B_CASE,
    B_PREV,
    B_NEXT,
    B_CLOSE,
    B_ONE,
    B_ALL,
    B_COUNT
};

static HWND g_main, g_edit, g_bar, g_what, g_with;
static int g_mode; /* 0 hidden, 1 find, 2 replace */
static int g_case, g_hot = -1;
static wchar_t g_status[64];
static HBRUSH g_boxBrush;
static HWND g_topBar, g_top; /* search box in the title bar */
static int g_syncing;

static sptr_t Sci(UINT m, uptr_t w, sptr_t l)
{
    return (sptr_t)SendMessageW(g_edit, m, (WPARAM)w, (LPARAM)l);
}

static int Utf8(HWND box, char *out, int size)
{
    wchar_t w[TEXT_MAX];
    int n = GetWindowTextW(box, w, TEXT_MAX);
    n = n ? WideCharToMultiByte(CP_UTF8, 0, w, n, out, size - 1, NULL, NULL) : 0;
    out[n] = 0;
    return n;
}

/* search [from, to); from > to searches backwards */
static sptr_t Search(sptr_t from, sptr_t to, const char *text, int len)
{
    Sci(SCI_SETSEARCHFLAGS, g_case ? SCFIND_MATCHCASE : 0, 0);
    Sci(SCI_SETTARGETRANGE, from, to);
    return Sci(SCI_SEARCHINTARGET, len, (sptr_t)text);
}

static void Status(const wchar_t *s)
{
    lstrcpynW(g_status, s, ARRAYSIZE(g_status));
    InvalidateRect(g_bar, NULL, FALSE);
    InvalidateRect(g_topBar, NULL, FALSE);
}

/* "current / total" for the selected match */
static void Count(const char *text, int len)
{
    sptr_t end = Sci(SCI_GETLENGTH, 0, 0), pos = 0, sel = Sci(SCI_GETSELECTIONSTART, 0, 0);
    int total = 0, current = 0;
    wchar_t s[64];
    while (Search(pos, end, text, len) >= 0)
    {
        total++;
        if (Sci(SCI_GETTARGETSTART, 0, 0) == sel)
            current = total;
        pos = Sci(SCI_GETTARGETEND, 0, 0);
    }
    swprintf(s, ARRAYSIZE(s), L"%d / %d", current, total);
    Status(total ? s : L"見つかりません");
}

static void Go(int back, sptr_t from)
{
    char text[TEXT_MAX * 3];
    int len = Utf8(g_what, text, sizeof(text));
    sptr_t end = Sci(SCI_GETLENGTH, 0, 0);
    if (!len)
    {
        Status(L"");
        return;
    }
    /* try from the caret, then wrap around */
    if (Search(from, back ? 0 : end, text, len) >= 0 ||
        Search(back ? end : 0, back ? 0 : end, text, len) >= 0)
    {
        Sci(SCI_SETSEL, Sci(SCI_GETTARGETSTART, 0, 0), Sci(SCI_GETTARGETEND, 0, 0));
        Sci(SCI_SCROLLCARET, 0, 0);
    }
    Count(text, len);
}

void Find_Next(int back)
{
    if (!g_mode && !GetWindowTextLengthW(g_what))
    {
        Find_Show(0);
        return;
    }
    Go(back, Sci(back ? SCI_GETSELECTIONSTART : SCI_GETSELECTIONEND, 0, 0));
}

static void ReplaceOne(void)
{
    char what[TEXT_MAX * 3], with[TEXT_MAX * 3];
    int len = Utf8(g_what, what, sizeof(what));
    int withLen = Utf8(g_with, with, sizeof(with));
    sptr_t a = Sci(SCI_GETSELECTIONSTART, 0, 0), b = Sci(SCI_GETSELECTIONEND, 0, 0);
    if (!len)
        return;
    /* replace only when the selection is a match, otherwise just find it */
    if (a != b && Search(a, b, what, len) == a && Sci(SCI_GETTARGETEND, 0, 0) == b)
    {
        Sci(SCI_REPLACETARGET, withLen, (sptr_t)with);
        Sci(SCI_GOTOPOS, a + withLen, 0);
    }
    Go(0, Sci(SCI_GETSELECTIONEND, 0, 0));
}

static void ReplaceAll(void)
{
    char what[TEXT_MAX * 3], with[TEXT_MAX * 3];
    int len = Utf8(g_what, what, sizeof(what));
    int withLen = Utf8(g_with, with, sizeof(with));
    sptr_t pos = 0;
    int n = 0;
    wchar_t s[64];
    if (!len)
        return;
    Sci(SCI_BEGINUNDOACTION, 0, 0); /* one Ctrl+Z undoes everything */
    while (Search(pos, Sci(SCI_GETLENGTH, 0, 0), what, len) >= 0)
    {
        pos = Sci(SCI_GETTARGETSTART, 0, 0) + withLen;
        Sci(SCI_REPLACETARGET, withLen, (sptr_t)with);
        n++;
    }
    Sci(SCI_ENDUNDOACTION, 0, 0);
    swprintf(s, ARRAYSIZE(s), L"%d 件置換", n);
    Status(s);
}

static int BoxWidth(int width)
{
    int w = width - 270;
    return w > 300 ? 300 : w < 80 ? 80
                                  : w;
}

static RECT ButtonRect(int i)
{
    RECT c, r;
    int x, y = 4, w = 28, box;
    GetClientRect(g_bar, &c);
    box = BoxWidth(c.right) + 16;
    if (i <= B_NEXT)
        x = box + 8 + i * 30;
    else if (i == B_CLOSE)
        x = c.right - 34;
    else
    {
        y = ROW + 2;
        x = box + 8 + (i == B_ALL ? 60 : 0);
        w = i == B_ALL ? 92 : 56;
    }
    SetRect(&r, x, y, x + w, y + 26);
    return r;
}

static int ButtonAt(LPARAM lp)
{
    POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    int i;
    for (i = 0; i < (g_mode == 2 ? B_COUNT : B_ONE); i++)
    {
        RECT r = ButtonRect(i);
        if (PtInRect(&r, pt))
            return i;
    }
    return -1;
}

static void Close(void)
{
    g_mode = 0;
    g_hot = -1;
    ShowWindow(g_bar, SW_HIDE);
    SendMessageW(g_main, WM_APP_FINDBAR, 0, 0);
    SetFocus(g_edit);
}

void Find_Close(void)
{
    if (Find_Height())
        Close();
}

static void Fill(HDC dc, const RECT *r, COLORREF color)
{
    SetDCBrushColor(dc, color);
    FillRect(dc, r, (HBRUSH)GetStockObject(DC_BRUSH));
}

static void Paint(HWND hwnd)
{
    static const wchar_t *names[B_COUNT] = {L"Aa", L"↑", L"↓", L"×", L"置換", L"すべて置換"};
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    HGDIOBJ old = SelectObject(dc, Ui_Font());
    RECT c, r;
    int i, box;

    GetClientRect(hwnd, &c);
    box = BoxWidth(c.right);
    Fill(dc, &c, RGB(35, 38, 46));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(220, 220, 220));
    for (i = 0; i < g_mode; i++)
    {
        SetRect(&r, 8, 4 + i * (ROW - 2), 16 + box, 30 + i * (ROW - 2));
        Fill(dc, &r, RGB(24, 26, 31));
    }
    for (i = 0; i < (g_mode == 2 ? B_COUNT : B_ONE); i++)
    {
        r = ButtonRect(i);
        if (i == B_CASE && g_case)
            Fill(dc, &r, RGB(38, 79, 120));
        else if (i == g_hot)
            Fill(dc, &r, RGB(52, 57, 69));
        DrawTextW(dc, names[i], -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    SetRect(&r, ButtonRect(B_NEXT).right + 10, 4, ButtonRect(B_CLOSE).left - 4, 30);
    if (r.right > r.left)
        DrawTextW(dc, g_status, -1, &r, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(dc, old);
    EndPaint(hwnd, &ps);
}

/* keep the two query boxes showing the same text */
static void Sync(HWND from, HWND to)
{
    wchar_t w[TEXT_MAX];
    if (g_syncing)
        return;
    g_syncing = 1;
    GetWindowTextW(from, w, TEXT_MAX);
    SetWindowTextW(to, w);
    ShowWindow(g_top, GetWindowTextLengthW(g_top) || GetFocus() == g_top ? SW_SHOW : SW_HIDE);
    InvalidateRect(g_topBar, NULL, FALSE);
    g_syncing = 0;
}

static LRESULT CALLBACK TopProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        HGDIOBJ old = SelectObject(dc, Ui_Font());
        RECT r;
        GetClientRect(hwnd, &r);
        Fill(dc, &r, RGB(16, 18, 22));
        {
            /* rounded box with a thin border */
            HGDIOBJ pen = SelectObject(dc, GetStockObject(DC_PEN));
            HGDIOBJ brush = SelectObject(dc, GetStockObject(DC_BRUSH));
            SetDCPenColor(dc, RGB(62, 67, 80));
            SetDCBrushColor(dc, RGB(35, 38, 46));
            RoundRect(dc, r.left, r.top, r.right, r.bottom, 8, 8);
            SelectObject(dc, pen);
            SelectObject(dc, brush);
        }
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(150, 150, 150));
        r.left += 8;
        r.right -= 8;
        if (!IsWindowVisible(g_top))
            DrawTextW(dc, L"検索", -1, &r, DT_VCENTER | DT_SINGLELINE);
        else
            DrawTextW(dc, g_status, -1, &r, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, old);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN:
        ShowWindow(g_top, SW_SHOW);
        SetFocus(g_top);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, RGB(230, 230, 230));
        SetBkColor((HDC)wp, RGB(35, 38, 46));
        SetDCBrushColor((HDC)wp, RGB(35, 38, 46));
        return (LRESULT)GetStockObject(DC_BRUSH);
    case WM_COMMAND:
        if ((HWND)lp != g_top)
            return 0;
        if (HIWORD(wp) == EN_CHANGE && !g_syncing)
        {
            Sync(g_top, g_what);
            if (!g_mode) /* otherwise the bar below has already searched */
                Go(0, Sci(SCI_GETSELECTIONSTART, 0, 0));
        }
        else if (HIWORD(wp) == EN_KILLFOCUS && !GetWindowTextLengthW(g_top))
        {
            ShowWindow(g_top, SW_HIDE);
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK BarProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
    {
        int box = BoxWidth(LOWORD(lp));
        MoveWindow(g_what, 14, 8, box - 4, 19, TRUE);
        MoveWindow(g_with, 14, 8 + ROW - 2, box - 4, 19, TRUE);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, RGB(230, 230, 230));
        SetBkColor((HDC)wp, RGB(24, 26, 31));
        return (LRESULT)g_boxBrush;
    case WM_COMMAND:
        if ((HWND)lp == g_what && HIWORD(wp) == EN_CHANGE)
        {
            Sync(g_what, g_top);
            if (g_mode)
                Go(0, Sci(SCI_GETSELECTIONSTART, 0, 0)); /* search while typing */
        }
        return 0;
    case WM_MOUSEMOVE:
    {
        TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
        int hot = ButtonAt(lp);
        TrackMouseEvent(&track);
        if (hot != g_hot)
        {
            g_hot = hot;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        g_hot = -1;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        switch (ButtonAt(lp))
        {
        case B_CASE:
            g_case = !g_case;
            Go(0, Sci(SCI_GETSELECTIONSTART, 0, 0));
            InvalidateRect(hwnd, NULL, FALSE);
            break;
        case B_PREV:
            Find_Next(1);
            break;
        case B_NEXT:
            Find_Next(0);
            break;
        case B_CLOSE:
            Close();
            break;
        case B_ONE:
            ReplaceOne();
            break;
        case B_ALL:
            ReplaceAll();
            break;
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static HWND Box(HWND parent, HINSTANCE inst)
{
    HWND box = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                               0, 0, 0, 0, parent, NULL, inst, NULL);
    SendMessageW(box, WM_SETFONT, (WPARAM)Ui_Font(), FALSE);
    SendMessageW(box, EM_SETLIMITTEXT, TEXT_MAX - 1, 0);
    return box;
}

void Find_Create(HWND main, HWND edit, HINSTANCE inst)
{
    WNDCLASSW wc = {0};
    g_main = main;
    g_edit = edit;
    g_boxBrush = CreateSolidBrush(RGB(24, 26, 31));
    wc.lpfnWndProc = BarProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"PromEditorFind";
    RegisterClassW(&wc);
    g_bar = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD | WS_CLIPCHILDREN,
                            0, 0, 0, 0, main, NULL, inst, NULL);
    g_what = Box(g_bar, inst);
    g_with = Box(g_bar, inst);
    wc.lpfnWndProc = TopProc;
    wc.hCursor = LoadCursorW(NULL, IDC_IBEAM);
    wc.lpszClassName = L"PromEditorSearchBox";
    RegisterClassW(&wc);
    g_topBar = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD | WS_CLIPCHILDREN,
                               0, 0, 0, 0, main, NULL, inst, NULL);
    g_top = Box(g_topBar, inst);
    ShowWindow(g_top, SW_HIDE);
}

int Find_Height(void)
{
    return g_mode == 2 ? 2 * ROW : g_mode ? ROW
                                          : 0;
}

void Find_Move(int x, int y, int width)
{
    RECT c;
    RECT s;
    int w;
    MoveWindow(g_bar, x, y, width, Find_Height(), TRUE);
    /* title bar box: shrink before it reaches the window buttons */
    GetClientRect(g_main, &c);
    Caption_SearchRect(c.right, &s);
    w = s.right - s.left;
    MoveWindow(g_topBar, s.left, s.top, w, s.bottom - s.top, TRUE);
    MoveWindow(g_top, 8, 2, w >= 160 ? w - 116 : 0, CAPTION - 12, TRUE);
    InvalidateRect(g_topBar, NULL, FALSE);
    ShowWindow(g_topBar, w >= 160 ? SW_SHOW : SW_HIDE);
}

void Find_Show(int replace)
{
    sptr_t a = Sci(SCI_GETSELECTIONSTART, 0, 0), b = Sci(SCI_GETSELECTIONEND, 0, 0);
    g_mode = replace ? 2 : 1;
    g_status[0] = 0;
    ShowWindow(g_with, replace ? SW_SHOW : SW_HIDE);
    ShowWindow(g_bar, SW_SHOW);
    SendMessageW(g_main, WM_APP_FINDBAR, 0, 0);
    /* start with the selected word, if it is on one line */
    if (b > a && b - a < TEXT_MAX &&
        Sci(SCI_LINEFROMPOSITION, a, 0) == Sci(SCI_LINEFROMPOSITION, b, 0))
    {
        char text[TEXT_MAX];
        wchar_t w[TEXT_MAX];
        int n;
        Sci(SCI_GETSELTEXT, 0, (sptr_t)text);
        n = MultiByteToWideChar(CP_UTF8, 0, text, (int)(b - a), w, TEXT_MAX - 1);
        w[n] = 0;
        SetWindowTextW(g_what, w);
    }
    SetFocus(g_what);
    SendMessageW(g_what, EM_SETSEL, 0, -1);
}

int Find_Message(const MSG *msg)
{
    int inBox = msg->hwnd == g_what || msg->hwnd == g_with;
    if (msg->message != WM_KEYDOWN)
        return 0;
    if (msg->hwnd == g_top)
    {
        if (msg->wParam == VK_RETURN)
            Find_Next(GetKeyState(VK_SHIFT) < 0);
        else if (msg->wParam == VK_ESCAPE)
            SetFocus(g_edit);
        else
            return 0;
        return 1;
    }
    if (!g_mode || (!inBox && msg->hwnd != g_edit))
        return 0;
    if (msg->wParam == VK_ESCAPE)
        Close();
    else if (inBox && msg->wParam == VK_RETURN)
    {
        if (msg->hwnd == g_with)
            ReplaceOne();
        else
            Find_Next(GetKeyState(VK_SHIFT) < 0);
    }
    else if (inBox && msg->wParam == VK_TAB && g_mode == 2)
        SetFocus(msg->hwnd == g_what ? g_with : g_what);
    else
        return 0;
    return 1;
}

void Find_Retheme(void)
{
    DeleteObject(g_boxBrush);
    g_boxBrush = CreateSolidBrush(RGB(24, 26, 31));
}
