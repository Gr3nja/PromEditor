#pragma once
#include <windows.h>

#define BROWSER_URL_MAX 2048

/* sent to the main window; wParam = one of the values below */
#define WM_APP_BROWSER (WM_APP + 95)
#define BROWSER_TITLE 0  /* a page title changed: repaint the tabs */
#define BROWSER_NEWTAB 1 /* lParam = URL (free it): a page asked for a new window */
#define BROWSER_FOCUS 3  /* lParam = id: the person is working in this page */
#define BROWSER_KEY 2    /* lParam = MAKELPARAM(vk, FCONTROL etc.); return 1 if it was a shortcut */

/* None of these start WebView2 except Browser_Load: until the person opens or
   selects a browser tab there is no msedgewebview2.exe process. */
void Browser_Init(HWND main, HINSTANCE inst);
int Browser_New(const wchar_t *url); /* NULL: blank page. Returns an id > 0, or 0 */
void Browser_Close(int id);          /* closing the last loaded page ends the processes */
void Browser_Show(int id, int x, int y, int width, int height);
/* every page but these two (0: none) is made invisible and suspended */
void Browser_HideOthers(int keep, int keep2);
void Browser_Load(int id);  /* the person selected the tab */
void Browser_Focus(int id); /* done later, after the caller's own SetFocus */
void Browser_Moved(void);   /* the main window moved */
void Browser_Shutdown(void);
const wchar_t *Browser_Title(int id);
const wchar_t *Browser_Url(int id);