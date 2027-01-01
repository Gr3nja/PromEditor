#pragma once
#include <windows.h>

/* colored bars beside the line numbers for what differs from the staged or
   committed file */
void Changes_Setup(HWND edit); /* defines the markers in a view */
/* marks the view's document. path: its file; codepage: of the file, 0 for UTF-8;
   edited: the text changed, so compare even if the repository did not */
void Changes_Update(HWND edit, const wchar_t *path, int codepage, int edited);