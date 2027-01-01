#pragma once
#include <windows.h>

#define ACCOUNT_H 42

/* the GitHub account at the bottom of the explorer: avatar, name, log in and out */
void Account_Create(HWND parent, HINSTANCE inst);
void Account_Move(int show, int x, int y, int width);
void Account_Refresh(void); /* the stored token may have changed */
