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
    in.item.pszText = (wchar_t *)name;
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
    g_tree = CreateWindowExW(0, WC_TREEVIEWW, L"", WS_CHILD | TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS | TVS_FULLROWSELECT, 0, 0, 0, 0, parent, NULL, inst, NULL);
    if (!g_tree)
        return NULL;
    SetWindowTheme(g_tree, L"DarkMode_Explorer", NULL);
    TreeView_SetBkColor(g_tree, RGB(37, 37, 38));
    TreeView_SetTextColor(g_tree, RGB(204, 204, 204));
    SendMessageW(g_tree, WM_SETFONT, (WPARAM)Ui_Font(), TRUE);
    TreeView_SetItemHeight(g_tree, 24);
    return g_tree;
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
            if (wcslen(path) < MAX_PATH - 2)
            {
                const wchar_t *name = wcsrchr(path, L'\\');
                HTREEITEM root;
                TreeView_DeleteAllItems(g_tree);
                /* drop a trailing backslash ("C:\") before building child paths */
                if (name && !name[1])
                    path[wcslen(path) - 1] = L'\0';
                name = wcsrchr(path, L'\\');
                root = AddItem(TVI_ROOT, name ? name + 1 : path, path, 1);
                if (root)
                {
                    Node *node;
                    TVITEMW tv = {0};
                    tv.mask = TVIF_PARAM;
                    tv.hItem = root;
                    TreeView_GetItem(g_tree, &tv);
                    node = (Node *)tv.lParam;
                    AddChildren(root, node->path);
                    TreeView_Expand(g_tree, root, TVE_EXPAND);
                    ok = 1;
                }
            }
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

void Tree_Notify(HWND parent, NMHDR *hdr)
{
    NMTREEVIEWW *tv = (NMTREEVIEWW *)hdr;

    if (hdr->code == TVN_DELETEITEMW)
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
        if (hit.flags & TVHT_ONITEM)
            RequestOpen(parent, hit.hItem);
    }
    else if (hdr->code == NM_RETURN)
    {
        RequestOpen(parent, TreeView_GetSelection(g_tree));
    }
}