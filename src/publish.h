#pragma once
#include <windows.h>

/* "create a repository and publish it", shown inside the Git panel */
void Publish_Show(HWND panel, const wchar_t *folder, const wchar_t *root); /* root "": not under git yet */
int Publish_Shown(void);
void Publish_Layout(void);
int Publish_Message(const MSG *msg); /* its keys; 1 if used */
