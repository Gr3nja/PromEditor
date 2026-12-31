#pragma once
#include <windows.h>

/* sent to the main window: wParam = TERM_HIDE, TERM_NEW, TERM_SPLIT, or TERM_RESIZE with lParam = height */
#define WM_APP_TERM (WM_APP + 70)
#define TERM_HIDE 0
#define TERM_RESIZE 1
#define TERM_NEW 2
#define TERM_SPLIT 3

HWND Terminal_Create(HWND parent, HINSTANCE inst);
/* dir: where PowerShell starts (NULL = user folder) */
void Terminal_Start(const wchar_t *dir); /* the first tab, if there is none */
void Terminal_New(const wchar_t *dir);
void Terminal_Split(const wchar_t *dir);
int Terminal_HasFocus(void);
int Terminal_Wants(const MSG *msg); /* a key that must skip the editor's shortcuts */
void Terminal_Shutdown(void);