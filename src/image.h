#pragma once
#include <windows.h>

/* sent to the main window when the zoom changes: redraw the status bar */
#define WM_APP_IMAGE (WM_APP + 53)

int Image_IsImage(const wchar_t *path); /* also true for unreadable files: view only */
int Image_IsUnreadable(const wchar_t *path);
void Image_SetUnreadable(const wchar_t *path, int on);
void Image_Create(HWND main, HINSTANCE inst);
int Image_Load(const wchar_t *path); /* 0 if it cannot be read */
void Image_Show(int x, int y, int width, int height);
void Image_Hide(void);
void Image_Info(wchar_t *text, int count); /* size and zoom for the status bar */