#pragma once
#include <windows.h>

/* A dark replacement for MessageBoxW: same arguments, same return values.
   Buttons: MB_OK, MB_OKCANCEL, MB_YESNO, MB_YESNOCANCEL. MB_DEFBUTTON2/3 and MB_ICON* work.
   owner may be NULL. */
int Dialog_Box(HWND owner, const wchar_t *text, const wchar_t *title, UINT flags);
/* the same with a checkbox under the text; ok replaces the label of "OK" */
int Dialog_Check(HWND owner, const wchar_t *text, const wchar_t *title, UINT flags,
                 const wchar_t *ok, const wchar_t *check, int *checked);
