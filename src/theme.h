/* the colors are written as in the dark theme; RGB() turns them into the current
   theme's. Include after every other header. THEME_AREA says where a color is used:
   0 around the editor, 1 in the editor and the pages shown in its place. */
#pragma once
#include <windows.h>

#define THEME_LIGHT 0
#define THEME_DARK 1
#define THEME_MODERN 2 /* dark around, light editor */

void Theme_Set(int theme);
int Theme_Dark(int area);
COLORREF Theme_Color(COLORREF dark, int area);

/* a color that stays the same in every theme */
#define RAW_RGB(r, g, b) ((COLORREF)((BYTE)(r) | ((DWORD)(BYTE)(g) << 8) | ((DWORD)(BYTE)(b) << 16)))
#ifndef THEME_AREA
#define THEME_AREA 0
#endif
#undef RGB
#define RGB(r, g, b) Theme_Color(RAW_RGB(r, g, b), THEME_AREA)
