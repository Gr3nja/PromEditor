#pragma once
#include <wchar.h>

/* finds "file(12)", "file:12" or Python's File "x", line 12 in a line of output.
   Relative names are taken from cwd. Returns 1 if exists() accepted a file. */
int ErrLine_Parse(const wchar_t *text, const wchar_t *cwd, int (*exists)(const wchar_t *),
                  wchar_t *path, int cap, int *line);
