/* choosing a repository, and cloning one */
#define COBJMACROS
#include <windows.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <git2.h>
#include "repos.h"
#include "github.h"
#include "gitpanel.h"
#include "ui.h"
#include "theme.h"

#define KEY L"Software\\PromEditor"
#define RECENT 10
#define HEAD_H 30 /* the same as the Git panel's */
#define ID_FIELD 101
#define ID_LIST 102
#define ID_CLONE 103
#define ID_DEST 104
#define ID_BROWSE 105
#define ID_BACK 106
#define WM_APP_LIST (WM_APP + 1)
#define WM_APP_PERCENT (WM_APP + 2)
#define WM_APP_CLONED (WM_APP + 3)
#define BACK RGB(24, 26, 31)
#define FIELD RGB(35, 38, 46)

static wchar_t g_recent[RECENT][MAX_PATH];
/* g_window: the clone view, a child that covers the Git panel */
static HWND g_window, g_field, g_list, g_button, g_folder, g_browse, g_back, g_main;
static int g_shown;
static GitHubRepo g_repos[100];
static int g_count, g_loading, g_cloning, g_percent;
static volatile LONG g_cancel;
static wchar_t g_url[512], g_dest[MAX_PATH], g_error[512];

static int Load(void)
{
    static wchar_t all[RECENT * MAX_PATH + 1];
    DWORD size = sizeof(all) - 2 * sizeof(wchar_t);
    const wchar_t *p;
    int n = 0;
    memset(all, 0, sizeof(all));
    if (RegGetValueW(HKEY_CURRENT_USER, KEY, L"Repos", RRF_RT_REG_MULTI_SZ, NULL, all, &size))
        return 0;
    for (p = all; *p && n < RECENT; p += wcslen(p) + 1)
        wcsncpy_s(g_recent[n++], MAX_PATH, p, _TRUNCATE);
    return n;
}

void Repos_Remember(const wchar_t *root)
{
    static wchar_t all[RECENT * MAX_PATH + 1];
    int i, n, used = 1;
    size_t at;
    if (!root[0])
        return;
    n = Load();
    wcsncpy_s(all, MAX_PATH, root, _TRUNCATE);
    at = wcslen(all) + 1;
    for (i = 0; i < n && used < RECENT; i++)
        if (_wcsicmp(g_recent[i], root))
        {
            wcscpy_s(all + at, MAX_PATH, g_recent[i]);
            at += wcslen(g_recent[i]) + 1;
            used++;
        }
    all[at++] = 0;
    RegSetKeyValueW(HKEY_CURRENT_USER, KEY, L"Repos", REG_MULTI_SZ, all, (DWORD)(at * sizeof(wchar_t)));
}

static void Open(const wchar_t *folder)
{
    wchar_t *copy = folder ? _wcsdup(folder) : NULL;
    if (!PostMessageW(g_main, WM_APP_OPENREPO, 0, (LPARAM)copy))
        free(copy);
}

static DWORD WINAPI ListWorker(LPVOID window)
{
    static GitHubRepo found[100];
    int n = GitHub_Repos(found, ARRAYSIZE(found));
    SendMessageW((HWND)window, WM_APP_LIST, n, (LPARAM)found);
    return 0;
}

static int Credentials(git_credential **out, const char *url, const char *user, unsigned int types, void *data)
{
    char token[256];
    int *tried = (int *)data;
    (void)user;
    /* the token goes to github.com and nowhere else */
    if (_strnicmp(url, "https://github.com/", 19) || !(types & GIT_CREDENTIAL_USERPASS_PLAINTEXT) ||
        (*tried)++ || !GitHub_Token(token, sizeof(token)))
        return GIT_EAUTH;
    return git_credential_userpass_plaintext_new(out, "x-access-token", token);
}

static int Transfer(const git_indexer_progress *s, void *data)
{
    static int last;
    int percent = s->total_objects
                      ? (int)((unsigned long long)(s->received_objects + s->indexed_objects) * 50 / s->total_objects)
                      : 0;
    (void)data;
    if (percent != last)
        PostMessageW(g_window, WM_APP_PERCENT, (WPARAM)(last = percent), 0);
    return g_cancel ? -1 : 0;
}

static DWORD WINAPI CloneWorker(LPVOID unused)
{
    char url[1024], path[MAX_PATH * 3];
    git_repository *repo = NULL;
    git_clone_options options = GIT_CLONE_OPTIONS_INIT;
    int tried = 0, result = -1;
    (void)unused;

    options.fetch_opts.callbacks.credentials = Credentials;
    options.fetch_opts.callbacks.transfer_progress = Transfer;
    options.fetch_opts.callbacks.payload = &tried;
    g_error[0] = 0;
    if (WideCharToMultiByte(CP_UTF8, 0, g_url, -1, url, sizeof(url), NULL, NULL) &&
        WideCharToMultiByte(CP_UTF8, 0, g_dest, -1, path, sizeof(path), NULL, NULL))
        result = git_clone(&repo, url, path, &options);
    if (result)
    {
        const git_error *e = git_error_last();
        if (tried)
            wcscpy_s(g_error, ARRAYSIZE(g_error),
                     L"認証できません。エクスプローラー下部のボタンから GitHub にログインしてください。");
        else if (!e || !e->message ||
                 !MultiByteToWideChar(CP_UTF8, 0, e->message, -1, g_error, ARRAYSIZE(g_error)))
            wcscpy_s(g_error, ARRAYSIZE(g_error), L"クローンできませんでした。");
    }
    git_repository_free(repo);
    PostMessageW(g_window, WM_APP_CLONED, result == 0, 0);
    return 0;
}

/* the repositories whose name contains what was typed */
static void Filter(void)
{
    wchar_t text[512], name[140];
    int i;
    GetWindowTextW(g_field, text, ARRAYSIZE(text));
    CharLowerW(text);
    SendMessageW(g_list, LB_RESETCONTENT, 0, 0);
    for (i = 0; i < g_count; i++)
    {
        wcscpy_s(name, ARRAYSIZE(name), g_repos[i].name);
        CharLowerW(name);
        if (wcsstr(name, text) || wcsstr(text, L"://"))
            SendMessageW(g_list, LB_ADDSTRING, 0, (LPARAM)g_repos[i].name);
    }
    SendMessageW(g_list, LB_SETCURSEL, 0, 0); /* so that Enter takes the first */
}

static int PickFolder(wchar_t *out)
{
    IFileOpenDialog *dialog;
    IShellItem *item;
    PWSTR path = NULL;
    int ok = 0;
    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog,
                                (void **)&dialog)))
        return 0;
    IFileOpenDialog_SetOptions(dialog, FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    IFileOpenDialog_SetTitle(dialog, L"クローン先（この中にフォルダーを作ります）");
    if (SUCCEEDED(IFileOpenDialog_Show(dialog, g_main)) &&
        SUCCEEDED(IFileOpenDialog_GetResult(dialog, &item)))
    {
        if (SUCCEEDED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &path)))
        {
            wcsncpy_s(out, MAX_PATH, path, _TRUNCATE);
            CoTaskMemFree(path);
            ok = 1;
        }
        IShellItem_Release(item);
    }
    IFileOpenDialog_Release(dialog);
    return ok;
}

/* a URL typed in the box wins over the chosen line */
static void Say(const wchar_t *message)
{
    wcsncpy_s(g_error, ARRAYSIZE(g_error), message, _TRUNCATE);
    InvalidateRect(g_window, NULL, TRUE);
}

static void Clone(void)
{
    wchar_t text[512], folder[MAX_PATH], name[MAX_PATH], *p;
    HANDLE thread;
    size_t n;
    int i;

    if (g_cloning)
        return;
    GetWindowTextW(g_field, text, ARRAYSIZE(text));
    if (wcsstr(text, L"://"))
        wcscpy_s(g_url, ARRAYSIZE(g_url), text);
    else
    {
        i = (int)SendMessageW(g_list, LB_GETCURSEL, 0, 0);
        if (i < 0 || SendMessageW(g_list, LB_GETTEXTLEN, i, 0) >= ARRAYSIZE(name))
        {
            Say(L"URL を入力するか、リポジトリを選んでください。");
            return;
        }
        SendMessageW(g_list, LB_GETTEXT, i, (LPARAM)name);
        swprintf_s(g_url, ARRAYSIZE(g_url), L"https://github.com/%s.git", name);
    }
    for (n = wcslen(g_url); n && g_url[n - 1] == L'/'; n--)
        g_url[n - 1] = 0;
    p = wcsrchr(g_url, L'/');
    wcsncpy_s(name, MAX_PATH, p ? p + 1 : g_url, _TRUNCATE);
    n = wcslen(name);
    if (n > 4 && !_wcsicmp(name + n - 4, L".git"))
        name[n - 4] = 0;
    if (!name[0] || !wcscmp(name, L"..") || !wcscmp(name, L".") || wcspbrk(name, L"\\:*?\"<>|"))
    {
        Say(L"URL を確認してください。");
        return;
    }
    GetWindowTextW(g_folder, folder, ARRAYSIZE(folder));
    if (!folder[0] || (folder[1] != L':' && wcsncmp(folder, L"\\\\", 2)))
    {
        Say(L"保存先をフルパスで指定してください。");
        return;
    }
    n = wcslen(folder);
    _snwprintf_s(g_dest, MAX_PATH, _TRUNCATE, L"%s%s%s", folder, n && folder[n - 1] == L'\\' ? L"" : L"\\", name);
    g_cloning = 1;
    g_percent = 0;
    g_cancel = 0;
    g_error[0] = 0;
    EnableWindow(g_button, FALSE);
    SetWindowTextW(g_back, L"中止");
    thread = CreateThread(NULL, 0, CloneWorker, NULL, 0, NULL);
    if (thread)
        CloseHandle(thread);
    else
    {
        g_cloning = 0;
        EnableWindow(g_button, TRUE);
        SetWindowTextW(g_back, L"戻る");
        Say(L"クローンを開始できませんでした。");
        return;
    }
    InvalidateRect(g_window, NULL, TRUE);
}

static void Hide(void)
{
    int focused = GetFocus() == g_window || IsChild(g_window, GetFocus());
    g_shown = 0;
    ShowWindow(g_window, SW_HIDE);
    GitPanel_Refresh(); /* brings the commit boxes back */
    if (focused)
        SetFocus(g_main);
}

/* "back"; while cloning it stops the clone instead */
static void Back(void)
{
    if (g_cloning)
        InterlockedExchange(&g_cancel, 1);
    else
        Hide();
}

/* where the lower part (destination, message, button) begins */
static int LowerY(int height)
{
    return height - 172 > 140 ? height - 172 : 140;
}

void Repos_Layout(void)
{
    RECT r;
    int w, y;
    if (!g_window)
        return;
    GetClientRect(GetParent(g_window), &r);
    SetWindowPos(g_window, HWND_TOP, 0, 0, r.right, r.bottom, SWP_NOACTIVATE);
    w = r.right;
    y = LowerY(r.bottom);
    MoveWindow(g_back, w - 66, 4, 58, HEAD_H - 7, TRUE);
    MoveWindow(g_field, 16, 62, w - 32, 18, TRUE);
    MoveWindow(g_list, 8, 94, w - 16, y - 100, TRUE);
    MoveWindow(g_folder, 16, y + 30, w - 98, 18, TRUE);
    MoveWindow(g_browse, w - 66, y + 24, 58, 30, TRUE);
    MoveWindow(g_button, 8, y + 134, w - 16, 30, TRUE);
    InvalidateRect(g_window, NULL, TRUE);
}

static void Label(HDC dc, const wchar_t *s, int left, int top, int right, int bottom, COLORREF color, UINT flags)
{
    RECT r = {left, top, right, bottom};
    SetTextColor(dc, color);
    DrawTextW(dc, s, -1, &r, flags | DT_NOPREFIX);
}

static void Paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT c, box, bar;
    int w, y;
    UINT line = DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;
    COLORREF grey = RGB(145, 149, 160);

    GetClientRect(hwnd, &c);
    w = c.right;
    y = LowerY(c.bottom);
    SelectObject(dc, Ui_Font());
    SetBkMode(dc, TRANSPARENT);
    Label(dc, L"クローン", 14, 0, w - 70, HEAD_H, RGB(204, 204, 204), line);
    Label(dc, g_loading ? L"読み込み中…" : g_count ? L"名前で絞り込み / URL を入力" : L"URL を入力してください",
          14, 32, w - 8, 56, grey, line);
    Label(dc, L"保存先（この中にフォルダーを作成）", 14, y, w - 8, y + 22, grey, line);
    SetDCBrushColor(dc, FIELD);
    SetRect(&box, 8, 56, w - 8, 86);
    FillRect(dc, &box, (HBRUSH)GetStockObject(DC_BRUSH));
    SetRect(&box, 8, y + 24, w - 72, y + 54);
    FillRect(dc, &box, (HBRUSH)GetStockObject(DC_BRUSH));
    if (g_cloning)
    {
        Label(dc, L"クローン中…", 14, y + 66, w - 8, y + 88, grey, line);
        SetRect(&bar, 14, y + 94, w - 14, y + 98);
        SetDCBrushColor(dc, RGB(56, 62, 76));
        FillRect(dc, &bar, (HBRUSH)GetStockObject(DC_BRUSH));
        bar.right = bar.left + (bar.right - bar.left) * g_percent / 100;
        SetDCBrushColor(dc, RGB(56, 139, 253));
        FillRect(dc, &bar, (HBRUSH)GetStockObject(DC_BRUSH));
    }
    else if (g_error[0])
        Label(dc, g_error, 14, y + 62, w - 8, y + 130, RGB(240, 120, 120), DT_WORDBREAK | DT_EDITCONTROL);
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK CloneProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        SetTextColor((HDC)wp, RGB(230, 230, 230));
        SetBkColor((HDC)wp, FIELD);
        SetDCBrushColor((HDC)wp, FIELD);
        return (LRESULT)GetStockObject(DC_BRUSH);
    case WM_CTLCOLORBTN:
        SetDCBrushColor((HDC)wp, BACK);
        return (LRESULT)GetStockObject(DC_BRUSH);
    case WM_DRAWITEM:
    {
        const DRAWITEMSTRUCT *d = (const DRAWITEMSTRUCT *)lp;
        RECT r = d->rcItem;
        wchar_t label[32];
        int off = d->itemState & ODS_DISABLED, main = d->CtlID == ID_CLONE;
        COLORREF fill = !main ? FIELD : off ? RGB(30, 66, 112) : RGB(3, 102, 214);
        SetDCBrushColor(d->hDC, BACK);
        FillRect(d->hDC, &r, (HBRUSH)GetStockObject(DC_BRUSH));
        SelectObject(d->hDC, GetStockObject(DC_BRUSH));
        SelectObject(d->hDC, GetStockObject(DC_PEN));
        SetDCBrushColor(d->hDC, fill);
        SetDCPenColor(d->hDC, d->itemState & ODS_FOCUS ? RGB(190, 214, 255) : main ? fill : RGB(82, 90, 106));
        RoundRect(d->hDC, r.left, r.top, r.right, r.bottom, 8, 8);
        GetWindowTextW(d->hwndItem, label, ARRAYSIZE(label));
        SelectObject(d->hDC, Ui_Font());
        SetBkMode(d->hDC, TRANSPARENT);
        Label(d->hDC, label, r.left, r.top, r.right, r.bottom, off ? RGB(148, 166, 190) : RGB(230, 230, 230),
              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == ID_FIELD && HIWORD(wp) == EN_CHANGE)
        {
            g_error[0] = 0;
            Filter();
            InvalidateRect(hwnd, NULL, TRUE);
        }
        else if ((LOWORD(wp) == ID_CLONE && HIWORD(wp) == BN_CLICKED) ||
                 (LOWORD(wp) == ID_LIST && HIWORD(wp) == LBN_DBLCLK))
            Clone();
        else if (LOWORD(wp) == ID_BROWSE && HIWORD(wp) == BN_CLICKED)
        {
            wchar_t folder[MAX_PATH];
            if (PickFolder(folder))
                SetWindowTextW(g_folder, folder);
        }
        else if (LOWORD(wp) == ID_BACK && HIWORD(wp) == BN_CLICKED)
            Back();
        return 0;
    case WM_APP_LIST:
        g_count = (int)wp;
        memcpy(g_repos, (const void *)lp, g_count * sizeof(g_repos[0]));
        g_loading = 0;
        Filter();
        InvalidateRect(hwnd, NULL, TRUE);
        return 0;
    case WM_APP_PERCENT:
        g_percent = (int)wp;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_APP_CLONED:
        g_cloning = 0;
        EnableWindow(g_button, TRUE);
        SetWindowTextW(g_back, L"戻る");
        InvalidateRect(hwnd, NULL, TRUE);
        if (wp)
        {
            Hide();
            Open(g_dest);
        }
        else if (g_cancel)
            g_error[0] = 0;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static HWND Child(const wchar_t *type, const wchar_t *text, DWORD style, int id)
{
    HWND hwnd = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, g_window,
                                (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(hwnd, WM_SETFONT, (WPARAM)Ui_Font(), FALSE);
    return hwnd;
}

/* the folder beside the open repository, or else the user's own */
static void DefaultFolder(const wchar_t *current)
{
    wchar_t folder[MAX_PATH], *slash;
    size_t n;
    wcsncpy_s(folder, MAX_PATH, current, _TRUNCATE);
    n = wcslen(folder);
    if (n && folder[n - 1] == L'\\')
        folder[n - 1] = 0;
    slash = wcsrchr(folder, L'\\');
    if (slash)
        slash[slash > folder && slash[-1] == L':' ? 1 : 0] = 0;
    else if (!GetEnvironmentVariableW(L"USERPROFILE", folder, MAX_PATH))
        folder[0] = 0;
    SetWindowTextW(g_folder, folder);
}

static void ShowClone(HWND panel, const wchar_t *current)
{
    HANDLE thread;
    if (!g_window)
    {
        WNDCLASSW wc = {0};
        wc.lpfnWndProc = CloneProc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.hbrBackground = CreateSolidBrush(BACK);
        wc.lpszClassName = L"PromClone";
        RegisterClassW(&wc);
        g_window = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0,
                                   0, panel, NULL, wc.hInstance, NULL);
        g_back = Child(L"BUTTON", L"戻る", BS_OWNERDRAW, ID_BACK);
        g_field = Child(L"EDIT", L"", ES_AUTOHSCROLL, ID_FIELD);
        g_list = Child(L"LISTBOX", L"", LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, ID_LIST);
        Ui_ThinList(g_list);
        g_folder = Child(L"EDIT", L"", ES_AUTOHSCROLL, ID_DEST);
        g_browse = Child(L"BUTTON", L"参照…", BS_OWNERDRAW, ID_BROWSE);
        g_button = Child(L"BUTTON", L"クローン", BS_OWNERDRAW, ID_CLONE);
        SendMessageW(g_folder, EM_SETLIMITTEXT, MAX_PATH - 1, 0);
    }
    if (!g_cloning)
    {
        g_error[0] = 0;
        SetWindowTextW(g_field, L"");
        DefaultFolder(current);
        if (!g_loading)
        {
            g_loading = 1;
            thread = CreateThread(NULL, 0, ListWorker, g_window, 0, NULL);
            if (thread)
                CloseHandle(thread);
            else
                g_loading = 0;
        }
    }
    g_shown = 1;
    Repos_Layout();
    ShowWindow(g_window, SW_SHOW);
    GitPanel_Refresh(); /* hides the commit boxes */
    SetFocus(g_field);
}

int Repos_CloneShown(void)
{
    return g_shown;
}

int Repos_Message(const MSG *msg)
{
    HWND order[5], focus = msg->hwnd;
    int i, step;
    if (!g_shown || msg->message != WM_KEYDOWN || (focus != g_window && !IsChild(g_window, focus)))
        return 0;
    if (msg->wParam == VK_ESCAPE)
        Back();
    else if (msg->wParam == VK_RETURN)
    {
        if (focus == g_back)
            Back();
        else if (focus == g_browse)
            SendMessageW(g_browse, BM_CLICK, 0, 0);
        else
            Clone();
    }
    else if (msg->wParam == VK_TAB && GetKeyState(VK_CONTROL) >= 0)
    {
        order[0] = g_field;
        order[1] = g_list;
        order[2] = g_folder;
        order[3] = g_browse;
        order[4] = g_button;
        step = GetKeyState(VK_SHIFT) < 0 ? 4 : 1;
        for (i = 0; i < 4 && order[i] != focus; i++)
            ;
        i = (i + step) % 5;
        if (!IsWindowEnabled(order[i]))
            i = (i + step) % 5;
        SetFocus(order[i]);
    }
    else if (msg->wParam == 'A' && GetKeyState(VK_CONTROL) < 0 && (focus == g_field || focus == g_folder))
        SendMessageW(focus, EM_SETSEL, 0, -1);
    else
        return 0;
    return 1;
}

int Repos_Count(void)
{
    return Load();
}

const wchar_t *Repos_Recent(int i)
{
    return g_recent[i];
}

/* id: 100 + a recent index, 1 to open a folder, 2 to clone */
void Repos_Choose(HWND panel, int id, const wchar_t *current)
{
    g_main = GetParent(panel);
    if (id >= 100)
        Open(g_recent[id - 100]);
    else if (id == 1)
        Open(NULL);
    else if (id == 2)
        ShowClone(panel, current);
}
