#pragma once
#include <windows.h>

typedef void *(__stdcall *CreateLexerFn)(const char *name);

/* Picks the lexer from the file extension. Returns the language name. */
const wchar_t *Lang_Apply(HWND edit, CreateLexerFn create, const wchar_t *path);
#include "Scintilla.h"
/* for SCN_STYLENEEDED: the files that have no lexer (CSV, logs) */
void Lang_Style(HWND edit, Sci_Position end);
