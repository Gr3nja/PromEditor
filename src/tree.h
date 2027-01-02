#pragma once
#include <windows.h>

/* posted to the main window: lParam = path (receiver must free) */
#define WM_APP_OPENFILE (WM_APP + 1)

HWND Tree_Create(HWND parent, HINSTANCE inst);
/* two explorers, 0 above and 1 below. The functions here work on the current one,
   which is the active one unless Tree_Use() says otherwise */
int Tree_Use(int pane); /* returns the one that was current */
int Tree_Active(void);
void Tree_SetActive(int pane);
HWND Tree_Window(void);
int Tree_Owns(HWND hwnd);
/* sent to the main window: the other explorer was clicked */
#define WM_APP_TREEACTIVE (WM_APP + 66)
int Tree_OpenFolder(HWND parent);
int Tree_OpenPath(const wchar_t *folder); /* 0 if it is not there */
const wchar_t *Tree_Folder(void);         /* "" if no folder is open */
void Tree_Close(void);
LRESULT Tree_Notify(HWND parent, NMHDR *hdr);

/* right-click menu: the tree posts these to the main window, which passes them back */
#define WM_APP_TREEMENU (WM_APP + 60) /* lParam = item */
#define WM_APP_TREENAME (WM_APP + 61) /* a name was typed or cancelled */
void Tree_ShowMenu(HWND parent, LPARAM item);
/* sent to the main window: "close folder" was chosen in the menu */
#define WM_APP_CLOSEFOLDER (WM_APP + 64)
/* sent to the main window: the "open folder" button of the empty tree */
#define WM_APP_OPENFOLDER (WM_APP + 65)
/* sent to the main window: run in a browser tab. lParam = path (receiver must free) */
#define WM_APP_TREEBROWSE (WM_APP + 67)
/* rereads a folder that changed on disk; called often, does nothing otherwise */
void Tree_Sync(HWND parent);
/* files dragged over an explorer: highlights the folder under the point and puts
   its path in dir. 0 if that explorer has no folder; 2 if a row is highlighted */
int Tree_DropTarget(int pane, POINT screen, wchar_t *dir);
void Tree_DropEnd(void);
/* copies into dir, replacing what has the same name (asks first, unless turned off);
   a replaced file goes to the recycle bin */
void Tree_Import(HWND parent, int pane, const wchar_t *dir, wchar_t (*paths)[MAX_PATH], int count);

void Tree_NameDone(HWND parent);
int Tree_Editing(const MSG *msg); /* 1 = a key for the name box: no shortcuts */

/* the header row: folder name and buttons */
#define WM_APP_TREEBUTTON (WM_APP + 63) /* wParam = button */
void Tree_Button(HWND parent, int button);
/* the title row, as high as the tabs, and the folder row (BTN_W in tree.c) */
#define TREE_HEAD_H (TABS_H + 24)
/* the explorer is a rounded panel: the space around it, and how far inside it
   the header and the tree sit so that their square corners stay clear */
#define TREE_PAD 6
#define TREE_INSET 4
void Tree_MoveHeader(int show, int x, int y, int width);
void Tree_Retheme(void);
int Tree_Closed(void); /* 1 = the list is folded under the header */

/* sent to the main window about open tabs: wParam = one of these, lParam = TreeFile* */
#define WM_APP_FILEOP (WM_APP + 62)
enum
{
    FILEOP_QUERY, /* returns FILE_* flags */
    FILEOP_RENAMED,
    FILEOP_DELETED
};
#define FILE_RUNNING 1
#define FILE_MODIFIED 2
#define FILE_KIND 4 /* an open file would turn into an image, or back */

typedef struct
{
    const wchar_t *path, *newPath; /* newPath may be NULL; a folder covers its files */
} TreeFile;