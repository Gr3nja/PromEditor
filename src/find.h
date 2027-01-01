#pragma once
#include <windows.h>

#define WM_APP_FINDBAR (WM_APP + 50) /* sent to the main window: lay out again */

void Find_Create(HWND main, HWND edit, HINSTANCE inst);
void Find_Show(int replace);
int Find_Height(void); /* 0 while hidden */
void Find_Close(void);
void Find_Retheme(void);
void Find_Move(int x, int y, int width);
void Find_Next(int back);
int Find_Message(const MSG *msg); /* keys in the bar; 1 = handled */