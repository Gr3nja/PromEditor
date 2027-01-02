#define COBJMACROS
#include <windows.h>
#include <commctrl.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <stdlib.h>
#include <wchar.h>
#include "tree.h"
#include "ui.h"
#include "git.h"
#include "dialog.h"
#include "tabs.h" /* TABS_H: the header lines up with the tabs */
#include "find.h" /* WM_APP_FINDBAR: lay out again */
#include "theme.h"
#include "settings.h"

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

typedef struct
{
    int isDir;
    wchar_t path[MAX_PATH];
} Node;
/* everything one explorer needs; with the panel split there are two */
typedef struct
{
    HWND tree, head, tip;
    wchar_t folder[MAX_PATH]; /* the open folder; it has no item of its own */
    int closed, hotButton;
    int hover;      /* the mouse is over the tree or its header: show the buttons */
    int hotOpen;    /* the mouse is on the "open folder" button */
    HTREEITEM edit; /* the item whose name is being typed */
    int isNew;      /* it was just created by the menu */
    int cancel;
    wchar_t typed[MAX_PATH];
    HANDLE watch; /* signaled when names under the folder change; NULL: none */
} Pane;
static Pane g_panes[2] = {{.hotButton = -1}, {.hotButton = -1}};
static Pane *g_p = g_panes; /* the one the code works on right now */
static int g_active;        /* the one the person used last */
static int g_deleting;      /* Delete() holds an item: no rereading meanwhile */

/* the names used below, for the current pane */
#define g_tree (g_p->tree)
#define g_head (g_p->head)
#define g_tip (g_p->tip)
#define g_folder (g_p->folder)
#define g_closed (g_p->closed)
#define g_hotButton (g_p->hotButton)
#define g_near (g_p->hover)
#define g_hotOpen (g_p->hotOpen)
#define g_edit (g_p->edit)
#define g_isNew (g_p->isNew)
#define g_cancel (g_p->cancel)
#define g_typed (g_p->typed)
#define g_watch (g_p->watch)

enum
{
    BTN_NEWFILE,
    BTN_NEWDIR,
    BTN_REFRESH,
    BTN_COLLAPSE,
    BTN_COUNT,
    BTN_FOLD = BTN_COUNT /* the arrow and the folder name */
};
#define BTN_W 24

int Tree_Use(int pane)
{
    int before = (int)(g_p - g_panes);
    g_p = &g_panes[pane];
    return before;
}

int Tree_Active(void)
{
    return g_active;
}

void Tree_SetActive(int pane)
{
    g_active = pane;
    g_p = &g_panes[pane];
}

HWND Tree_Window(void)
{
    return g_tree;
}

static int PaneOf(HWND hwnd)
{
    return hwnd == g_panes[1].tree || hwnd == g_panes[1].head;
}

/* a click makes this pane the one that commands, Git and search work with */
static void Activate(HWND parent, int pane)
{
    int i;
    if (pane == g_active)
        return;
    Tree_SetActive(pane);
    for (i = 0; i < 2; i++)
        InvalidateRect(g_panes[i].head, NULL, FALSE);
    SendMessageW(parent, WM_APP_TREEACTIVE, 0, 0);
}

/* a little smaller than the rest of the interface */
static HFONT TreeFont(void)
{
    static HFONT font;
    if (!font)
    {
        LOGFONTW lf;
        GetObjectW(Ui_Font(), sizeof(lf), &lf);
        lf.lfHeight = -14;
        font = CreateFontIndirectW(&lf);
    }
    return font;
}

static HTREEITEM AddItem(HTREEITEM parent, HTREEITEM after, const wchar_t *path, int isDir)
{
    TVINSERTSTRUCTW in = {0};
    Node *node = (Node *)malloc(sizeof(Node));
    if (!node)
        return NULL;
    node->isDir = isDir;
    wcscpy_s(node->path, MAX_PATH, path);
    in.hParent = parent;
    in.hInsertAfter = after;
    in.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_CHILDREN;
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
            AddItem(parent, TVI_LAST, path, isDir);
        } while (FindNextFileW(find, &fd));
        FindClose(find);
    }
}

static void SetNear(int on)
{
    if (on != g_near)
    {
        g_near = on;
        InvalidateRect(g_head, NULL, FALSE);
    }
}

/* ask to be told when the mouse leaves this window */
static void WatchMouse(HWND hwnd)
{
    TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
    TrackMouseEvent(&track);
    SetNear(1);
}

/* moving between the tree and the header must not hide the buttons */
static void MouseLeft(void)
{
    POINT pt;
    HWND under;
    GetCursorPos(&pt);
    under = WindowFromPoint(pt);
    SetNear(under == g_tree || under == g_head);
}

/* the "open folder" button, shown while no folder is open */
static RECT OpenRect(void)
{
    RECT r, visible;
    if (GetWindowRgnBox(g_tree, &visible) == ERROR)
        GetClientRect(g_tree, &visible);
    SetRect(&r, 16, 40, visible.right - 16, 70);
    return r;
}

static void PaintEmpty(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    HGDIOBJ oldFont = SelectObject(dc, TreeFont()), oldPen, oldBrush;
    RECT all, button = OpenRect(), text;

    GetClientRect(hwnd, &all);
    SetDCBrushColor(dc, RGB(24, 26, 31));
    FillRect(dc, &all, (HBRUSH)GetStockObject(DC_BRUSH));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(145, 149, 160));
    SetRect(&text, 16, 8, button.right, 30);
    DrawTextW(dc, L"フォルダー未選択", -1, &text, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
    oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, g_hotOpen ? RGB(66, 72, 86) : RGB(52, 57, 69));
    RoundRect(dc, button.left, button.top, button.right + 1, button.bottom + 1, 8, 8);
    SetTextColor(dc, RGB(230, 230, 230));
    DrawTextW(dc, L"フォルダーを開く", -1, &button, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldFont);
    EndPaint(hwnd, &ps);
}

static void HotOpen(int hot)
{
    if (hot != g_hotOpen)
    {
        g_hotOpen = hot;
        InvalidateRect(g_tree, NULL, FALSE);
    }
}

/* the empty view, and the dark name box */
static LRESULT CALLBACK TreeBody(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data)
{
    (void)id;
    (void)data;
    if (msg == WM_MOUSEMOVE)
        WatchMouse(hwnd);
    else if (msg == WM_MOUSELEAVE)
    {
        MouseLeft();
        HotOpen(0);
    }
    if (!g_folder[0])
    {
        if (msg == WM_PAINT)
        {
            PaintEmpty(hwnd);
            return 0;
        }
        if (msg == WM_ERASEBKGND)
            return 1;
        if (msg == WM_MOUSEMOVE || msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK)
        {
            POINT pt = {(short)LOWORD(lp), (short)HIWORD(lp)};
            RECT r = OpenRect();
            int on = PtInRect(&r, pt);
            HotOpen(on);
            if (on && msg != WM_MOUSEMOVE)
                PostMessageW(GetParent(hwnd), WM_APP_OPENFOLDER, 0, 0);
            return 0;
        }
    }
    if (msg == WM_CTLCOLOREDIT)
    {
        SetTextColor((HDC)wp, RGB(230, 230, 230));
        SetBkColor((HDC)wp, RGB(35, 38, 46));
        SetDCBrushColor((HDC)wp, RGB(35, 38, 46));
        return (LRESULT)GetStockObject(DC_BRUSH);
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK TreeProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data)
{
    int before;
    LRESULT result;
    if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN)
        Activate(GetParent(hwnd), PaneOf(hwnd));
    before = Tree_Use(PaneOf(hwnd));
    result = TreeBody(hwnd, msg, wp, lp, id, data);
    Tree_Use(before);
    return result;
}

static void CreateHeader(HWND parent, HINSTANCE inst);

static void Retheme(void)
{
    SetWindowTheme(g_tree, Theme_Dark(0) ? L"DarkMode_Explorer" : L"Explorer", NULL);
    TreeView_SetBkColor(g_tree, RGB(24, 26, 31));
    TreeView_SetTextColor(g_tree, RGB(204, 204, 204));
}

void Tree_Retheme(void)
{
    int i, before = Tree_Use(0);
    for (i = 0; i < 2; i++)
    {
        Tree_Use(i);
        Retheme();
    }
    Tree_Use(before);
}

static HWND CreatePane(HWND parent, HINSTANCE inst)
{
    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_TREEVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    g_tree = CreateWindowExW(0, WC_TREEVIEWW, L"", WS_CHILD | TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS | TVS_FULLROWSELECT | TVS_NOHSCROLL | TVS_EDITLABELS, 0, 0, 0, 0, parent, NULL, inst, NULL);
    if (!g_tree)
        return NULL;
    SetWindowSubclass(g_tree, TreeProc, 1, 0);
    CreateHeader(parent, inst);
    Retheme();
    SendMessageW(g_tree, WM_SETFONT, (WPARAM)TreeFont(), TRUE);
    TreeView_SetItemHeight(g_tree, 22);
    TreeView_SetIndent(g_tree, 16);
    TreeView_SetExtendedStyle(g_tree, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    return g_tree;
}

HWND Tree_Create(HWND parent, HINSTANCE inst)
{
    Tree_Use(1);
    if (!CreatePane(parent, inst))
        return NULL;
    Tree_Use(0);
    return CreatePane(parent, inst);
}

static void Unwatch(void)
{
    if (g_watch)
        FindCloseChangeNotification(g_watch);
    g_watch = NULL;
}

static void Watch(const wchar_t *folder)
{
    wchar_t root[MAX_PATH];
    HANDLE h;
    Unwatch();
    /* "C:" alone means the current directory */
    swprintf_s(root, MAX_PATH, L"%s\\", folder);
    h = FindFirstChangeNotificationW(root, TRUE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME);
    if (h != INVALID_HANDLE_VALUE)
        g_watch = h;
}

int Tree_OpenPath(const wchar_t *folder)
{
    wchar_t path[MAX_PATH];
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

    g_edit = NULL;
    g_closed = 0;
    TreeView_DeleteAllItems(g_tree);
    wcscpy_s(g_folder, MAX_PATH, path);
    Watch(path); /* before reading, so that no change is missed */
    AddChildren(TVI_ROOT, path);
    return 1;
}

void Tree_Close(void)
{
    Unwatch();
    g_edit = NULL;
    g_closed = g_near = 0;
    g_hotButton = -1;
    TreeView_DeleteAllItems(g_tree);
    g_folder[0] = L'\0';
}

const wchar_t *Tree_Folder(void)
{
    return g_folder;
}

int Tree_Closed(void)
{
    return g_closed;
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

static Node *NodeOf(HTREEITEM item)
{
    TVITEMW tv = {0};
    tv.mask = TVIF_PARAM;
    tv.hItem = item;
    return item && TreeView_GetItem(g_tree, &tv) ? (Node *)tv.lParam : NULL;
}

static const wchar_t *NameOf(const wchar_t *path)
{
    const wchar_t *slash = wcsrchr(path, L'\\');
    return slash ? slash + 1 : path;
}

static void Failed(HWND parent, const wchar_t *text)
{
    Dialog_Box(parent, text, L"PromEditor", MB_ICONERROR);
}

static int TellTabs(HWND parent, int op, const wchar_t *path, const wchar_t *newPath)
{
    TreeFile f = {path, newPath};
    return (int)SendMessageW(parent, WM_APP_FILEOP, op, (LPARAM)&f);
}

/* NULL or TVI_ROOT = the top level */
static HTREEITEM FirstChild(HTREEITEM parent)
{
    return !parent || parent == TVI_ROOT ? TreeView_GetRoot(g_tree) : TreeView_GetChild(g_tree, parent);
}

/* folders first, then by name, like AddChildren */
static HTREEITEM InsertSorted(HTREEITEM parent, const wchar_t *path, int isDir)
{
    HTREEITEM after = TVI_FIRST, item;
    for (item = FirstChild(parent); item; item = TreeView_GetNextSibling(g_tree, item))
    {
        Node *n = NodeOf(item);
        if (n->isDir < isDir ||
            (n->isDir == isDir && CompareStringOrdinal(NameOf(n->path), -1, NameOf(path), -1, TRUE) == CSTR_GREATER_THAN))
            break;
        after = item;
    }
    return AddItem(parent, after, path, isDir);
}

/* the tree makes the name box taller than the row: hold it to the row's height */
static LRESULT CALLBACK NameBoxProc(HWND box, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref)
{
    RECT row;
    if (msg == WM_WINDOWPOSCHANGING && g_edit && TreeView_GetItemRect(g_tree, g_edit, &row, TRUE))
    {
        WINDOWPOS *pos = (WINDOWPOS *)lp;
        if (!(pos->flags & SWP_NOMOVE))
            pos->y = row.top;
        if (!(pos->flags & SWP_NOSIZE))
            pos->cy = row.bottom - row.top;
    }
    else if (msg == WM_NCDESTROY)
        RemoveWindowSubclass(box, NameBoxProc, id);
    return DefSubclassProc(box, msg, wp, lp);
}

static void EditName(HTREEITEM item, int isNew)
{
    g_edit = item;
    g_isNew = isNew;
    SetFocus(g_tree);
    TreeView_SelectItem(g_tree, item);
    TreeView_EnsureVisible(g_tree, item);
    if (!TreeView_EditLabel(g_tree, item))
        g_edit = NULL;
}

/* create with a free default name, then let the user type the real one */
static void Create(HWND parent, HTREEITEM dir, int isDir)
{
    Node *node = NodeOf(dir);
    const wchar_t *folder = node ? node->path : g_folder; /* no item = top level */
    wchar_t path[MAX_PATH];
    HTREEITEM item;
    int i, ok;

    if (g_closed)
    {
        g_closed = 0;
        SendMessageW(parent, WM_APP_FINDBAR, 0, 0);
    }
    if (dir)
    {
        if (!TreeView_GetChild(g_tree, dir))
            AddChildren(dir, folder);
        TreeView_Expand(g_tree, dir, TVE_EXPAND);
    }
    for (i = 1; i < 100; i++)
    {
        const wchar_t *base = isDir ? L"新しいフォルダー" : L"新しいファイル";
        int n = i == 1 ? _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\%s", folder, base)
                       : _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\%s %d", folder, base, i);
        if (n < 0)
            break;
        if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES)
            continue;
        if (isDir)
            ok = CreateDirectoryW(path, NULL);
        else
        {
            HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
            ok = f != INVALID_HANDLE_VALUE;
            if (ok)
                CloseHandle(f);
        }
        if (!ok)
            break;
        item = InsertSorted(dir ? dir : TVI_ROOT, path, isDir);
        if (item)
            EditName(item, 1);
        return;
    }
    Failed(parent, L"作成できませんでした。");
}

static void Delete(HWND parent, HTREEITEM item)
{
    Node *node = NodeOf(item);
    wchar_t path[MAX_PATH], from[MAX_PATH + 1] = {0}, text[MAX_PATH + 160];
    SHFILEOPSTRUCTW op = {0};
    int flags;

    wcscpy_s(path, MAX_PATH, node->path);
    flags = TellTabs(parent, FILEOP_QUERY, path, NULL);
    if (flags & FILE_RUNNING)
    {
        Failed(parent, L"実行中は削除できません。先に停止してください。");
        return;
    }
    swprintf_s(text, ARRAYSIZE(text), L"「%s」をごみ箱に移動しますか?%s", NameOf(path),
               flags & FILE_MODIFIED ? L"\n\n未保存の変更があるタブは、閉じずに残します。" : L"");
    if (Dialog_Box(parent, text, L"PromEditor", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK)
        return;
    wcscpy_s(from, MAX_PATH, path); /* the list ends with two zeros */
    op.hwnd = parent;
    op.wFunc = FO_DELETE;
    op.pFrom = from;
    /* still warns if the file cannot go to the recycle bin */
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING;
    g_deleting++;
    flags = SHFileOperationW(&op);
    g_deleting--;
    if (flags || op.fAnyOperationsAborted || GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES)
        return; /* Windows has already shown why */
    TreeView_DeleteItem(g_tree, item);
    TellTabs(parent, FILEOP_DELETED, path, NULL);
}

static void CopyText(HWND parent, const wchar_t *text)
{
    size_t bytes = (wcslen(text) + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    void *p = mem ? GlobalLock(mem) : NULL;
    if (!p)
        return;
    memcpy(p, text, bytes);
    GlobalUnlock(mem);
    if (OpenClipboard(parent))
    {
        EmptyClipboard();
        if (SetClipboardData(CF_UNICODETEXT, mem))
            mem = NULL; /* the clipboard owns it now */
        CloseClipboard();
    }
    if (mem)
        GlobalFree(mem);
}

static void Reveal(const wchar_t *path)
{
    wchar_t args[MAX_PATH + 16];
    swprintf_s(args, ARRAYSIZE(args), L"/select,\"%s\"", path);
    ShellExecuteW(NULL, L"open", L"explorer.exe", args, NULL, SW_SHOWNORMAL);
}

/* read the disk again, keeping what is expanded and selected */
static void Refresh(HTREEITEM parent, const wchar_t *dir)
{
    wchar_t path[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HTREEITEM item, next;
    HANDLE find;

    for (item = FirstChild(parent); item; item = next)
    {
        Node *n = NodeOf(item);
        DWORD attr = GetFileAttributesW(n->path);
        next = TreeView_GetNextSibling(g_tree, item);
        if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY) != !n->isDir)
            TreeView_DeleteItem(g_tree, item);
        else if (n->isDir && (TreeView_GetItemState(g_tree, item, TVIS_EXPANDED) & TVIS_EXPANDED))
            Refresh(item, n->path);
    }
    if (_snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\*", dir) < 0)
        return;
    find = FindFirstFileW(path, &fd);
    if (find == INVALID_HANDLE_VALUE)
        return;
    do
    {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..") ||
            _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\%s", dir, fd.cFileName) < 0)
            continue;
        for (item = FirstChild(parent); item; item = TreeView_GetNextSibling(g_tree, item))
            if (!_wcsicmp(NodeOf(item)->path, path))
                break;
        if (!item)
            InsertSorted(parent, path, (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0);
    } while (FindNextFileW(find, &fd));
    FindClose(find);
}

void Tree_Sync(HWND parent)
{
    GUITHREADINFO gui = {sizeof(gui)};
    int i, before;

    /* not during a dialog, a menu or a drag: they may hold on to an item */
    if (g_deleting || !IsWindowEnabled(parent) || GetCapture() ||
        (GetGUIThreadInfo(GetCurrentThreadId(), &gui) && (gui.flags & GUI_INMENUMODE)))
        return;
    before = Tree_Use(0);
    for (i = 0; i < 2; i++)
    {
        Tree_Use(i);
        /* while a name is typed the change stays pending */
        if (!g_watch || g_edit || WaitForSingleObject(g_watch, 0) != WAIT_OBJECT_0)
            continue;
        if (!FindNextChangeNotification(g_watch))
            Unwatch();
        Refresh(TVI_ROOT, g_folder);
        InvalidateRect(g_tree, NULL, FALSE);
    }
    Tree_Use(before);
}

int Tree_DropTarget(int pane, POINT screen, wchar_t *dir)
{
    int before = Tree_Use(pane), result = 0;
    /* no highlight stays behind in the other explorer */
    if (g_panes[!pane].tree && TreeView_GetDropHilight(g_panes[!pane].tree))
        TreeView_SelectDropTarget(g_panes[!pane].tree, NULL);
    if (g_folder[0])
    {
        HTREEITEM item = NULL;
        Node *node;
        if (IsWindowVisible(g_tree) && WindowFromPoint(screen) == g_tree)
        {
            TVHITTESTINFO hit = {0};
            hit.pt = screen;
            ScreenToClient(g_tree, &hit.pt);
            item = TreeView_HitTest(g_tree, &hit);
        }
        node = NodeOf(item);
        if (node && !node->isDir) /* a file stands for its folder */
        {
            item = TreeView_GetParent(g_tree, item);
            node = NodeOf(item);
        }
        wcscpy_s(dir, MAX_PATH, node ? node->path : g_folder);
        if (TreeView_GetDropHilight(g_tree) != item)
            TreeView_SelectDropTarget(g_tree, item);
        result = item ? 2 : 1;
    }
    Tree_Use(before);
    return result;
}

void Tree_DropEnd(void)
{
    int i;
    for (i = 0; i < 2; i++)
        if (g_panes[i].tree && TreeView_GetDropHilight(g_panes[i].tree))
            TreeView_SelectDropTarget(g_panes[i].tree, NULL);
}

static int SameFile(const wchar_t *a, const wchar_t *b)
{
    BY_HANDLE_FILE_INFORMATION info[2];
    const wchar_t *path[2] = {a, b};
    int i;
    for (i = 0; i < 2; i++)
    {
        HANDLE h = CreateFileW(path[i], 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                               OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        int ok;
        if (h == INVALID_HANDLE_VALUE)
            return 0;
        ok = GetFileInformationByHandle(h, &info[i]);
        CloseHandle(h);
        if (!ok)
            return 0;
    }
    return info[0].dwVolumeSerialNumber == info[1].dwVolumeSerialNumber &&
           info[0].nFileIndexHigh == info[1].nFileIndexHigh && info[0].nFileIndexLow == info[1].nFileIndexLow;
}

/* 1 if path is folder itself or somewhere inside it */
static int Within(const wchar_t *path, const wchar_t *folder)
{
    size_t len = wcslen(folder);
    return !_wcsnicmp(path, folder, len) && (!path[len] || path[len] == L'\\');
}

enum
{
    PUT_OK,
    PUT_FAILED,
    PUT_CANCELLED
};

static int ShellOp(HWND parent, UINT func, const wchar_t *source, const wchar_t *dest, FILEOP_FLAGS flags)
{
    wchar_t from[MAX_PATH + 1] = {0}, to[MAX_PATH + 1] = {0}; /* lists end with two zeros */
    SHFILEOPSTRUCTW op = {0};
    int result;

    wcscpy_s(from, MAX_PATH, source);
    if (dest)
        wcscpy_s(to, MAX_PATH, dest);
    op.hwnd = parent;
    op.wFunc = func;
    op.pFrom = from;
    op.pTo = dest ? to : NULL;
    op.fFlags = flags;
    result = SHFileOperationW(&op);
    return op.fAnyOperationsAborted ? PUT_CANCELLED : result ? PUT_FAILED : PUT_OK;
}

/* copies "from" to the path "to". Two folders are merged; a file that is replaced
   goes to the recycle bin first */
static int Put(HWND parent, const wchar_t *from, const wchar_t *to)
{
    DWORD a = GetFileAttributesW(from), b = GetFileAttributesW(to);
    int result = PUT_OK;

    if (a == INVALID_FILE_ATTRIBUTES)
        return PUT_FAILED;
    if (b != INVALID_FILE_ATTRIBUTES)
    {
        if (SameFile(from, to))
            return PUT_OK; /* dropped where it already is */
        if (a & b & FILE_ATTRIBUTE_DIRECTORY)
        {
            wchar_t source[MAX_PATH], dest[MAX_PATH];
            WIN32_FIND_DATAW fd;
            HANDLE find;

            /* never follow a link to somewhere else */
            if (((a | b) & FILE_ATTRIBUTE_REPARSE_POINT) ||
                _snwprintf_s(source, MAX_PATH, _TRUNCATE, L"%s\\*", from) < 0 ||
                (find = FindFirstFileW(source, &fd)) == INVALID_HANDLE_VALUE)
                return PUT_FAILED;
            do
            {
                int one;
                if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L".."))
                    continue;
                if (_snwprintf_s(source, MAX_PATH, _TRUNCATE, L"%s\\%s", from, fd.cFileName) < 0 ||
                    _snwprintf_s(dest, MAX_PATH, _TRUNCATE, L"%s\\%s", to, fd.cFileName) < 0)
                    one = PUT_FAILED;
                else
                    one = Put(parent, source, dest);
                if (one != PUT_OK)
                    result = one;
            } while (result != PUT_CANCELLED && FindNextFileW(find, &fd));
            FindClose(find);
            return result;
        }
        /* removing "to" must not take the source with it */
        if (Within(from, to))
            return PUT_FAILED;
        result = ShellOp(parent, FO_DELETE, to, NULL,
                               FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING);
        if (result != PUT_OK)
            return result;
    }
    return ShellOp(parent, FO_COPY, from, to, FOF_ALLOWUNDO | FOF_NOCONFIRMMKDIR);
}

/* 1 = replace it */
static int AskOverwrite(HWND parent, const wchar_t *name, int isDir)
{
    wchar_t text[MAX_PATH + 240];
    int never;

    if (!Settings_Get()->confirmOverwrite)
        return 1;
    swprintf_s(text, ARRAYSIZE(text), L"「%s」は既にあります。上書きしますか?\n\n%s", name,
               isDir ? L"フォルダーの中の同じ名前のファイルを置き換えます。他のファイルは残ります。置き換える前のファイルはごみ箱に移動します。"
                     : L"置き換える前のファイルはごみ箱に移動します。");
    if (Dialog_Check(parent, text, L"PromEditor", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2,
                     L"上書き", L"今後このメッセージを表示しない", &never) != IDOK)
        return 0;
    if (never)
        Settings_StopOverwriteConfirm();
    return 1;
}

void Tree_Import(HWND parent, int pane, const wchar_t *dir, wchar_t (*paths)[MAX_PATH], int count)
{
    int i, failed = 0, inside = 0, before;
    HTREEITEM item;

    for (i = 0; i < count; i++)
    {
        wchar_t from[MAX_PATH], to[MAX_PATH];
        DWORD attr = GetFileAttributesW(paths[i]);
        int isDir = attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
        int result;

        wcscpy_s(from, MAX_PATH, paths[i]);
        /* a folder into itself would never end */
        if (isDir && Within(dir, from))
        {
            inside = 1;
            continue;
        }
        if (attr == INVALID_FILE_ATTRIBUTES || !*NameOf(from) ||
            _snwprintf_s(to, MAX_PATH, _TRUNCATE, L"%s\\%s", dir, NameOf(from)) < 0)
        {
            failed = 1;
            continue;
        }
        if (GetFileAttributesW(to) != INVALID_FILE_ATTRIBUTES &&
            (SameFile(from, to) || !AskOverwrite(parent, NameOf(from), isDir)))
            continue;
        result = Put(parent, from, to);
        if (result == PUT_CANCELLED)
            break;
        if (result == PUT_FAILED)
            failed = 1;
    }

    before = Tree_Use(pane);
    if (g_folder[0])
    {
        Refresh(TVI_ROOT, g_folder);
        /* open the folder that received the files */
        for (item = TreeView_GetRoot(g_tree); item;)
        {
            Node *n = NodeOf(item);
            size_t len = wcslen(n->path);
            if (n->isDir && !_wcsnicmp(dir, n->path, len) && (!dir[len] || dir[len] == L'\\'))
            {
                if (!TreeView_GetChild(g_tree, item))
                    AddChildren(item, n->path);
                TreeView_Expand(g_tree, item, TVE_EXPAND);
                item = dir[len] ? TreeView_GetChild(g_tree, item) : NULL;
            }
            else
                item = TreeView_GetNextSibling(g_tree, item);
        }
        InvalidateRect(g_tree, NULL, FALSE);
    }
    Tree_Use(before);

    if (inside)
        Failed(parent, L"フォルダーを、そのフォルダー自身の中にはコピーできません。");
    else if (failed)
        Failed(parent, L"コピーできないものがありました。");
}

/* where the header buttons create: the selected folder, or the selected file's folder */
static HTREEITEM TargetDir(void)
{
    HTREEITEM item = TreeView_GetSelection(g_tree);
    Node *n = NodeOf(item);
    return n && !n->isDir ? TreeView_GetParent(g_tree, item) : item;
}

void Tree_Button(HWND parent, int button)
{
    HTREEITEM item;
    if (!g_folder[0])
        return;
    switch (button)
    {
    case BTN_NEWFILE:
    case BTN_NEWDIR:
        Create(parent, TargetDir(), button == BTN_NEWDIR);
        break;
    case BTN_REFRESH:
        Refresh(TVI_ROOT, g_folder);
        InvalidateRect(g_tree, NULL, FALSE);
        break;
    case BTN_COLLAPSE:
        for (item = TreeView_GetRoot(g_tree); item; item = TreeView_GetNextSibling(g_tree, item))
            TreeView_Expand(g_tree, item, TVE_COLLAPSE | TVE_COLLAPSERESET);
        break;
    case BTN_FOLD:
        g_closed = !g_closed;
        InvalidateRect(g_head, NULL, FALSE);
        SendMessageW(parent, WM_APP_FINDBAR, 0, 0);
        break;
    }
}

static RECT ButtonRect(int i, int width)
{
    RECT r;
    int x = width - 4 - (BTN_COUNT - i) * BTN_W;
    SetRect(&r, x, TABS_H, x + BTN_W, TREE_HEAD_H); /* on the folder row */
    return r;
}

static int ButtonAt(HWND hwnd, LPARAM lp)
{
    POINT pt = {(short)LOWORD(lp), (short)HIWORD(lp)};
    RECT c;
    int i;
    GetClientRect(hwnd, &c);
    if (!g_folder[0] || pt.y < TABS_H)
        return -1; /* just a title */
    for (i = 0; i < BTN_COUNT; i++)
    {
        RECT r = ButtonRect(i, c.right);
        if (PtInRect(&r, pt))
            return i;
    }
    return pt.x < ButtonRect(0, c.right).left ? BTN_FOLD : -1;
}

static void Line(HDC dc, int x1, int y1, int x2, int y2)
{
    MoveToEx(dc, x1, y1, NULL);
    LineTo(dc, x2, y2);
}

/* 16x16 line icons with their top left corner at x, y */
static void Icon(HDC dc, int i, int x, int y)
{
    if (i == BTN_NEWFILE)
    {
        /* page with a folded corner, then a plus */
        POINT page[] = {{x + 7, y + 14}, {x + 3, y + 14}, {x + 3, y + 1}, {x + 9, y + 1}, {x + 13, y + 5}, {x + 13, y + 8}};
        Polyline(dc, page, ARRAYSIZE(page));
        Line(dc, x + 9, y + 1, x + 9, y + 6);
        Line(dc, x + 9, y + 5, x + 13, y + 5);
    }
    else if (i == BTN_NEWDIR)
    {
        POINT folder[] = {{x + 7, y + 13}, {x + 1, y + 13}, {x + 1, y + 2}, {x + 6, y + 2}, {x + 8, y + 4}, {x + 14, y + 4}, {x + 14, y + 8}};
        Polyline(dc, folder, ARRAYSIZE(folder));
        Line(dc, x + 1, y + 6, x + 6, y + 6);
        Line(dc, x + 6, y + 6, x + 9, y + 3);
    }
    if (i == BTN_NEWFILE || i == BTN_NEWDIR)
    {
        Line(dc, x + 9, y + 12, x + 16, y + 12);
        Line(dc, x + 12, y + 9, x + 12, y + 16);
    }
    else if (i == BTN_COLLAPSE)
    {
        POINT back[] = {{x + 5, y + 4}, {x + 5, y + 2}, {x + 14, y + 2}, {x + 14, y + 11}, {x + 12, y + 11}};
        Polyline(dc, back, ARRAYSIZE(back));
        Rectangle(dc, x + 2, y + 5, x + 12, y + 15);
        Line(dc, x + 4, y + 10, x + 10, y + 10);
    }
}

static void PaintHeader(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC screen = BeginPaint(hwnd, &ps), dc = CreateCompatibleDC(screen);
    HBITMAP bmp;
    HGDIOBJ oldBmp, oldFont, oldPen, oldBrush;
    HFONT bold, icons;
    LOGFONTW lf;
    RECT c, r;
    int i;

    GetClientRect(hwnd, &c);
    bmp = CreateCompatibleBitmap(screen, c.right, c.bottom);
    oldBmp = SelectObject(dc, bmp);
    GetObjectW(TreeFont(), sizeof(lf), &lf);
    lf.lfWeight = FW_BOLD;
    bold = CreateFontIndirectW(&lf);
    icons = CreateFontW(-12, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                        0, 0, CLEARTYPE_QUALITY, 0, L"Segoe MDL2 Assets");
    SetDCBrushColor(dc, RGB(24, 26, 31));
    FillRect(dc, &c, (HBRUSH)GetStockObject(DC_BRUSH));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(204, 204, 204));

    oldFont = SelectObject(dc, TreeFont());
    SetTextColor(dc, RGB(170, 175, 186));
    SetRect(&r, 16, 0, c.right - 6, TABS_H);
    DrawTextW(dc, L"エクスプローラー", -1, &r, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SetTextColor(dc, RGB(204, 204, 204));

    SelectObject(dc, icons);
    SetRect(&r, 0, TABS_H, 16, c.bottom); /* the column of the arrows below */
    if (g_folder[0])
        DrawTextW(dc, g_closed ? L"\xE76C" : L"\xE70D", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, bold);
    SetRect(&r, 18, TABS_H, g_near ? ButtonRect(0, c.right).left - 4 : c.right - 6, c.bottom);
    if (g_folder[0] && r.right > r.left)
        DrawTextW(dc, NameOf(g_folder), -1, &r, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

    oldPen = SelectObject(dc, GetStockObject(DC_PEN));
    oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    SetDCPenColor(dc, RGB(204, 204, 204));
    SelectObject(dc, icons);
    for (i = 0; g_near && g_folder[0] && i < BTN_COUNT; i++)
    {
        r = ButtonRect(i, c.right);
        if (i == g_hotButton)
        {
            SetDCBrushColor(dc, RGB(52, 57, 69));
            FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
        }
        if (i == BTN_REFRESH)
            DrawTextW(dc, L"\xE72C", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        else
            Icon(dc, i, r.left + 4, r.top + 4);
    }
    BitBlt(screen, 0, 0, c.right, c.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBmp);
    DeleteObject(bold);
    DeleteObject(icons);
    DeleteObject(bmp);
    DeleteDC(dc);
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK HeadBody(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_PAINT:
        PaintHeader(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE:
    {
        int hot = ButtonAt(hwnd, lp);
        WatchMouse(hwnd);
        if (hot != g_hotButton)
        {
            g_hotButton = hot;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        g_hotButton = -1;
        MouseLeft();
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
    {
        int button = ButtonAt(hwnd, lp);
        if (button < 0)
            return 0;
        /* finishes a name being typed, which is applied before the button */
        SetFocus(g_tree);
        PostMessageW(GetParent(hwnd), WM_APP_TREEBUTTON, button, 0);
        return 0;
    }
    case WM_RBUTTONUP:
        /* the menu of the open folder itself */
        SetFocus(g_tree);
        PostMessageW(GetParent(hwnd), WM_APP_TREEMENU, 0, 0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK HeadProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    int before;
    LRESULT result;
    if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN)
        Activate(GetParent(hwnd), PaneOf(hwnd));
    before = Tree_Use(PaneOf(hwnd));
    result = HeadBody(hwnd, msg, wp, lp);
    Tree_Use(before);
    return result;
}

static void CreateHeader(HWND parent, HINSTANCE inst)
{
    static const wchar_t *tips[BTN_COUNT] = {L"新しいファイル", L"新しいフォルダー", L"最新の状態に更新", L"すべて折りたたむ"};
    WNDCLASSW wc = {0};
    int i;

    wc.lpfnWndProc = HeadProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"PromEditorTreeHeader";
    RegisterClassW(&wc);
    g_head = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD, 0, 0, 0, 0, parent, NULL, inst, NULL);
    g_tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL, WS_POPUP | TTS_ALWAYSTIP,
                            0, 0, 0, 0, g_head, NULL, inst, NULL);
    SetWindowTheme(g_tip, L"DarkMode_Explorer", NULL);
    for (i = 0; i < BTN_COUNT; i++)
    {
        TTTOOLINFOW tool = {0};
        tool.cbSize = sizeof(tool);
        tool.uFlags = TTF_SUBCLASS;
        tool.hwnd = g_head;
        tool.uId = i;
        tool.lpszText = (wchar_t *)tips[i];
        SendMessageW(g_tip, TTM_ADDTOOLW, 0, (LPARAM)&tool);
    }
}

void Tree_MoveHeader(int show, int x, int y, int width)
{
    int i;
    ShowWindow(g_head, show ? SW_SHOW : SW_HIDE);
    if (!show)
        return;
    MoveWindow(g_head, x, y, width, TREE_HEAD_H, TRUE);
    SendMessageW(g_tip, TTM_ACTIVATE, g_folder[0] != 0, 0); /* no buttons without a folder */
    for (i = 0; i < BTN_COUNT; i++)
    {
        TTTOOLINFOW tool = {0};
        tool.cbSize = sizeof(tool);
        tool.hwnd = g_head;
        tool.uId = i;
        tool.rect = ButtonRect(i, width);
        SendMessageW(g_tip, TTM_NEWTOOLRECTW, 0, (LPARAM)&tool);
    }
    InvalidateRect(g_head, NULL, FALSE);
}

/* appends "/path" to the open folder's .gitignore, creating the file if there is none */
static void AddToGitignore(HWND parent, const wchar_t *path, int isDir)
{
    wchar_t file[MAX_PATH];
    char name[MAX_PATH * 3], line[MAX_PATH * 6], *old, *p, *end;
    const char *c;
    HANDLE h;
    DWORD size, done = 0;
    size_t n = 0, len;
    int found = 0, ok = 1;

    if (_snwprintf_s(file, MAX_PATH, _TRUNCATE, L"%s\\.gitignore", g_folder) < 0 ||
        !WideCharToMultiByte(CP_UTF8, 0, path + wcslen(g_folder) + 1, -1, name, sizeof(name), NULL, NULL))
    {
        Failed(parent, L"パスが長すぎるため、.gitignore に追加できません。");
        return;
    }
    /* from this folder only; [ and ] would otherwise be a pattern */
    line[n++] = '/';
    for (c = name; *c; c++)
    {
        if (*c == '[' || *c == ']')
            line[n++] = '\\';
        line[n++] = *c == '\\' ? '/' : *c;
    }
    if (isDir)
        line[n++] = '/';
    line[n] = 0;

    h = CreateFileW(file, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
    {
        Failed(parent, L".gitignore を開けません。");
        return;
    }
    size = GetFileSize(h, NULL);
    old = size < 4 * 1024 * 1024 ? (char *)malloc(size + 1) : NULL;
    if (!old || !ReadFile(h, old, size, &done, NULL) || done != size)
        ok = 0;
    else
    {
        old[size] = 0;
        /* already listed? */
        p = old;
        if (!strncmp(p, "\xEF\xBB\xBF", 3))
            p += 3;
        for (; *p && !found; p = *end ? end + 1 : end)
        {
            end = p + strcspn(p, "\n");
            len = end - p;
            if (len && p[len - 1] == '\r')
                len--;
            found = len == n && !memcmp(p, line, n);
        }
        if (!found)
        {
            const char *eol = strstr(old, "\r\n") ? "\r\n" : "\n";
            SetFilePointer(h, 0, NULL, FILE_END);
            if (size && old[size - 1] != '\n')
                ok = WriteFile(h, eol, (DWORD)strlen(eol), &done, NULL);
            ok = ok && WriteFile(h, line, (DWORD)n, &done, NULL) && WriteFile(h, eol, (DWORD)strlen(eol), &done, NULL);
        }
    }
    free(old);
    CloseHandle(h);
    if (!ok)
    {
        Failed(parent, L".gitignore に書き込めませんでした。");
        return;
    }
    Refresh(TVI_ROOT, g_folder); /* shows a new .gitignore */
    InvalidateRect(g_tree, NULL, FALSE);
    Git_Refresh(g_folder);
}

void Tree_ShowMenu(HWND parent, LPARAM lp)
{
    enum
    {
        M_OPEN = 1,
        M_BROWSE,
        M_NEWFILE,
        M_NEWDIR,
        M_REVEAL,
        M_COPY,
        M_COPYREL,
        M_RENAME,
        M_DELETE,
        M_IGNORE,
        M_CLOSE
    };
    HTREEITEM item = (HTREEITEM)lp;
    Node *node = NodeOf(item); /* NULL: the header or empty space */
    HMENU menu;
    POINT pt;
    int id;

    if ((item && !node) || !g_folder[0])
        return;
    menu = CreatePopupMenu();
    if (!node || node->isDir)
    {
        AppendMenuW(menu, MF_STRING, M_NEWFILE, L"新しいファイル...");
        AppendMenuW(menu, MF_STRING, M_NEWDIR, L"新しいフォルダー...");
    }
    else
    {
        const wchar_t *ext = wcsrchr(node->path, L'.');
        AppendMenuW(menu, MF_STRING, M_OPEN, L"開く");
        if (ext && (!_wcsicmp(ext, L".html") || !_wcsicmp(ext, L".htm")))
            AppendMenuW(menu, MF_STRING, M_BROWSE, L"ブラウザタブで実行");
    }
    AppendMenuW(menu, MF_STRING, M_REVEAL, L"エクスプローラーで表示");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, M_COPY, L"パスのコピー");
    if (node)
    {
        AppendMenuW(menu, MF_STRING, M_COPYREL, L"相対パスのコピー");
        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(menu, MF_STRING, M_RENAME, L"名前の変更...");
        AppendMenuW(menu, MF_STRING, M_DELETE, L"削除");
        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(menu, MF_STRING, M_IGNORE, L".gitignore に追加");
    }
    else
    {
        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(menu, MF_STRING, M_CLOSE, L"フォルダーを閉じる");
    }

    TreeView_SelectItem(g_tree, item);
    GetCursorPos(&pt);
    id = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, parent, NULL);
    DestroyMenu(menu);

    switch (id)
    {
    case M_OPEN:
        RequestOpen(parent, item);
        break;
    case M_BROWSE:
    {
        wchar_t *path = _wcsdup(node->path);
        if (path && !PostMessageW(parent, WM_APP_TREEBROWSE, 0, (LPARAM)path))
            free(path);
        break;
    }
    case M_NEWFILE:
    case M_NEWDIR:
        Create(parent, item, id == M_NEWDIR);
        break;
    case M_REVEAL:
        Reveal(node ? node->path : g_folder);
        break;
    case M_COPY:
        CopyText(parent, node ? node->path : g_folder);
        break;
    case M_COPYREL:
        CopyText(parent, node->path + wcslen(g_folder) + 1);
        break;
    case M_RENAME:
        EditName(item, 0);
        break;
    case M_DELETE:
        Delete(parent, item);
        break;
    case M_IGNORE:
        AddToGitignore(parent, node->path, node->isDir);
        break;
    case M_CLOSE:
        SendMessageW(parent, WM_APP_CLOSEFOLDER, 0, 0);
        break;
    }
}

static int GoodName(const wchar_t *name)
{
    size_t n = wcslen(name);
    return n && !wcspbrk(name, L"\\/:*?\"<>|") && name[n - 1] != L'.' && name[n - 1] != L' ';
}

void Tree_NameDone(HWND parent)
{
    HTREEITEM item = g_edit, up;
    Node *node = NodeOf(item);
    wchar_t old[MAX_PATH], path[MAX_PATH];
    int isDir, isNew = g_isNew, expanded, flags;
    size_t dirLen;

    g_edit = NULL;
    if (!node)
        return;
    wcscpy_s(old, MAX_PATH, node->path);
    isDir = node->isDir;
    if (g_cancel)
    {
        /* a new item that was never named is taken back */
        if (isNew && (isDir ? RemoveDirectoryW(old) : DeleteFileW(old)))
            TreeView_DeleteItem(g_tree, item);
        return;
    }
    dirLen = NameOf(old) - old;
    if (wcscmp(g_typed, NameOf(old)))
    {
        if (!GoodName(g_typed) || dirLen + wcslen(g_typed) >= MAX_PATH)
        {
            Failed(parent, L"この名前は使えません。");
            return;
        }
        wcsncpy_s(path, MAX_PATH, old, dirLen);
        wcscat_s(path, MAX_PATH, g_typed);
        flags = TellTabs(parent, FILEOP_QUERY, old, isDir ? NULL : path);
        if (flags & (FILE_RUNNING | FILE_KIND))
        {
            Failed(parent, flags & FILE_RUNNING ? L"実行中は名前を変更できません。先に停止してください。"
                                                : L"画像とそれ以外を入れ替える変更は、タブを閉じてから行ってください。");
            return;
        }
        /* never overwrites: fails if the name is taken */
        if (!MoveFileW(old, path))
        {
            Failed(parent, L"名前を変更できません。同じ名前があるか、使用中の可能性があります。");
            return;
        }
        expanded = (TreeView_GetItemState(g_tree, item, TVIS_EXPANDED) & TVIS_EXPANDED) != 0;
        up = TreeView_GetParent(g_tree, item);
        TreeView_DeleteItem(g_tree, item);
        item = InsertSorted(up, path, isDir);
        if (item)
        {
            TreeView_SelectItem(g_tree, item);
            if (expanded)
            {
                AddChildren(item, path);
                TreeView_Expand(g_tree, item, TVE_EXPAND);
            }
        }
        TellTabs(parent, FILEOP_RENAMED, old, path);
    }
    if (isNew && !isDir && item)
        RequestOpen(parent, item);
}

int Tree_Editing(const MSG *msg)
{
    int i;
    for (i = 0; i < 2; i++)
        if (g_panes[i].tree && msg->hwnd && msg->hwnd == TreeView_GetEditControl(g_panes[i].tree))
            return 1;
    return 0;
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
    room = visible.right - (level + 1) * (int)TreeView_GetIndent(g_tree) - 28; /* M or U */
    if (room < 0)
        room = 0;

    len = (int)wcslen(item->pszText);
    dc = GetDC(g_tree);
    old = SelectObject(dc, TreeFont());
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

/* one vertical line under the arrow of every folder above the item */
static void DrawGuides(const NMCUSTOMDRAW *cd)
{
    HTREEITEM item = (HTREEITEM)cd->dwItemSpec, up = item;
    RECT label;
    HGDIOBJ old;
    int indent = (int)TreeView_GetIndent(g_tree), i;

    /* the selection and hover boxes cover the lines */
    if ((cd->uItemState & (CDIS_HOT | CDIS_SELECTED | CDIS_DROPHILITED)) ||
        (TreeView_GetItemState(g_tree, item, TVIS_SELECTED | TVIS_DROPHILITED) & (TVIS_SELECTED | TVIS_DROPHILITED)))
        return;
    if (!TreeView_GetItemRect(g_tree, item, &label, TRUE))
        return;
    old = SelectObject(cd->hdc, GetStockObject(DC_PEN));
    SetDCPenColor(cd->hdc, RGB(52, 57, 69));
    for (i = 1; (up = TreeView_GetParent(g_tree, up)) != NULL; i++)
    {
        int x = label.left - (i + 1) * indent + 8;
        Line(cd->hdc, x, cd->rc.top, x, cd->rc.bottom);
    }
    SelectObject(cd->hdc, old);
}

/* files only: the mark takes the column where a folder has its arrow */
static void DrawItemIcon(const NMCUSTOMDRAW *cd)
{
    const Node *node = (const Node *)cd->lItemlParam;
    RECT r;
    int saved, selected;

    if (!node || node->isDir || !TreeView_GetItemRect(g_tree, (HTREEITEM)cd->dwItemSpec, &r, TRUE))
        return;
    selected = (TreeView_GetItemState(g_tree, (HTREEITEM)cd->dwItemSpec, TVIS_SELECTED) & TVIS_SELECTED) != 0;
    r.right = r.left;
    r.left -= (int)TreeView_GetIndent(g_tree);
    saved = SaveDC(cd->hdc);
    SetBkMode(cd->hdc, TRANSPARENT);
    SetTextColor(cd->hdc, selected ? RGB(255, 255, 255) : RGB(145, 149, 160));
    Tabs_FileIcon(cd->hdc, node->path, &r);
    RestoreDC(cd->hdc, saved);
}

static int ItemState(const NMCUSTOMDRAW *cd)
{
    const Node *node = (const Node *)cd->lItemlParam;
    if (!node)
        return GIT_CLEAN;
    return node->isDir ? Git_FolderState(node->path) : Git_State(node->path);
}

/* files only: M or U at the right end of the row; a folder just has the color */
static void DrawGitMark(const NMCUSTOMDRAW *cd)
{
    const Node *node = (const Node *)cd->lItemlParam;
    int state = ItemState(cd), saved;
    RECT r = cd->rc, visible;

    if (!state || node->isDir || GetWindowRgnBox(g_tree, &visible) == ERROR)
        return;
    r.right = visible.right - 8;
    r.left = r.right - 14;
    saved = SaveDC(cd->hdc);
    SetBkMode(cd->hdc, TRANSPARENT);
    SetTextColor(cd->hdc, Git_Color(state));
    SelectObject(cd->hdc, TreeFont());
    DrawTextW(cd->hdc, Git_Letter(state), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    RestoreDC(cd->hdc, saved);
}

static LRESULT Notify(HWND parent, NMHDR *hdr)
{
    NMTREEVIEWW *tv = (NMTREEVIEWW *)hdr;

    if (hdr->code == NM_CUSTOMDRAW)
    {
        NMCUSTOMDRAW *cd = (NMCUSTOMDRAW *)hdr;
        if (cd->dwDrawStage == CDDS_PREPAINT)
            return CDRF_NOTIFYITEMDRAW;
        if (cd->dwDrawStage == CDDS_ITEMPREPAINT)
        {
            int state = ItemState(cd);
            if (state)
                ((NMTVCUSTOMDRAW *)cd)->clrText = Git_Color(state);
            return CDRF_NOTIFYPOSTPAINT; /* drawn as usual, then the icon and lines */
        }
        if (cd->dwDrawStage == CDDS_ITEMPOSTPAINT)
        {
            DrawItemIcon(cd);
            DrawGuides(cd);
            DrawGitMark(cd);
        }
        return CDRF_DODEFAULT;
    }
    else if (hdr->code == TVN_GETDISPINFOW)
    {
        TVITEMW *item = &((NMTVDISPINFOW *)hdr)->item;
        if (item->mask & TVIF_TEXT)
            FitName(item);
    }
    else if (hdr->code == TVN_DELETEITEMW)
    {
        if (tv->itemOld.hItem == g_edit)
            g_edit = NULL; /* gone before its name was applied */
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
        else if (!hit.hItem)
            TreeView_SelectItem(g_tree, NULL); /* then new files go to the top */
    }
    else if (hdr->code == NM_RETURN)
    {
        RequestOpen(parent, TreeView_GetSelection(g_tree));
    }
    else if (hdr->code == NM_RCLICK)
    {
        TVHITTESTINFO hit = {0};
        GetCursorPos(&hit.pt);
        ScreenToClient(g_tree, &hit.pt);
        TreeView_HitTest(g_tree, &hit);
        PostMessageW(parent, WM_APP_TREEMENU, 0, (LPARAM)hit.hItem);
        return 1;
    }
    else if (hdr->code == TVN_BEGINLABELEDITW)
    {
        HTREEITEM item = ((NMTVDISPINFOW *)hdr)->item.hItem;
        Node *node = NodeOf(item);
        HWND box = TreeView_GetEditControl(g_tree);
        const wchar_t *name, *dot;
        if (item != g_edit || !node || !box)
            return TRUE;           /* only the menu starts editing, not a slow double click */
        name = NameOf(node->path); /* the label may be shortened */
        dot = node->isDir ? NULL : wcsrchr(name, L'.');
        SetWindowSubclass(box, NameBoxProc, 1, 0); /* before the tree sizes it */
        SetWindowTextW(box, name);
        SendMessageW(box, EM_SETLIMITTEXT, MAX_PATH - 1, 0);
        /* select the name without the extension, after the tree has selected all */
        PostMessageW(box, EM_SETSEL, 0, dot && dot != name ? (LPARAM)(dot - name) : -1);
    }
    else if (hdr->code == TVN_ENDLABELEDITW)
    {
        const wchar_t *text = ((NMTVDISPINFOW *)hdr)->item.pszText;
        g_cancel = !text;
        if (text)
            wcsncpy_s(g_typed, MAX_PATH, text, _TRUNCATE);
        /* work on the item after the tree is done with it; keep the text callback */
        PostMessageW(parent, WM_APP_TREENAME, (WPARAM)(g_p - g_panes), 0);
    }
    return 0;
}

int Tree_Owns(HWND hwnd)
{
    return hwnd && (hwnd == g_panes[0].tree || hwnd == g_panes[1].tree);
}

LRESULT Tree_Notify(HWND parent, NMHDR *hdr)
{
    int before = Tree_Use(PaneOf(hdr->hwndFrom));
    LRESULT result = Notify(parent, hdr);
    Tree_Use(before);
    return result;
}