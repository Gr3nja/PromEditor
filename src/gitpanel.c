/* the Git panel: the branch, the changed files and the commit boxes;
   a click on a file shows the diff, one on its box includes it or not */
#include <windows.h>
#include <windowsx.h>
#include <stdlib.h>
#include <wchar.h>
#include <commctrl.h>
#include "dialog.h"
#include "gitsync.h"
#include "github.h"
#include "account.h"
#include "repos.h"
#include "gitview.h"
#include "publish.h"
#include "tree.h"
#include "gitpanel.h"
#include "git.h"
#include "ui.h"
#include "diffview.h"
#include "theme.h"

#define HEAD_H 30   /* the title, as high as the tabs */
#define BRANCH_H 30
#define REPO_H 30
#define BRANCH_Y (HEAD_H + REPO_H) /* below the repository row */
#define COUNT_H 26
#define ROW_H 26
#define LIST_Y (BRANCH_Y + BRANCH_H + COUNT_H)
#define BACK RGB(24, 26, 31)
#define FIELD RGB(35, 38, 46)
#define COMMIT_H 166 /* the boxes and the button, at the bottom */
#define BOX_W 30     /* clicks left of this hit the check box */
#define ID_SUMMARY 1
#define ID_BODY 2
#define ID_COMMIT 3
#define ID_PULL 4
#define ID_PUSH 5
#define SYNC_W 58 /* the two buttons beside the title */

static HWND g_panel;
static int g_scroll, g_hot = -1; /* g_scroll: the first row shown */
static HWND g_summary, g_body, g_button, g_pull, g_push;
static int g_busy; /* 0, or ID_PULL or ID_PUSH while it runs */
static int g_login, g_cancelled; /* waiting for the login; the user gave it up */
static int g_bar, g_percent, g_phase; /* the progress bar beside the title */
#define TIMER_BAR 1
#define TIMER_BARDONE 2
static wchar_t **g_off; /* the files left out; all others are committed */
static int g_offCount;
static wchar_t g_root[MAX_PATH]; /* the repository the above belongs to */

static int Off(const wchar_t *path)
{
    int i;
    for (i = 0; i < g_offCount; i++)
        if (!wcscmp(g_off[i], path))
            return i;
    return -1;
}

static void Check(const wchar_t *path, int on)
{
    int i = Off(path);
    if (on && i >= 0)
    {
        free(g_off[i]);
        g_off[i] = g_off[--g_offCount];
    }
    else if (!on && i < 0)
    {
        wchar_t **more = (wchar_t **)realloc(g_off, (g_offCount + 1) * sizeof(*more));
        if (!more)
            return;
        g_off = more;
        if ((g_off[g_offCount] = _wcsdup(path)) != NULL)
            g_offCount++;
    }
}

static int Checked(void)
{
    return Git_Count() - g_offCount;
}

static int Blank(const wchar_t *s)
{
    while (*s && iswspace(*s))
        s++;
    return !*s;
}

/* where the commit area begins */
static int CommitY(void)
{
    RECT r;
    GetClientRect(g_panel, &r);
    return r.bottom - COMMIT_H > LIST_Y + ROW_H ? r.bottom - COMMIT_H : LIST_Y + ROW_H;
}

static void UpdateButton(void)
{
    wchar_t summary[256], text[192];
    GetWindowTextW(g_summary, summary, ARRAYSIZE(summary));
    _snwprintf_s(text, ARRAYSIZE(text), _TRUNCATE, L"%d件を %s にコミット", Checked(), Git_Branch());
    SetWindowTextW(g_button, text);
    EnableWindow(g_button, !g_busy && Checked() > 0 && !Blank(summary));
    InvalidateRect(g_button, NULL, FALSE);
}

static void Commit(void)
{
    wchar_t summary[256], body[4096], message[4400], error[512];
    wchar_t *p, *q;
    const wchar_t **paths;
    int i, n = 0, state, done;

    GetWindowTextW(g_summary, summary, ARRAYSIZE(summary));
    GetWindowTextW(g_body, body, ARRAYSIZE(body));
    if (g_busy || Blank(summary) || Checked() <= 0)
        return;
    for (p = q = body; *p; p++) /* git wants bare line feeds */
        if (*p != L'\r')
            *q++ = *p;
    while (q > body && iswspace(q[-1]))
        q--;
    *q = 0;
    _snwprintf_s(message, ARRAYSIZE(message), _TRUNCATE, body[0] ? L"%s\n\n%s\n" : L"%s\n", summary, body);
    paths = (const wchar_t **)malloc(Git_Count() * sizeof(*paths));
    if (!paths)
        return;
    for (i = 0; i < Git_Count(); i++)
    {
        const wchar_t *path = Git_Change(i, &state);
        if (Off(path) < 0)
            paths[n++] = path;
    }
    done = Git_Commit(paths, n, message, error, ARRAYSIZE(error));
    free((void *)paths);
    if (done)
    {
        SetWindowTextW(g_summary, L"");
        SetWindowTextW(g_body, L"");
    }
    Git_Refresh(g_root);
    if (error[0])
        Dialog_Box(GetAncestor(g_panel, GA_ROOT), error, L"コミット", MB_OK | MB_ICONERROR);
}

/* the boxes, moved to the bottom; hidden outside a repository */
static void Arrange(void)
{
    RECT r;
    int y = CommitY(), w, show = Git_Root()[0] && !Repos_CloneShown() && !Publish_Shown() ? SW_SHOWNA : SW_HIDE;
    GetClientRect(g_panel, &r);
    w = r.right > 32 ? r.right - 32 : 0;
    MoveWindow(g_summary, 16, y + 13, w, 18, TRUE);
    MoveWindow(g_body, 16, y + 48, w, 68, TRUE);
    MoveWindow(g_button, 8, y + 128, w + 16, 30, TRUE);
    ShowWindow(g_summary, show);
    ShowWindow(g_body, show);
    ShowWindow(g_button, show);
    MoveWindow(g_pull, r.right - 2 * SYNC_W - 12, 4, SYNC_W, HEAD_H - 7, TRUE);
    MoveWindow(g_push, r.right - SYNC_W - 8, 4, SYNC_W, HEAD_H - 7, TRUE);
    ShowWindow(g_pull, show);
    ShowWindow(g_push, show);
}

/* state: 0 empty, 1 checked, 2 some of them */
static void DrawCheck(HDC dc, int y, int state)
{
    RECT r = {12, y, 26, y + 14};
    HPEN pen = CreatePen(PS_SOLID, 2, RAW_RGB(255, 255, 255));
    HGDIOBJ old;
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, state ? RGB(56, 112, 210) : FIELD);
    SetDCPenColor(dc, state ? RGB(56, 112, 210) : RGB(100, 106, 122));
    RoundRect(dc, r.left, r.top, r.right, r.bottom, 4, 4);
    old = SelectObject(dc, pen);
    if (state == 1)
    {
        MoveToEx(dc, 15, y + 7, NULL);
        LineTo(dc, 18, y + 10);
        LineTo(dc, 23, y + 4);
    }
    else if (state == 2)
    {
        MoveToEx(dc, 16, y + 7, NULL);
        LineTo(dc, 22, y + 7);
    }
    SelectObject(dc, old);
    DeleteObject(pen);
}

static int Rows(void)
{
    RECT r;
    int rows;
    GetClientRect(g_panel, &r);
    rows = (CommitY() - LIST_Y) / ROW_H;
    return rows < 1 ? 1 : rows;
}

static void Clamp(void)
{
    int max = Git_Count() - Rows();
    if (g_scroll > max)
        g_scroll = max;
    if (g_scroll < 0)
        g_scroll = 0;
}

void GitPanel_Refresh(void)
{
    int i;
    g_hot = -1;
    if (wcscmp(g_root, Git_Root())) /* another repository: start over */
    {
        wcsncpy_s(g_root, MAX_PATH, Git_Root(), _TRUNCATE);
        while (g_offCount)
            free(g_off[--g_offCount]);
        SetWindowTextW(g_summary, L"");
        SetWindowTextW(g_body, L"");
        Repos_Remember(g_root);
        GitView_Close();
    }
    for (i = g_offCount - 1; i >= 0; i--) /* forget what is no longer changed */
        if (Git_State(g_off[i]) == GIT_CLEAN)
            Check(g_off[i], 1);
    Clamp();
    Arrange();
    UpdateButton();
    InvalidateRect(g_panel, NULL, FALSE);
}

static void Text(HDC dc, const wchar_t *s, int left, int top, int right, int height, COLORREF color, UINT flags)
{
    RECT r = {left, top, right, top + height};
    if (right <= left)
        return;
    SetTextColor(dc, color);
    DrawTextW(dc, s, -1, &r, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | flags);
}

static int Width(HDC dc, const wchar_t *s, int length)
{
    SIZE size = {0};
    GetTextExtentPoint32W(dc, s, length, &size);
    return size.cx;
}

/* the name, then the folder it is in, and M, U or D at the right */
static void DrawRow(HDC dc, int i, int y, int width)
{
    int state, x = 32, right = width - 28, end;
    const wchar_t *path = Git_Change(i, &state), *relative = path, *name, *root = Git_Root();
    size_t length = wcslen(root);
    wchar_t folder[MAX_PATH] = L"", letter[2] = {0};

    if (!_wcsnicmp(path, root, length))
        relative = path + length;
    name = wcsrchr(relative, L'\\');
    if (name)
    {
        wcsncpy_s(folder, MAX_PATH, relative, name - relative);
        name++;
    }
    else
        name = relative;
    if (i == g_hot || !_wcsicmp(path, DiffView_Path())) /* or its diff is shown */
    {
        RECT r = {4, y, width - 4, y + ROW_H};
        SetDCBrushColor(dc, RGB(42, 46, 55));
        FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    }
    DrawCheck(dc, y + 6, Off(path) < 0);
    end = x + Width(dc, name, (int)wcslen(name));
    Text(dc, name, x, y, right, ROW_H, state == GIT_DELETED ? RGB(145, 149, 160) : RGB(214, 217, 224),
         DT_END_ELLIPSIS);
    if (i == g_hot)
        Text(dc, L"↶", width - 50, y, width - 30, ROW_H, RGB(214, 217, 224), DT_CENTER);
    right -= 22;
    Text(dc, folder, end + 8, y, right, ROW_H, RGB(115, 120, 134), DT_PATH_ELLIPSIS);
    letter[0] = Git_Letter(state)[0];
    Text(dc, letter, width - 26, y, width - 10, ROW_H, Git_Color(state), DT_CENTER);
}

static void DrawCommitArea(HDC dc, int y, int width, int bottom);

/* the part done, or a piece that runs along while that is not known */
static void DrawBar(HDC dc, int left, int right)
{
    RECT track = {left, HEAD_H / 2 - 1, right, HEAD_H / 2 + 3}, fill = track;
    int w = right - left;
    if (w < 16)
        return;
    SetDCBrushColor(dc, RGB(46, 50, 62));
    FillRect(dc, &track, (HBRUSH)GetStockObject(DC_BRUSH));
    if (g_percent > 0)
        fill.right = left + w * g_percent / 100;
    else
    {
        int piece = w / 3, x = left - piece + g_phase % (w + piece);
        fill.left = x > left ? x : left;
        fill.right = x + piece < right ? x + piece : right;
    }
    SetDCBrushColor(dc, RGB(56, 139, 253));
    FillRect(dc, &fill, (HBRUSH)GetStockObject(DC_BRUSH));
}

static void Paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC screen = BeginPaint(hwnd, &ps), dc = CreateCompatibleDC(screen);
    RECT all;
    HBITMAP bmp;
    HGDIOBJ oldBmp, oldFont;
    wchar_t text[64];
    int i, width;

    GetClientRect(hwnd, &all);
    width = all.right;
    bmp = CreateCompatibleBitmap(screen, all.right, all.bottom);
    oldBmp = SelectObject(dc, bmp);
    oldFont = SelectObject(dc, Ui_Font());
    SetDCBrushColor(dc, BACK);
    FillRect(dc, &all, (HBRUSH)GetStockObject(DC_BRUSH));
    SetBkMode(dc, TRANSPARENT);

    Text(dc, L"Git", 14, 0, width, HEAD_H, RGB(204, 204, 204), 0);
    if (g_bar && !g_login)
        DrawBar(dc, 46, width - 2 * SYNC_W - 24);
    {
        /* the repository: its folder's name; a click lists the others */
        wchar_t name[MAX_PATH], *slash;
        size_t n;
        wcscpy_s(name, MAX_PATH, Git_Root());
        n = wcslen(name);
        if (n && name[n - 1] == L'\\')
            name[n - 1] = 0;
        slash = wcsrchr(name, L'\\');
        SetDCBrushColor(dc, FIELD);
        SetDCPenColor(dc, RGB(82, 90, 106));
        SelectObject(dc, GetStockObject(DC_BRUSH));
        SelectObject(dc, GetStockObject(DC_PEN));
        RoundRect(dc, 8, HEAD_H + 1, width - 8, HEAD_H + REPO_H - 3, 8, 8);
        Text(dc, !name[0] ? L"リポジトリを選択" : slash ? slash + 1 : name, 18, HEAD_H - 1, width - 34, REPO_H,
             RGB(230, 230, 230), DT_END_ELLIPSIS);
        Text(dc, L"▾", width - 30, HEAD_H - 1, width - 14, REPO_H, RGB(170, 175, 186), DT_CENTER);
    }
    if (!Git_Root()[0])
    {
        Text(dc, L"Git管理のフォルダーではありません", 14, BRANCH_Y, width - 8, BRANCH_H,
             RGB(145, 149, 160), DT_END_ELLIPSIS);
        SetDCBrushColor(dc, RGB(3, 102, 214));
        SetDCPenColor(dc, RGB(3, 102, 214));
        SelectObject(dc, GetStockObject(DC_BRUSH));
        SelectObject(dc, GetStockObject(DC_PEN));
        RoundRect(dc, 8, BRANCH_Y + BRANCH_H + 4, width - 8, BRANCH_Y + BRANCH_H + 34, 8, 8);
        Text(dc, L"リポジトリを作成して公開", 8, BRANCH_Y + BRANCH_H + 4, width - 8, 30, RAW_RGB(255, 255, 255), DT_CENTER);
    }
    else
    {
        RECT box = {8, BRANCH_Y + 2, width - 8, BRANCH_Y + BRANCH_H - 2};
        SetDCBrushColor(dc, RGB(35, 38, 46));
        SetDCPenColor(dc, RGB(46, 50, 62));
        SelectObject(dc, GetStockObject(DC_BRUSH));
        SelectObject(dc, GetStockObject(DC_PEN));
        RoundRect(dc, box.left, box.top, box.right, box.bottom, 8, 8);
        Text(dc, L"▾", width - 30, BRANCH_Y, width - 14, BRANCH_H, RGB(170, 175, 186), DT_CENTER);
        Text(dc, Git_Branch(), 18, BRANCH_Y, width - 34, BRANCH_H, RGB(230, 230, 230), DT_END_ELLIPSIS);
        if (Git_Count())
            swprintf_s(text, ARRAYSIZE(text), L"変更 %d件", Git_Count());
        else
            wcscpy_s(text, ARRAYSIZE(text), L"変更はありません");
        if (Git_Count())
            DrawCheck(dc, BRANCH_Y + BRANCH_H + 6, !g_offCount ? 1 : Checked() > 0 ? 2 : 0);
        Text(dc, text, Git_Count() ? 32 : 14, BRANCH_Y + BRANCH_H, width, COUNT_H, RGB(145, 149, 160), 0);
        Text(dc, L"履歴", width - 56, BRANCH_Y + BRANCH_H, width - 14, COUNT_H, RGB(120, 170, 255), DT_RIGHT);
        for (i = g_scroll; i < Git_Count() && LIST_Y + (i - g_scroll) * ROW_H < CommitY(); i++)
            DrawRow(dc, i, LIST_Y + (i - g_scroll) * ROW_H, width);
        DrawCommitArea(dc, CommitY(), width, all.bottom);
    }
    BitBlt(screen, 0, 0, all.right, all.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
    EndPaint(hwnd, &ps);
}

static int RowAt(LPARAM lp)
{
    int y = GET_Y_LPARAM(lp), i;
    if (y < LIST_Y || y >= CommitY())
        return -1;
    i = g_scroll + (y - LIST_Y) / ROW_H;
    return i < Git_Count() ? i : -1;
}

/* the commit area is a size down from the rest */
static HFONT Small(void)
{
    static HFONT font;
    if (!font)
    {
        LOGFONTW lf;
        GetObjectW(Ui_Font(), sizeof(lf), &lf);
        lf.lfHeight = -13;
        font = CreateFontIndirectW(&lf);
    }
    return font;
}

/* draws the hint while a box is empty (a multiline box has no cue banner) */
static LRESULT CALLBACK BoxProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR hint)
{
    LRESULT result = DefSubclassProc(hwnd, msg, wp, lp);
    if (msg == WM_PAINT && !GetWindowTextLengthW(hwnd))
    {
        HDC dc = GetDC(hwnd);
        HGDIOBJ old = SelectObject(dc, Small());
        RECT r;
        SendMessageW(hwnd, EM_GETRECT, 0, (LPARAM)&r);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(115, 120, 134));
        DrawTextW(dc, (const wchar_t *)hint, -1, &r, DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old);
        ReleaseDC(hwnd, dc);
    }
    (void)id;
    return result;
}

/* never erased: the class would fill it with a light color before it is drawn */
static LRESULT CALLBACK ButtonProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR unused)
{
    (void)id;
    (void)unused;
    if (msg == WM_ERASEBKGND)
        return 1;
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static HFONT Bold(void)
{
    static HFONT font;
    if (!font)
    {
        LOGFONTW lf;
        GetObjectW(Small(), sizeof(lf), &lf);
        lf.lfWeight = FW_BOLD;
        font = CreateFontIndirectW(&lf);
    }
    return font;
}

/* "N件を branch にコミット", the branch in bold */
static void DrawButton(const DRAWITEMSTRUCT *d)
{
    wchar_t count[32];
    const wchar_t *part[3];
    int off = d->itemState & ODS_DISABLED, i, w[3], x, room;
    RECT r = d->rcItem;
    COLORREF fill = off ? RGB(30, 66, 112) : d->itemState & ODS_SELECTED ? RGB(2, 82, 172) : RGB(3, 102, 214);
    COLORREF color = off ? RGB(148, 166, 190) : RAW_RGB(255, 255, 255);

    SetDCBrushColor(d->hDC, BACK);
    FillRect(d->hDC, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    SelectObject(d->hDC, GetStockObject(DC_BRUSH));
    SelectObject(d->hDC, GetStockObject(DC_PEN));
    SetDCBrushColor(d->hDC, fill);
    SetDCPenColor(d->hDC, d->itemState & ODS_FOCUS ? RGB(190, 214, 255) : fill);
    RoundRect(d->hDC, r.left, r.top, r.right, r.bottom, 10, 10);
    SetBkMode(d->hDC, TRANSPARENT);

    _snwprintf_s(count, ARRAYSIZE(count), _TRUNCATE, L"%d件を ", Checked());
    part[0] = count;
    part[1] = Git_Branch();
    part[2] = L" にコミット";
    for (i = 0; i < 3; i++)
    {
        SelectObject(d->hDC, i == 1 ? Bold() : Small());
        w[i] = Width(d->hDC, part[i], (int)wcslen(part[i]));
    }
    room = r.right - r.left - 16 - w[0] - w[2]; /* a long branch name is cut */
    if (w[1] > room)
        w[1] = room > 0 ? room : 0;
    x = (r.left + r.right - w[0] - w[1] - w[2]) / 2;
    for (i = 0; i < 3; x += w[i++])
    {
        SelectObject(d->hDC, i == 1 ? Bold() : Small());
        Text(d->hDC, part[i], x, r.top, x + w[i], r.bottom - r.top, color, i == 1 ? DT_END_ELLIPSIS : 0);
    }
    SelectObject(d->hDC, Small());
}

/* a box with a thin border, blue while it has the keyboard */
static void Field(HDC dc, int left, int top, int right, int bottom, HWND box)
{
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, FIELD);
    SetDCPenColor(dc, GetFocus() == box ? RGB(56, 139, 253) : RGB(82, 90, 106));
    RoundRect(dc, left, top, right, bottom, 10, 10);
}

/* the line above and the two boxes */
static void DrawCommitArea(HDC dc, int y, int width, int bottom)
{
    RECT area = {0, y, width, bottom}, line = {0, y, width, y + 1};
    SetDCBrushColor(dc, BACK);
    FillRect(dc, &area, (HBRUSH)GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, RGB(46, 50, 62));
    FillRect(dc, &line, (HBRUSH)GetStockObject(DC_BRUSH));
    Field(dc, 8, y + 8, width - 8, y + 36, g_summary);
    Field(dc, 8, y + 42, width - 8, y + 122, g_body);
}

/* the small buttons; during a login either one gives it up */
static void DrawSync(const DRAWITEMSTRUCT *d)
{
    RECT r = d->rcItem;
    int off = d->itemState & ODS_DISABLED;
    const wchar_t *label = d->CtlID == ID_PULL ? L"プル" : L"プッシュ";
    SetDCBrushColor(d->hDC, BACK);
    FillRect(d->hDC, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    SelectObject(d->hDC, GetStockObject(DC_BRUSH));
    SelectObject(d->hDC, GetStockObject(DC_PEN));
    SetDCBrushColor(d->hDC, d->itemState & ODS_SELECTED ? RGB(56, 62, 76) : FIELD);
    SetDCPenColor(d->hDC, RGB(82, 90, 106));
    RoundRect(d->hDC, r.left, r.top, r.right, r.bottom, 8, 8);
    SetBkMode(d->hDC, TRANSPARENT);
    SelectObject(d->hDC, Small());
    Text(d->hDC, label, r.left, r.top, r.right, r.bottom - r.top,
         off ? RGB(115, 120, 134) : RGB(214, 217, 224), DT_CENTER);
}

static void SyncState(int busy)
{
    g_busy = busy;
    EnableWindow(g_pull, !busy || g_login);
    EnableWindow(g_push, !busy || g_login);
    Arrange();
    UpdateButton();
    InvalidateRect(g_pull, NULL, FALSE);
    InvalidateRect(g_push, NULL, FALSE);
    InvalidateRect(g_panel, NULL, FALSE);
}

int GitPanel_Message(const MSG *msg)
{
    HWND box[3], next;
    int i, step, ctrl = GetKeyState(VK_CONTROL) < 0;
    box[0] = g_summary;
    box[1] = g_body;
    box[2] = g_button;
    for (i = 0; i < 3 && msg->hwnd != box[i]; i++)
        ;
    if (i == 3 || msg->message != WM_KEYDOWN)
        return 0;
    if (msg->wParam == VK_RETURN && (ctrl || i == 2))
        Commit();
    else if (msg->wParam == VK_TAB && !ctrl)
    {
        step = GetKeyState(VK_SHIFT) < 0 ? 2 : 1;
        next = box[(i + step) % 3];
        SetFocus(IsWindowEnabled(next) ? next : box[(i + step * 2) % 3]);
    }
    else if (msg->wParam == VK_ESCAPE)
        SetFocus(GetParent(g_panel)); /* the main window passes it on to the editor */
    else if (msg->wParam == 'A' && ctrl && i < 2)
        SendMessageW(msg->hwnd, EM_SETSEL, 0, -1);
    else
        return 0;
    return 1;
}

static LRESULT CALLBACK PanelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_SIZE:
        Clamp();
        Arrange();
        Repos_Layout();
        GitView_Layout();
        Publish_Layout();
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_MOUSEMOVE:
    {
        TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
        int hot = RowAt(lp);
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
    case WM_MOUSEWHEEL:
        g_scroll -= GET_WHEEL_DELTA_WPARAM(wp) * 3 / WHEEL_DELTA;
        g_hot = -1;
        Clamp();
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, RGB(230, 230, 230));
        SetBkColor((HDC)wp, FIELD);
        SetDCBrushColor((HDC)wp, FIELD);
        return (LRESULT)GetStockObject(DC_BRUSH);
    case WM_CTLCOLORBTN:
        SetDCBrushColor((HDC)wp, BACK);
        return (LRESULT)GetStockObject(DC_BRUSH);
    case WM_APP_SYNCCODE:
        if (!GitHub_ShowCode(GetAncestor(hwnd, GA_ROOT), (const wchar_t *)lp))
        {
            g_cancelled = 1;
            return 0;
        }
        g_login = 1;
        SyncState(g_busy);
        return 1;
    case WM_APP_SYNCPROG:
        if ((int)wp < 0) /* logged in: on with the work */
        {
            g_login = 0;
            SyncState(g_busy);
        }
        else
            g_percent = (int)wp;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_APP_SYNCDONE:
    {
        int failed = ((const wchar_t *)lp)[0] != 0;
        KillTimer(hwnd, TIMER_BAR);
        g_login = 0;
        if (failed)
            g_bar = 0;
        else /* full for a moment, so that a quick one is seen too */
        {
            g_percent = 100;
            SetTimer(hwnd, TIMER_BARDONE, 600, NULL);
        }
        SyncState(0);
        Account_Refresh();
        Git_Refresh(g_root);
        if (failed && !g_cancelled)
            Dialog_Box(GetAncestor(hwnd, GA_ROOT), (const wchar_t *)lp, L"Git", MB_OK | MB_ICONERROR);
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_BARDONE)
        {
            KillTimer(hwnd, TIMER_BARDONE);
            g_bar = 0;
        }
        else
            g_phase += 5;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_DRAWITEM:
        if (wp == ID_COMMIT)
            DrawButton((const DRAWITEMSTRUCT *)lp);
        else
            DrawSync((const DRAWITEMSTRUCT *)lp);
        return TRUE;
    case WM_COMMAND:
        if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS)
            InvalidateRect(hwnd, NULL, FALSE); /* the border */
        if (LOWORD(wp) == ID_SUMMARY && HIWORD(wp) == EN_CHANGE)
            UpdateButton();
        else if (LOWORD(wp) == ID_COMMIT && HIWORD(wp) == BN_CLICKED)
            Commit();
        else if ((LOWORD(wp) == ID_PULL || LOWORD(wp) == ID_PUSH) && g_login)
        {
            g_cancelled = 1;
            Sync_Cancel();
        }
        else if ((LOWORD(wp) == ID_PULL || LOWORD(wp) == ID_PUSH) && !g_busy &&
                 Sync_Start(hwnd, g_root, LOWORD(wp) == ID_PUSH))
        {
            g_cancelled = g_percent = g_phase = 0;
            g_bar = 1;
            KillTimer(hwnd, TIMER_BARDONE);
            SetTimer(hwnd, TIMER_BAR, 30, NULL);
            SyncState(LOWORD(wp));
        }
        return 0;
    case WM_RBUTTONUP:
    {
        int i = RowAt(lp), state;
        if (i >= 0 && !g_busy)
        {
            const wchar_t *path = Git_Change(i, &state);
            GitView_File(hwnd, GET_Y_LPARAM(lp), g_root, path, state);
        }
        return 0;
    }
    case WM_LBUTTONUP:
    {
        int i = RowAt(lp), state;
        const wchar_t *path;
        wchar_t *copy;
        int top = GET_Y_LPARAM(lp);
        RECT client;
        if (GitView_Close()) /* a click outside a drop-down only closes it */
            return 0;
        GetClientRect(hwnd, &client);
        if (top >= HEAD_H && top < BRANCH_Y)
        {
            GitView_Repos(hwnd, BRANCH_Y - 2, g_root);
            return 0;
        }
        if (!g_root[0])
        {
            if (top >= BRANCH_Y + BRANCH_H + 4 && top < BRANCH_Y + BRANCH_H + 34)
            {
                if (Tree_Folder()[0])
                    Publish_Show(hwnd, Tree_Folder(), L"");
                else
                    Dialog_Box(GetAncestor(hwnd, GA_ROOT), L"先にフォルダーを開いてください。", L"Git", MB_OK);
            }
            return 0;
        }
        if (top >= BRANCH_Y && top < BRANCH_Y + BRANCH_H)
        {
            if (!g_busy)
                GitView_Branches(hwnd, BRANCH_Y + BRANCH_H, g_root);
            return 0;
        }
        if (top >= BRANCH_Y + BRANCH_H && top < LIST_Y && GET_X_LPARAM(lp) > client.right - 60)
        {
            GitView_History(hwnd, g_root);
            return 0;
        }
        if (i >= 0 && !g_busy && GET_X_LPARAM(lp) >= client.right - 50 && GET_X_LPARAM(lp) < client.right - 30)
        {
            path = Git_Change(i, &state);
            copy = _wcsdup(path);
            if (copy)
                GitView_Discard(hwnd, g_root, copy, state);
            free(copy);
            return 0;
        }
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp), k;
        if (x < BOX_W && y >= BRANCH_Y + BRANCH_H && y < LIST_Y) /* all or none */
        {
            int on = g_offCount > 0;
            for (k = 0; k < Git_Count(); k++)
                Check(Git_Change(k, &state), on);
        }
        else if (i < 0)
            return 0;
        else if (x < BOX_W)
        {
            path = Git_Change(i, &state);
            Check(path, Off(path) >= 0);
        }
        if (x < BOX_W)
        {
            UpdateButton();
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        path = Git_Change(i, &state);
        copy = _wcsdup(path);
        if (copy && !PostMessageW(GetParent(hwnd), WM_APP_DIFF, 0, (LPARAM)copy))
            free(copy);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

HWND GitPanel_Create(HWND parent, HINSTANCE inst)
{
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = PanelProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"PromGitPanel";
    RegisterClassW(&wc);
    g_panel = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent, NULL, inst, NULL);
    g_summary = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_CLIPSIBLINGS | ES_AUTOHSCROLL, 0, 0, 0, 0, g_panel,
                                (HMENU)ID_SUMMARY, inst, NULL);
    g_body = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_CLIPSIBLINGS | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN,
                             0, 0, 0, 0, g_panel, (HMENU)ID_BODY, inst, NULL);
    g_button = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_CLIPSIBLINGS | BS_OWNERDRAW, 0, 0, 0, 0, g_panel,
                               (HMENU)ID_COMMIT, inst, NULL);
    SetWindowSubclass(g_button, ButtonProc, 1, 0);
    g_pull = CreateWindowExW(0, L"BUTTON", L"プル", WS_CHILD | WS_CLIPSIBLINGS | BS_OWNERDRAW, 0, 0, 0, 0, g_panel,
                             (HMENU)ID_PULL, inst, NULL);
    g_push = CreateWindowExW(0, L"BUTTON", L"プッシュ", WS_CHILD | WS_CLIPSIBLINGS | BS_OWNERDRAW, 0, 0, 0, 0, g_panel,
                             (HMENU)ID_PUSH, inst, NULL);
    SetWindowSubclass(g_pull, ButtonProc, 1, 0);
    SetWindowSubclass(g_push, ButtonProc, 1, 0);
    SendMessageW(g_summary, WM_SETFONT, (WPARAM)Small(), FALSE);
    SendMessageW(g_body, WM_SETFONT, (WPARAM)Small(), FALSE);
    SendMessageW(g_summary, EM_SETLIMITTEXT, 200, 0);
    SendMessageW(g_body, EM_SETLIMITTEXT, 4000, 0);
    SetWindowSubclass(g_summary, BoxProc, 1, (DWORD_PTR)L"要約（必須）");
    SetWindowSubclass(g_body, BoxProc, 1, (DWORD_PTR)L"説明");
    return g_panel;
}
