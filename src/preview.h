/* Markdown preview, shown beside the editor */
#pragma once
void Preview_Retheme(void);
#include <windows.h>

/* sent to the main window: the close button */
#define WM_APP_PREVIEWCLOSE (WM_APP + 94)

HWND Preview_Create(HWND parent, HINSTANCE inst); /* hidden; NULL on failure */
int Preview_IsMarkdown(const wchar_t *path);
void Preview_Move(int x, int y, int width, int height); /* width 0 hides it */
void Preview_Changed(HWND edit);                        /* reads the editor's text again, a little later */
void Preview_Sync(HWND edit);                           /* follows the editor's scrolling */