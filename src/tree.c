#define COBJMACROS
#include <windows.h>
#include <commctrl.h>
#include <shobjidl.h>
#include <uxtheme.h>
#include <stdlib.h>
#include <wchar.h>
#include "tree.h"
#include "ui.h"

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

typedef struct
{
    int isDir;
    wchar_t path[MAX_PATH];
} Node;
static HWND g_tree;

static HTREEITEM AddItem(HTREEITEM parent, const wchar_t *name, const wchar_t *path, int isDir)
{
    TVINSERTSTRUCTW in = {0};
    Node *node = (Node *)malloc(sizeof(Node));
    if (!node)
        return NULL;
    node->isDir = isDir;
    wcscpy_s(node->path, MAX_PATH, path);
    in.hParent = parent;
    in.hInsertAfter = TVI_LAST;
    in.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_CHILDREN;
    (void)name;
    in.item.pszText = LPSTR_TEXTCALLBACKW; /* shortened while drawing */
    in.item.lParam = (LPARAM)node;
    in.item.cChildren = isDir;
    return TreeView_InsertItem(g_tree, &in);
}

/* Read one folder level: folders first, then files */
static void AddChildren(HTREEITEM parent, const wchar_t *dir)
{
    wchar_t path[MAX_PATH];
    WIN32_FIND_DATAW fd;
    int wantDir;

    for (wantDir = 1; wantDir >= 0; wantDir--)
    {
        HANDLE find;
        if (_snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\*", dir) < 0)
            return;
        find = FindFirstFileW(path, &fd);
        if (find == INVALID_HANDLE_VALUE)
            return;
        do
        {
            int isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            if (isDir != wantDir || !wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L".."))
                continue;
            if (_snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\%s", dir, fd.cFileName) < 0)
                continue;
            AddItem(parent, fd.cFileName, path, isDir);
        } while (FindNextFileW(find, &fd));
        FindClose(find);
    }
}

HWND Tree_Create(HWND parent, HINSTANCE inst)
{
    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_TREEVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    g_tree = CreateWindowExW(0, WC_TREEVIEWW, L"", WS_CHILD | TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS | TVS_FULLROWSELECT | TVS_NOHSCROLL, 0, 0, 0, 0, parent, NULL, inst, NULL);
    if (!g_tree)
        return NULL;
    SetWindowTheme(g_tree, L"DarkMode_Explorer", NULL);
    TreeView_SetBkColor(g_tree, RGB(24, 26, 31));
    TreeView_SetTextColor(g_tree, RGB(204, 204, 204));
    SendMessageW(g_tree, WM_SETFONT, (WPARAM)Ui_Font(), TRUE);
    TreeView_SetItemHeight(g_tree, 24);
    TreeView_SetExtendedStyle(g_tree, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    return g_tree;
}

int Tree_OpenPath(const wchar_t *folder)
{
    wchar_t path[MAX_PATH];
    const wchar_t *name;
    HTREEITEM root;
    DWORD attr;
    size_t len = wcslen(folder);

    if (!len || len >= MAX_PATH - 2)
        return 0;
    wcscpy_s(path, MAX_PATH, folder);
    /* "C:" alone means the current directory, so test "C:\" */
    if (path[len - 1] == L':')
        wcscat_s(path, MAX_PATH, L"\\");
    attr = GetFileAttributesW(path);
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY))
        return 0;
    /* drop a trailing backslash before building child paths */
    len = wcslen(path);
    if (path[len - 1] == L'\\')
        path[len - 1] = L'\0';

    TreeView_DeleteAllItems(g_tree);
    name = wcsrchr(path, L'\\');
    root = AddItem(TVI_ROOT, name ? name + 1 : path, path, 1);
    if (!root)
        return 0;
    AddChildren(root, path);
    TreeView_Expand(g_tree, root, TVE_EXPAND);
    return 1;
}

const wchar_t *Tree_Folder(void)
{
    TVITEMW tv = {0};
    tv.mask = TVIF_PARAM;
    tv.hItem = TreeView_GetRoot(g_tree);
    if (!tv.hItem || !TreeView_GetItem(g_tree, &tv))
        return L"";
    return ((Node *)tv.lParam)->path;
}

int Tree_OpenFolder(HWND parent)
{
    IFileOpenDialog *dlg;
    IShellItem *item;
    PWSTR path = NULL;
    int ok = 0;

    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IFileOpenDialog, (void **)&dlg)))
        return 0;
    IFileOpenDialog_SetOptions(dlg, FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    if (SUCCEEDED(IFileOpenDialog_Show(dlg, parent)) &&
        SUCCEEDED(IFileOpenDialog_GetResult(dlg, &item)))
    {
        if (SUCCEEDED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &path)))
        {
            ok = Tree_OpenPath(path);
            CoTaskMemFree(path);
        }
        IShellItem_Release(item);
    }
    IFileOpenDialog_Release(dlg);
    return ok;
}

static void RequestOpen(HWND parent, HTREEITEM item)
{
    TVITEMW tv = {0};
    Node *node;
    wchar_t *copy;
    if (!item)
        return;
    tv.mask = TVIF_PARAM;
    tv.hItem = item;
    if (!TreeView_GetItem(g_tree, &tv))
        return;
    node = (Node *)tv.lParam;
    if (node->isDir)
        return;
    copy = _wcsdup(node->path);
    if (copy && !PostMessageW(parent, WM_APP_OPENFILE, 0, (LPARAM)copy))
        free(copy);
}

/* Supply the item text, cut with "..." to fit the visible width */
static void FitName(TVITEMW *item)
{
    const wchar_t *path = ((Node *)item->lParam)->path;
    const wchar_t *name = wcsrchr(path, L'\\');
    HTREEITEM up = item->hItem;
    RECT visible;
    SIZE size;
    HDC dc;
    HGDIOBJ old;
    int level = 0, room, fit = 0, len;

    name = name ? name + 1 : path;
    wcsncpy_s(item->pszText, item->cchTextMax, name, _TRUNCATE);
    while ((up = TreeView_GetParent(g_tree, up)) != NULL)
        level++;
    if (GetWindowRgnBox(g_tree, &visible) == ERROR)
        return;
    room = visible.right - (level + 1) * (int)TreeView_GetIndent(g_tree) - 12;
    if (room < 0)
        room = 0;

    len = (int)wcslen(item->pszText);
    dc = GetDC(g_tree);
    old = SelectObject(dc, Ui_Font());
    GetTextExtentPoint32W(dc, item->pszText, len, &size);
    if (size.cx > room)
    {
        SIZE dots;
        GetTextExtentPoint32W(dc, L"...", 3, &dots);
        GetTextExtentExPointW(dc, item->pszText, len,
                              room > dots.cx ? room - dots.cx : 0, &fit, NULL, &size);
        if (fit > item->cchTextMax - 4)
            fit = item->cchTextMax - 4;
        if (fit >= 0)
            wcscpy_s(item->pszText + fit, item->cchTextMax - fit, L"...");
    }
    SelectObject(dc, old);
    ReleaseDC(g_tree, dc);
}

void Tree_Notify(HWND parent, NMHDR *hdr)
{
    NMTREEVIEWW *tv = (NMTREEVIEWW *)hdr;

    if (hdr->code == TVN_GETDISPINFOW)
    {
        TVITEMW *item = &((NMTVDISPINFOW *)hdr)->item;
        if (item->mask & TVIF_TEXT)
            FitName(item);
    }
    else if (hdr->code == TVN_DELETEITEMW)
    {
        free((void *)tv->itemOld.lParam);
    }
    else if (hdr->code == TVN_ITEMEXPANDINGW && tv->action == TVE_EXPAND)
    {
        if (!TreeView_GetChild(g_tree, tv->itemNew.hItem))
            AddChildren(tv->itemNew.hItem, ((Node *)tv->itemNew.lParam)->path);
    }
    else if (hdr->code == TVN_ITEMEXPANDEDW && tv->action == TVE_COLLAPSE)
    {
        /* forget the children so the next expand reads the disk again */
        TreeView_Expand(g_tree, tv->itemNew.hItem, TVE_COLLAPSE | TVE_COLLAPSERESET);
    }
    else if (hdr->code == NM_CLICK)
    {
        TVHITTESTINFO hit = {0};
        GetCursorPos(&hit.pt);
        ScreenToClient(g_tree, &hit.pt);
        TreeView_HitTest(g_tree, &hit);
        if (hit.flags & (TVHT_ONITEM | TVHT_ONITEMRIGHT | TVHT_ONITEMINDENT))
            RequestOpen(parent, hit.hItem);
    }
    else if (hdr->code == NM_RETURN)
    {
        RequestOpen(parent, TreeView_GetSelection(g_tree));
    }
}