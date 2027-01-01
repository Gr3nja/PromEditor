#pragma once
#include <windows.h>

HFONT Ui_Font(void);
void Ui_InitDarkMode(int dark); /* menus and scroll bars; first before creating windows */
void Ui_DarkTitleBar(HWND hwnd);
void Ui_ThinList(HWND list); /* create it without WS_VSCROLL */
/* a smooth rounded box, with an optional thin line drawn on it */
void Ui_Smooth(HDC dc, const RECT *r, int radius, COLORREF fill, COLORREF border, const POINT *line, int points,
               COLORREF ink);