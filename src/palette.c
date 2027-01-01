/* quick open (by name) and folder-wide search, in one box over the editor */
#include <windows.h>
#include <windowsx.h>
#include <stdlib.h>
#include <wchar.h>
#include "palette.h"
#include "tree.h"
#include "ui.h"
#include "theme.h"

#define MAX_FILES 20000
#define MAX_HITS 2000
#define MAX_SIZE (2 * 1024 * 1024)
#define ROW 24
#define TOP 66

typedef struct
{
    int file, line; /* line 0: the file itself */
    wchar_t *text;  /* the matching line */
} Hit;

static HWND g_main, g_bar, g_box, g_list;
static wchar_t **g_files, g_root[MAX_PATH], g_query[256];
static int g_fileCount, g_next, g_inText;
static Hit g_hits[MAX_HITS];
static int g_count;

static void Collect(const wchar_t *dir, int depth)
{
    wchar_t path[MAX_PATH];
    WIN32_FIND_DATAW f;
    HANDLE h;
    if (depth > 32 || _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\*", dir) < 0)
        return;
    h = FindFirstFileW(path, &f);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do
    {
        const wchar_t *n = f.cFileName;
        if (!wcscmp(n, L".") || !wcscmp(n, L"..") ||
            _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\%s", dir, n) < 0)
            continue;
        if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            /* generated or huge folders, and links that could loop */
            if (_wcsicmp(n, L".git") && _wcsicmp(n, L"node_modules") && _wcsicmp(n, L"build") &&
                !(f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                Collect(path, depth + 1);
        }
        else if (g_fileCount < MAX_FILES)
            g_files[g_fileCount++] = _wcsdup(path);
    } while (FindNextFileW(h, &f));
    FindClose(h);
}

static const wchar_t *Relative(int file)
{
    return g_files[file] + wcslen(g_root) + 1;
}

static void Add(int file, int line, const wchar_t *text)
{
    if (g_count >= MAX_HITS)
        return;
    g_hits[g_count].file = file;
    g_hits[g_count].line = line;
    g_hits[g_count++].text = text ? _wcsdup(text) : NULL;
}

static void Clear(void)
{
    while (g_count)
        free(g_hits[--g_count].text);
    SendMessageW(g_list, LB_SETCOUNT, 0, 0);
}

static void Refill(void)
{
    int sel = ListBox_GetCurSel(g_list), top = ListBox_GetTopIndex(g_list);
    SendMessageW(g_list, LB_SETCOUNT, g_count, 0); /* this forgets both */
    if (g_count)
    {
        ListBox_SetCurSel(g_list, sel < 0 ? 0 : sel);
        ListBox_SetTopIndex(g_list, top);
    }
    InvalidateRect(g_bar, NULL, FALSE);
}

/* 0: the name contains it, 1: the path does, 2: the letters appear in order */
static int Rank(const wchar_t *path, const wchar_t *q)
{
    wchar_t low[MAX_PATH], *name;
    const wchar_t *p;
    wcscpy_s(low, MAX_PATH, path);
    CharLowerW(low);
    name = wcsrchr(low, L'\\');
    if (wcsstr(name ? name + 1 : low, q))
        return 0;
    if (wcsstr(low, q))
        return 1;
    for (p = low; *p && *q; p++)
        if (*p == *q)
            q++;
    return *q ? -1 : 2;
}

static void SearchFile(int file)
{
    HANDLE h = CreateFileW(g_files[file], GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, 0, NULL);
    DWORD size, got = 0;
    char *data;
    wchar_t *text, *line, *end;
    int n, number = 1;
    UINT page = CP_UTF8;
    if (h == INVALID_HANDLE_VALUE)
        return;
    size = GetFileSize(h, NULL);
    data = size && size <= MAX_SIZE ? malloc(size) : NULL;
    if (data && !ReadFile(h, data, size, &got, NULL))
        got = 0;
    CloseHandle(h);
    if (!got || memchr(data, 0, got < 4096 ? got : 4096)) /* binary */
    {
        free(data);
        return;
    }
    n = MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, data, got, NULL, 0);
    if (!n)
    {
        page = 932;
        n = MultiByteToWideChar(page, 0, data, got, NULL, 0);
    }
    text = malloc((n + 1) * sizeof(wchar_t));
    if (text)
    {
        MultiByteToWideChar(page, 0, data, got, text, n);
        text[n] = 0;
        for (line = text; line && g_count < MAX_HITS; line = end, number++)
        {
            wchar_t shown[200], *low;
            end = wcschr(line, L'\n');
            if (end)
                *end++ = 0;
            low = _wcsdup(line);
            if (!low)
                break;
            CharLowerW(low);
            if (wcsstr(low, g_query))
            {
                const wchar_t *s = line + wcsspn(line, L" \t\xfeff");
                wcsncpy_s(shown, ARRAYSIZE(shown), s, _TRUNCATE);
                Add(file, number, shown);
            }
            free(low);
        }
        free(text);
    }
    free(data);
}

static void Query(void)
{
    int i, rank;
    KillTimer(g_bar, 1);
    Clear();
    GetWindowTextW(g_box, g_query, ARRAYSIZE(g_query));
    CharLowerW(g_query);
    g_next = 0;
    if (g_inText)
    {
        if (g_query[0])
            SetTimer(g_bar, 1, 200, NULL); /* wait for typing to pause */
        else
            g_next = g_fileCount;
    }
    else
        for (rank = 0; rank < 3; rank++)
            for (i = 0; i < g_fileCount; i++)
                if (Rank(Relative(i), g_query) == rank)
                    Add(i, 0, NULL);
    Refill();
}

/* a short slice at a time, so that typing never stalls */
static void Step(void)
{
    ULONGLONG until = GetTickCount64() + 30;
    while (g_next < g_fileCount && g_count < MAX_HITS && GetTickCount64() < until)
        SearchFile(g_next++);
    if (g_next < g_fileCount && g_count < MAX_HITS)
        SetTimer(g_bar, 1, 10, NULL);
    else
        KillTimer(g_bar, 1);
    Refill();
}

static void Close(void)
{
    if (!IsWindowVisible(g_bar))
        return;
    KillTimer(g_bar, 1);
    ShowWindow(g_bar, SW_HIDE);
    Clear();
    while (g_fileCount)
        free(g_files[--g_fileCount]);
}

static void Choose(void)
{
    wchar_t path[MAX_PATH];
    int i = ListBox_GetCurSel(g_list), line;
    if (i < 0 || i >= g_count)
        return;
    wcscpy_s(path, MAX_PATH, g_files[g_hits[i].file]);
    line = g_hits[i].line;
    ReleaseCapture(); /* the list holds the mouse during a click */
    Close();
    SendMessageW(g_main, WM_APP_JUMP, line, (LPARAM)path);
}

void Palette_Show(int inText)
{
    RECT c;
    HWND w;
    int width, height;
    Close();
    g_inText = inText;
    wcscpy_s(g_root, MAX_PATH, Tree_Folder());
    if (g_root[0] && g_root[wcslen(g_root) - 1] == L'\\')
        g_root[wcslen(g_root) - 1] = 0;
    if (g_root[0])
        Collect(g_root, 0);
    /* keep the editors from painting over the box */
    for (w = GetWindow(g_main, GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT))
        SetWindowLongPtrW(w, GWL_STYLE, GetWindowLongPtrW(w, GWL_STYLE) | WS_CLIPSIBLINGS);
    GetClientRect(g_main, &c);
    width = c.right - 80 < 720 ? c.right - 80 : 720;
    height = c.bottom - 140 < TOP + 16 * ROW ? c.bottom - 140 : TOP + 16 * ROW;
    SetWindowPos(g_bar, HWND_TOP, (c.right - width) / 2, 60, width, height, SWP_SHOWWINDOW);
    MoveWindow(g_box, 14, 12, width - 28, 22, TRUE);
    MoveWindow(g_list, 2, TOP, width - 4, height - TOP - 2, TRUE);
    SetWindowTextW(g_box, L"");
    Query();
    SetFocus(g_box);
}

int Palette_Message(const MSG *msg)
{
    int i = ListBox_GetCurSel(g_list);
    if (msg->message != WM_KEYDOWN || (msg->hwnd != g_box && msg->hwnd != g_list))
        return 0;
    switch (msg->wParam)
    {
    case VK_ESCAPE:
        Close();
        SendMessageW(g_main, WM_APP_JUMP, 0, 0); /* back to the editor */
        return 1;
    case VK_RETURN:
        Choose();
        return 1;
    case VK_UP:
    case VK_DOWN:
        i += msg->wParam == VK_UP ? -1 : 1;
        if (i >= 0 && i < g_count)
            ListBox_SetCurSel(g_list, i);
        return 1;
    }
    return 0;
}

static void DrawRow(const DRAWITEMSTRUCT *d)
{
    wchar_t text[MAX_PATH + 240];
    RECT r = d->rcItem;
    int on = d->itemState & ODS_SELECTED;
    SetDCBrushColor(d->hDC, on ? RGB(58, 63, 75) : RGB(35, 38, 46));
    FillRect(d->hDC, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    if ((int)d->itemID < 0 || (int)d->itemID >= g_count)
        return;
    if (g_hits[d->itemID].line)
        swprintf_s(text, ARRAYSIZE(text), L"%s:%d   %s", Relative(g_hits[d->itemID].file),
                   g_hits[d->itemID].line, g_hits[d->itemID].text);
    else
        wcscpy_s(text, ARRAYSIZE(text), Relative(g_hits[d->itemID].file));
    SelectObject(d->hDC, Ui_Font());
    SetBkMode(d->hDC, TRANSPARENT);
    SetTextColor(d->hDC, RGB(230, 230, 230));
    r.left += 12;
    DrawTextW(d->hDC, text, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX | DT_EXPANDTABS);
}

static void Paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    HGDIOBJ old = SelectObject(dc, Ui_Font());
    RECT c, r;
    wchar_t text[160];
    GetClientRect(hwnd, &c);
    SetDCBrushColor(dc, RGB(35, 38, 46));
    FillRect(dc, &c, (HBRUSH)GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, RGB(58, 63, 75));
    FrameRect(dc, &c, (HBRUSH)GetStockObject(DC_BRUSH));
    SetRect(&r, 8, 8, c.right - 8, 38);
    SetDCBrushColor(dc, RGB(24, 26, 31));
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    if (!g_root[0])
        wcscpy_s(text, ARRAYSIZE(text), L"先にフォルダーを開いてください (Esc: 閉じる)");
    else if (!g_inText)
        swprintf_s(text, ARRAYSIZE(text), L"ファイル名で開く: %d 件", g_count);
    else
        swprintf_s(text, ARRAYSIZE(text), L"フォルダー内を検索: %d 件%s", g_count,
                   g_count >= MAX_HITS ? L" (上限)" : g_query[0] && g_next < g_fileCount ? L" (検索中…)" : L"");
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(170, 175, 186));
    SetRect(&r, 14, 42, c.right - 14, TOP - 2);
    DrawTextW(dc, text, -1, &r, DT_SINGLELINE | DT_VCENTER);
    SelectObject(dc, old);
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_TIMER:
        Step();
        return 0;
    case WM_MEASUREITEM:
        ((MEASUREITEMSTRUCT *)lp)->itemHeight = ROW;
        return TRUE;
    case WM_DRAWITEM:
        DrawRow((const DRAWITEMSTRUCT *)lp);
        return TRUE;
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, RGB(230, 230, 230));
        SetBkColor((HDC)wp, msg == WM_CTLCOLOREDIT ? RGB(24, 26, 31) : RGB(35, 38, 46));
        SetDCBrushColor((HDC)wp, msg == WM_CTLCOLOREDIT ? RGB(24, 26, 31) : RGB(35, 38, 46));
        return (LRESULT)GetStockObject(DC_BRUSH);
    case WM_COMMAND:
        if ((HWND)lp == g_box && HIWORD(wp) == EN_CHANGE && IsWindowVisible(hwnd))
            Query();
        else if ((HWND)lp == g_list && HIWORD(wp) == LBN_SELCHANGE)
            Choose(); /* a click; arrow keys do not send this */
        else if ((((HWND)lp == g_box && HIWORD(wp) == EN_KILLFOCUS) ||
                  ((HWND)lp == g_list && HIWORD(wp) == LBN_KILLFOCUS)) &&
                 GetFocus() != g_box && GetFocus() != g_list)
            Close();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void Palette_Create(HWND main, HINSTANCE inst)
{
    WNDCLASSW wc = {0};
    g_main = main;
    g_files = calloc(MAX_FILES, sizeof(*g_files));
    if (!g_files)
        return;
    wc.lpfnWndProc = Proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"PromEditorPalette";
    RegisterClassW(&wc);
    g_bar = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                            0, 0, 0, 0, main, NULL, inst, NULL);
    g_box = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                            0, 0, 0, 0, g_bar, NULL, inst, NULL);
    g_list = CreateWindowExW(0, L"LISTBOX", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NODATA |
                             LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT | LBS_NOTIFY,
                             0, 0, 0, 0, g_bar, NULL, inst, NULL);
    SendMessageW(g_box, WM_SETFONT, (WPARAM)Ui_Font(), FALSE);
    SendMessageW(g_box, EM_SETLIMITTEXT, 255, 0);
}
