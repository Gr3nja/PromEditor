#pragma once
#include <windows.h>
#include "Scintilla.h"
#include "lang.h"

/* sent to the main window: show this file's diff; lParam = a path to free() */
#define WM_APP_DIFF (WM_APP + 91)
/* sent to the main window: the close button */
#define WM_APP_DIFFCLOSE (WM_APP + 92)

HWND DiffView_Create(HWND parent, HINSTANCE inst, CreateLexerFn create); /* hidden */
void DiffView_Open(const wchar_t *path);
void DiffView_Close(void);
void DiffView_NextCommit(const char *id); /* the next open shows this commit's change */
const wchar_t *DiffView_Path(void); /* "" while closed */
void DiffView_Refresh(void);        /* reads again; keeps the scroll position */
void DiffView_Move(int x, int y, int width, int height);
void DiffView_Focus(void);
void DiffView_Retheme(void);
