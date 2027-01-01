#pragma once
#include <windows.h>

#define MINIMAP_W 96

void Minimap_Create(HWND main, HWND edit, HWND other, HINSTANCE inst);
void Minimap_Show(int view, int x, int y, int height); /* view: 0 = edit, 1 = other */
void Minimap_Hide(int view);
void Minimap_Update(void); /* the text or the scroll position changed */