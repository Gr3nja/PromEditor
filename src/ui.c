#include <windows.h>
#include <dwmapi.h>
#include "ui.h"

HFONT Ui_Font(void)
{
    static HFONT font;
    if (!font)
        font = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                           0, 0, CLEARTYPE_QUALITY, 0, L"Yu Gothic UI");
    return font;
}

void Ui_InitDarkMode(void)
{
    /* uxtheme ordinal 135 (Windows 10 1903+): dark menus and scroll bars */
    typedef int(WINAPI * SetModeFn)(int);
    HMODULE ux = LoadLibraryW(L"uxtheme.dll");
    SetModeFn setMode = ux ? (SetModeFn)GetProcAddress(ux, MAKEINTRESOURCEA(135)) : NULL;
    if (setMode)
        setMode(2);
}

void Ui_DarkTitleBar(HWND hwnd)
{
    BOOL on = TRUE;
    DwmSetWindowAttribute(hwnd, 20, &on, sizeof(on));
}