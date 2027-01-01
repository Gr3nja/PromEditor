#pragma once
#include <windows.h>

HWND GitPanel_Create(HWND parent, HINSTANCE inst); /* hidden */
void GitPanel_Refresh(void);                       /* what git.h gives has changed */
int GitPanel_Message(const MSG *msg);              /* keys in the commit boxes; 1 if used */
