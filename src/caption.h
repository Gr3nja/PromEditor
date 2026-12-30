#pragma once
#include <windows.h>

#define CAPTION 30
#define SEARCH_X 170 /* search box, right of the menus */
#define SEARCH_W 260

void Caption_SearchRect(int width, RECT *r); /* search box, centered */
void Caption_Init(HWND hwnd, HMENU bar);
void Caption_Paint(HWND hwnd, HDC screen);
void Caption_Redraw(HWND hwnd);
void Caption_OpenMenu(HWND hwnd, int index);
int Caption_Message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT *result);