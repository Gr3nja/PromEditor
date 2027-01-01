#pragma once
#include <windows.h>

/* a click sends WM_COMMAND with one of these ids to the main window */
void Welcome_Create(HWND main, HINSTANCE inst, int newId, int openId, int folderId, int settingsId);
void Welcome_Show(int x, int y, int width, int height);
void Welcome_Hide(void);
