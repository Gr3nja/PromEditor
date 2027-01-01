#pragma once
#include <windows.h>

/* posted to the main window: lParam = a folder to open (free it), NULL to choose one */
#define WM_APP_OPENREPO (WM_APP + 93)

void Repos_Remember(const wchar_t *root); /* for the list of recent repositories */
/* for the repository list, which also has "open" and "clone" */
int Repos_Count(void);
const wchar_t *Repos_Recent(int i);
void Repos_Choose(HWND panel, int id, const wchar_t *current);

/* the clone view, shown inside the Git panel */
int Repos_CloneShown(void);
void Repos_Layout(void);             /* the panel was resized */
int Repos_Message(const MSG *msg);   /* its keys; 1 if used */
