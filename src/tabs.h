#pragma once
#include <windows.h>
#include "Scintilla.h"

#define TABS_H 30
#define TABS_MAX 64
/* sent to the main window: wParam = tab index, lParam = 1 to close it */
#define WM_APP_TAB (WM_APP + 51)
/* sent to the main window: the run button was clicked */
#define WM_APP_RUN (WM_APP + 52)

/* the file as last read or written; time and size are zero if there is none */
typedef struct
{
    FILETIME time;
    ULONGLONG size, hash;
} FileStamp;

#define UNSYNCED_GONE 1 /* the file was deleted */
#define UNSYNCED_KEPT 2 /* the file changed and the editor's text was kept */
#define UNSYNCED_ENCODING 3 /* another encoding was chosen */

typedef struct
{
    sptr_t doc; /* Scintilla document */
    wchar_t path[MAX_PATH];
    int bom, modified; /* bom: the encoding, 0 UTF-8, 1 with BOM, 2 Shift_JIS */
    sptr_t anchor, caret, top, xoffset;
    unsigned rev; /* counts edits */
    unsigned backupId, backupRev;
    ULONGLONG backupTick;
    FileStamp disk;
    int unsynced; /* differs from the disk even at the save point */
} Tab;

void Tabs_Create(HWND main, HWND edit, HINSTANCE inst); /* takes the current document */
void Tabs_Move(int x, int y, int width);
void Tabs_Redraw(void);
int Tabs_Count(void);
int Tabs_Current(void);
const Tab *Tabs_Get(int index);
Tab *Tabs_Edit(int index);                                     /* for the backup bookkeeping */
void Tabs_Changed(void);                                       /* the current text was edited */
int Tabs_Find(const wchar_t *path);                            /* -1 if not open */
int Tabs_Add(void);                                            /* -1 if full; does not switch */
void Tabs_SaveView(void);                                      /* store the current caret and scroll */
void Tabs_Select(int index);                                   /* switches the editor's document */
void Tabs_Remove(int index);                                   /* not the current one */
int Tabs_Under(const wchar_t *path, const wchar_t *base);      /* base itself or inside it */
void Tabs_Rename(const wchar_t *path, const wchar_t *newPath); /* a file or folder moved */
void Tabs_Update(const wchar_t *path, int bom, int modified);  /* current tab */