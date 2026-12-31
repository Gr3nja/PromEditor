#pragma once
#include <windows.h>

void Goto_Create(HWND main, HWND edit, HINSTANCE inst);
void Goto_Show(void);
void Goto_Close(void); /* stays on the current line */
int Goto_Height(void); /* 0 while hidden */
void Goto_Move(int x, int y, int width);
int Goto_Message(const MSG *msg); /* Enter / Esc in the box; 1 = handled */