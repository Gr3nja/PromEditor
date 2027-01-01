#pragma once
#include <windows.h>

/* sent to the main window: wParam = line (0: keep the place), lParam = path */
#define WM_APP_JUMP (WM_APP + 201)

void Palette_Create(HWND main, HINSTANCE inst);
void Palette_Show(int inText); /* 0: open a file by name, 1: search the folder */
int Palette_Message(const MSG *msg); /* 1 = handled */
