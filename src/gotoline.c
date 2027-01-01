/* go to line bar above the editor */
#include <windows.h>
#include <imm.h>
#include <wchar.h>
#include "Scintilla.h"
#include "gotoline.h"
#include "find.h" /* WM_APP_FINDBAR: lay out again */
#include "ui.h"
#include "theme.h"

#define BAR_H 34
#define BOX_W 120

static HWND g_main, g_edit, g_bar, g_box;
static int g_open;
static sptr_t g_anchor, g_caret, g_top; /* where to return on Esc */

static sptr_t Sci(UINT m, uptr_t w, sptr_t l)
{
    return (sptr_t)SendMessageW(g_edit, m, (WPARAM)w, (LPARAM)l);
}

static void Restore(void)
{
    Sci(SCI_SETSEL, g_anchor, g_caret);
    Sci(SCI_SETFIRSTVISIBLELINE, g_top, 0);
}

/* follow the number while it is typed */
static void Preview(void)
{
    wchar_t text[16];
    sptr_t line, last = Sci(SCI_GETLINECOUNT, 0, 0), top;
    if (!GetWindowTextW(g_box, text, ARRAYSIZE(text)))
    {
        Restore();
        return;
    }
    line = _wtoi(text);
    line = line < 1 ? 1 : line > last ? last
                                      : line;
    Sci(SCI_GOTOLINE, line - 1, 0);
    top = Sci(SCI_VISIBLEFROMDOCLINE, line - 1, 0) - Sci(SCI_LINESONSCREEN, 0, 0) / 2;
    Sci(SCI_SETFIRSTVISIBLELINE, top < 0 ? 0 : top, 0);
}

void Goto_Close(void)
{
    if (!g_open)
        return;
    g_open = 0; /* first: hiding the box sends EN_KILLFOCUS */
    ShowWindow(g_bar, SW_HIDE);
    SendMessageW(g_main, WM_APP_FINDBAR, 0, 0);
}

void Goto_Show(void)
{
    if (!g_open)
    {
        g_anchor = Sci(SCI_GETANCHOR, 0, 0);
        g_caret = Sci(SCI_GETCURRENTPOS, 0, 0);
        g_top = Sci(SCI_GETFIRSTVISIBLELINE, 0, 0);
        SetWindowTextW(g_box, L"");
        g_open = 1;
        ShowWindow(g_bar, SW_SHOW);
        SendMessageW(g_main, WM_APP_FINDBAR, 0, 0);
    }
    InvalidateRect(g_bar, NULL, FALSE);
    SetFocus(g_box);
    SendMessageW(g_box, EM_SETSEL, 0, -1);
}

int Goto_Height(void)
{
    return g_open ? BAR_H : 0;
}

void Goto_Move(int x, int y, int width)
{
    MoveWindow(g_bar, x, y, width, Goto_Height(), TRUE);
    InvalidateRect(g_bar, NULL, FALSE);
}

int Goto_Message(const MSG *msg)
{
    if (msg->message != WM_KEYDOWN || msg->hwnd != g_box ||
        (msg->wParam != VK_RETURN && msg->wParam != VK_ESCAPE))
        return 0;
    if (msg->wParam == VK_ESCAPE)
        Restore();
    Goto_Close();
    SetFocus(g_edit);
    return 1;
}

static void Paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    HGDIOBJ old = SelectObject(dc, Ui_Font());
    RECT c, r;
    wchar_t text[80];

    GetClientRect(hwnd, &c);
    SetDCBrushColor(dc, RGB(35, 38, 46));
    FillRect(dc, &c, (HBRUSH)GetStockObject(DC_BRUSH));
    SetRect(&r, 8, 4, 16 + BOX_W, 30);
    SetDCBrushColor(dc, RGB(24, 26, 31));
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(170, 175, 186));
    swprintf_s(text, ARRAYSIZE(text), L"行番号 (1～%d)   Enter: 移動   Esc: 戻る",
               (int)Sci(SCI_GETLINECOUNT, 0, 0));
    SetRect(&r, r.right + 12, 4, c.right - 8, 30);
    if (r.right > r.left)
        DrawTextW(dc, text, -1, &r, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(dc, old);
    EndPaint(hwnd, &ps);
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
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, RGB(230, 230, 230));
        SetBkColor((HDC)wp, RGB(24, 26, 31));
        SetDCBrushColor((HDC)wp, RGB(24, 26, 31));
        return (LRESULT)GetStockObject(DC_BRUSH);
    case WM_COMMAND:
        if ((HWND)lp != g_box || !g_open)
            return 0;
        if (HIWORD(wp) == EN_CHANGE)
            Preview();
        else if (HIWORD(wp) == EN_KILLFOCUS)
            Goto_Close();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void Goto_Create(HWND main, HWND edit, HINSTANCE inst)
{
    WNDCLASSW wc = {0};
    g_main = main;
    g_edit = edit;
    wc.lpfnWndProc = BarProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"PromEditorGoto";
    RegisterClassW(&wc);
    g_bar = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD | WS_CLIPCHILDREN,
                            0, 0, 0, 0, main, NULL, inst, NULL);
    g_box = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_NUMBER,
                            14, 8, BOX_W - 4, 19, g_bar, NULL, inst, NULL);
    SendMessageW(g_box, WM_SETFONT, (WPARAM)Ui_Font(), FALSE);
    SendMessageW(g_box, EM_SETLIMITTEXT, 9, 0);
    ImmAssociateContext(g_box, NULL); /* digits only: keep the IME off */
}