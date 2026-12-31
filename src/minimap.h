#pragma once
#include <windows.h>

#define MINIMAP_W 96

void Minimap_Create(HWND main, HWND edit, HINSTANCE inst);
void Minimap_Show(int x, int y, int height);
void Minimap_Hide(void);
void Minimap_Update(void); /* the text or the scroll position changed */