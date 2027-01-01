#pragma once
#include <windows.h>
#include <git2.h>

/* the OAuth app's Client ID (not the secret) */
#define GITHUB_CLIENT_ID "Ov23lirsDjKO2628Bddc"

/* sent or posted to the window given to Sync_Start */
#define WM_APP_SYNCCODE (WM_APP + 1) /* lParam: the user code; return 0 to give up */
#define WM_APP_SYNCDONE (WM_APP + 2) /* lParam: the error text, "" on success */

/* pulls (push = 0) or pushes on another thread; 0 if it could not be started */
int Sync_Start(HWND notify, const wchar_t *root, int push);
void Sync_Cancel(void); /* stops waiting for the login */

/* brings theirs into the branch; used by pull and by the branch list */
int Sync_Merge(git_repository *repo, git_reference *branch, const git_oid *theirs, const char *message,
               const wchar_t **reason);
