#pragma once
#include <windows.h>

enum
{
    DIFF_OK,
    DIFF_SAME, /* nothing differs from the last commit */
    DIFF_BINARY,
    DIFF_TOO_BIG,
    DIFF_ERROR
};

typedef struct
{
    int before, after; /* line numbers, -1 if the line is not on that side */
    char kind;         /* ' ', '+', '-' or '@' for a hunk header */
} DiffLine;

typedef struct
{
    int status;
    char *text; /* UTF-8, one line for each entry of lines, joined by '\n' */
    size_t length;
    DiffLine *lines;
    int count;
} Diff;

/* the file against the last commit */
void GitDiff_Read(const wchar_t *path, Diff *d);
/* the file as a commit changed it */
void GitDiff_ReadCommit(const wchar_t *path, const char *commit, Diff *d);
void GitDiff_Free(Diff *d);
