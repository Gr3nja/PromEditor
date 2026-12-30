#pragma once
#include <windows.h>
#include "Scintilla.h"

#define TABS_H 30
#define TABS_MAX 64
/* sent to the main window: wParam = tab index, lParam = 1 to close it */
#define WM_APP_TAB (WM_APP + 51)
/* sent to the main window: the run button was clicked */
#define WM_APP_RUN (WM_APP + 52)

typedef struct
{
    sptr_t doc; /* Scintilla document */
    wchar_t path[MAX_PATH];
    int bom, modified;
    sptr_t anchor, caret, top, xoffset;
} Tab;

void Tabs_Create(HWND main, HWND edit, HINSTANCE inst); /* takes the current document */
void Tabs_Move(int x, int y, int width);
void Tabs_Redraw(void);
int Tabs_Count(void);
int Tabs_Current(void);
const Tab *Tabs_Get(int index);
int Tabs_Find(const wchar_t *path);                           /* -1 if not open */
int Tabs_Add(void);                                           /* -1 if full; does not switch */
void Tabs_SaveView(void);                                     /* store the current caret and scroll */
void Tabs_Select(int index);                                  /* switches the editor's document */
void Tabs_Remove(int index);                                  /* not the current one */
void Tabs_Update(const wchar_t *path, int bom, int modified); /* current tab */