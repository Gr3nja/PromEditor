#pragma once
#include <windows.h>

HFONT Ui_Font(void);
void Ui_InitDarkMode(void); /* call before creating windows */
void Ui_DarkTitleBar(HWND hwnd);
/* returns 1 if the message was handled (dark menu bar) */
int Ui_MenuMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT *result);