#pragma once
#include <windows.h>

HFONT Ui_Font(void);
void Ui_InitDarkMode(void); /* call before creating windows */
void Ui_DarkTitleBar(HWND hwnd);