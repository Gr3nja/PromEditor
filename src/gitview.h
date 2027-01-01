#pragma once
#include <windows.h>

/* the lists shown inside the Git panel: drop-downs, history, a commit */
void GitView_Repos(HWND panel, int top, const wchar_t *root);
void GitView_Branches(HWND panel, int top, const wchar_t *root);
void GitView_History(HWND panel, const wchar_t *root);
/* for a changed file: diff or discard */
void GitView_File(HWND panel, int top, const wchar_t *root, const wchar_t *path, int state);
void GitView_Discard(HWND panel, const wchar_t *root, const wchar_t *path, int state); /* asks first */
int GitView_Close(void);           /* 1 if something was open */
void GitView_Layout(void);         /* the panel was resized */
int GitView_Message(const MSG *msg); /* Enter and Esc; 1 if used */
