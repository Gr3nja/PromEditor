#pragma once
#include <windows.h>

/* sent to the main window after a setting was changed on the page */
#define WM_APP_PREFS (WM_APP + 57)

typedef struct
{
    int fontPx, tabWidth, lineNumbers, caretLine, trimOnSave;
    int theme; /* THEME_* */
    int minimap; /* kept by the session, shown here too */
    int wordWrap;
} Prefs;

Prefs *Settings_Get(void);
void Settings_Load(void); /* call before the editors are set up */
void Settings_Create(HWND main, HINSTANCE inst);
void Settings_Show(int x, int y, int width, int height);
void Settings_Hide(void);
void Settings_ToggleWrap(void); /* from the menu or the shortcut */

#define WM_APP_KEYS (WM_APP + 200) /* to the main window: the shortcuts changed */

/* the table the accelerators are made from; saved changes are applied to it */
void Settings_SetKeys(ACCEL *keys, int count, const WORD *ids, const wchar_t *const *names, int shown);
int Settings_Recording(const MSG *msg); /* the key belongs to the shortcut editor */
void Settings_KeyText(WORD id, wchar_t *out, int size);
