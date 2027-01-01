#pragma once
#include <windows.h>

#define CAPTION 30
#define SEARCH_X 222 /* search box, right of the menus */
#define SEARCH_W 260

/* sent to the main window: a panel button was clicked, wParam 0 = explorer, 1 = terminal, 2 = git,
   or PANEL_SETTINGS for the settings button */
#define PANEL_SETTINGS 3
#define WM_APP_PANEL (WM_APP + 56)
void Caption_SetPanels(int explorer, int terminal, int git); /* which are shown */

void Caption_SearchRect(int width, RECT *r); /* search box, right after the menus */
void Caption_Init(HWND hwnd, HMENU bar);
void Caption_Paint(HWND hwnd, HDC screen);
void Caption_Redraw(HWND hwnd);
void Caption_OpenMenu(HWND hwnd, int index);
int Caption_Message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT *result);