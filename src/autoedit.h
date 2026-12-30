#pragma once
#include <windows.h>

void AutoEdit_Init(HWND edit);
void AutoEdit_CharAdded(HWND edit, int ch); /* call on SCN_CHARADDED */
void AutoEdit_Backspace(HWND edit);         /* call before Backspace is handled */