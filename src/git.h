#pragma once
#include <windows.h>

/* sent to the main window when the repository was read and differs: call Git_Apply */
#define WM_APP_GIT (WM_APP + 90)

enum
{
    GIT_CLEAN,
    GIT_MODIFIED,
    GIT_UNTRACKED, /* a new file */
    GIT_DELETED
};

void Git_Init(HWND main);
/* asks for the repository that contains the folder ("" for none) to be read
   on another thread; returns at once */
void Git_Refresh(const wchar_t *folder);
int Git_Apply(void); /* takes over what was read; 1 if there was something */

/* the branch name, a short commit id if detached, "" outside a repository */
const wchar_t *Git_Branch(void);
int Git_State(const wchar_t *path);        /* of a file */
int Git_FolderState(const wchar_t *path); /* of the files inside it */
/* the changed files, sorted by path */
int Git_Count(void);
const wchar_t *Git_Change(int i, int *state); /* the full path */
const wchar_t *Git_Root(void); /* the repository's folder with a final \, or "" */

/* commits only the given files (full paths); what else is staged stays staged.
   1 on success, else 0 with the reason in error */
int Git_Commit(const wchar_t *const *paths, int count, const wchar_t *message, wchar_t *error, int size);

static __inline const wchar_t *Git_Letter(int state)
{
    return state == GIT_UNTRACKED ? L"U" : state == GIT_DELETED ? L"D" : L"M";
}
/* the text color for a changed file */
static __inline COLORREF Git_Color(int state)
{
    return state == GIT_UNTRACKED ? RGB(115, 201, 145) : state == GIT_DELETED ? RGB(224, 108, 108)
                                                                   : RGB(226, 192, 141);
}
