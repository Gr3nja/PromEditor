#pragma once
#include <windows.h>

#define WM_APP_SYNCPROG (WM_APP + 4) /* wParam: percent, or -1 when the login is done */

/* the stored token; 0 if there is none */
int GitHub_Token(char *token, int size);
void GitHub_Forget(void);
typedef struct
{
    wchar_t name[140]; /* owner/name */
} GitHubRepo;
/* the user's repositories, the latest first; 0 if not logged in */
int GitHub_Repos(GitHubRepo *repos, int max);
/* copies the code and opens GitHub's page for it; 0 to give up */
int GitHub_ShowCode(HWND owner, const wchar_t *code);
void GitHub_Error(HWND owner, const wchar_t *text);
/* who is logged in, and the avatar file's bytes; 0 if nobody is */
int GitHub_User(wchar_t *name, int length, BYTE *picture, DWORD size, DWORD *got);
/* device flow: asks notify to show the code, then waits. NULL, or why it failed */
const wchar_t *GitHub_Login(HWND notify, volatile LONG *cancel);
/* a new repository of the user's, logging in first if needed; about: already
   escaped for JSON. NULL with the clone address in url, or why it failed */
const wchar_t *GitHub_CreateRepo(HWND notify, volatile LONG *cancel, const char *name, const char *about,
                                 int isPrivate, char *url, int size);
