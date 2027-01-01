/* light colors are worked out from the dark ones */
#include "theme.h"

static int g_theme = THEME_DARK;

void Theme_Set(int theme) { g_theme = theme; }

int Theme_Dark(int area)
{
    return g_theme == THEME_DARK || (g_theme == THEME_MODERN && !area);
}

static int Byte(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

static COLORREF Gray(int v)
{
    v = Byte(v);
    return RAW_RGB(v, v, v);
}

/* the modern theme: a black frame without tints, white paper for the editor */
static COLORREF Modern(COLORREF dark, int area)
{
    int r = GetRValue(dark), g = GetGValue(dark), b = GetBValue(dark);
    int max = r > g ? (r > b ? r : b) : (g > b ? g : b);
    int min = r < g ? (r < b ? r : b) : (g < b ? g : b);
    int v = (r * 3 + g * 6 + b) / 10; /* brightness */
    int blue = b - r > 60 && b >= g;

    if (!area)
    {
        if (blue) /* accents become graphite; white text stays readable on it */
        {
            if (b > 240)
                return Gray(r > 100 ? 235 : 170); /* links and focus rings */
            v = 66 + (b - 172) * 55 / 100;
            return Gray(v < 58 ? 58 : v);
        }
        if (max - min >= 48)
            return dark; /* red, yellow and green still mean something */
        return Gray(v >= 90 ? v : v <= 17 ? 0 : v - 2);
    }
    if (blue && b < 140)
        return Gray(220); /* the selection */
    if (max - min >= 48)
        return CLR_INVALID; /* syntax colors: as in the light theme */
    return Gray(v <= 22 ? 255 : v < 90 ? 255 - (v - 16) * 9 / 10 : 255 - v * 9 / 10);
}

COLORREF Theme_Color(COLORREF dark, int area)
{
    int c[3] = {GetRValue(dark), GetGValue(dark), GetBValue(dark)};
    int i, max = c[0], min = c[0], light;
    if (g_theme == THEME_MODERN)
    {
        COLORREF modern = Modern(dark, area);
        if (modern != CLR_INVALID)
            return modern;
    }
    else if (Theme_Dark(area))
        return dark;
    for (i = 1; i < 3; i++)
    {
        max = c[i] > max ? c[i] : max;
        min = c[i] < min ? c[i] : min;
    }
    light = (max + min) / 2;
    for (i = 0; i < 3; i++)
        if (max - min < 48) /* a gray: turn its lightness over, keep a little tint */
            c[i] = Byte((light < 90 ? 255 - (light - 16) * 9 / 10 : 255 - light * 9 / 10) + (c[i] - light) / 2);
        else if (light < 90) /* a dark fill, like the selection: make it pale */
            c[i] = 255 - (255 - c[i]) * 35 / 100;
        else /* an accent or colored text: deepen it */
            c[i] = c[i] * 72 / 100;
    return RAW_RGB(c[0], c[1], c[2]);
}
