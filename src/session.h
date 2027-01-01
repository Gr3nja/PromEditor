#pragma once
#include <windows.h>
#include "tabs.h"
#include "browser.h"

typedef struct
{
    int hasWindow, maximized;
    RECT window;                                 /* restored (not maximized) position */
    wchar_t folder[MAX_PATH], folder2[MAX_PATH]; /* folder2: the lower explorer */
    int splitTree, treeRatio;
    int treeWidth, showTree, showMinimap, termHeight;
    int count, active; /* active = -1 if it was not a file */
    struct
    {
        wchar_t path[MAX_PATH];
        int caret, top;
        wchar_t url[BROWSER_URL_MAX]; /* a browser tab if not empty; path is then empty */
    } files[TABS_MAX];
} Session;

int Session_Load(Session *s); /* 0 if there is nothing to restore */
void Session_Save(const Session *s);