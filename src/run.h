#pragma once
#include <windows.h>

/* 1 if the file type can be run (an untitled file counts until it has a name) */
int Run_Can(const wchar_t *path);
/* run a saved file; folder is the open folder or "" */
void Run_File(HWND main, const wchar_t *path, const wchar_t *folder);
int Run_IsRunning(const wchar_t *path);
void Run_Stop(const wchar_t *path); /* ends the program and closes its console */
int Run_Poll(void);                 /* 1 if a run has finished since the last call */
int Run_Active(void);               /* 1 while anything is running */