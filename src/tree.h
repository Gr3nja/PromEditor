#pragma once
#include <windows.h>

/* posted to the main window: lParam = path (receiver must free) */
#define WM_APP_OPENFILE (WM_APP + 1)

HWND Tree_Create(HWND parent, HINSTANCE inst);
int Tree_OpenFolder(HWND parent);
int Tree_OpenPath(const wchar_t *folder); /* 0 if it is not there */
const wchar_t *Tree_Folder(void);         /* "" if no folder is open */
void Tree_Notify(HWND parent, NMHDR *hdr);