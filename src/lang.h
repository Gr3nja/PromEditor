#pragma once
#include <windows.h>

typedef void *(__stdcall *CreateLexerFn)(const char *name);

/* Picks the lexer from the file extension. Returns the language name. */
const wchar_t *Lang_Apply(HWND edit, CreateLexerFn create, const wchar_t *path);