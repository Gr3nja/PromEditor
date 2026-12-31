/* show CSS colors: the blank before a color is painted with it (underlined if there is no blank) */
#include <windows.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "Scintilla.h"
#include "colors.h"

#define INDIC_SWATCH 9
#define INDIC_LINE 10
#define MAX_LINE 4096

static sptr_t Msg(HWND e, UINT m, uptr_t w, sptr_t l)
{
    return (sptr_t)SendMessageW(e, m, (WPARAM)w, (LPARAM)l);
}

static int Hex(int c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                        : c >= 'A' && c <= 'F'   ? c - 'A' + 10
                                                                 : -1;
}

static int IsName(int c)
{
    return c == '_' || c == '-' || (c >= '0' && c <= '9') ||
           (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

/* #rgb, #rgba, #rrggbb, #rrggbbaa: returns the length or 0 */
static int ParseHex(const char *s, COLORREF *color)
{
    int d[8], n = 0;
    while (n < 8 && Hex(s[1 + n]) >= 0)
    {
        d[n] = Hex(s[1 + n]);
        n++;
    }
    if (IsName(s[1 + n]))
        return 0;
    if (n == 3 || n == 4)
        *color = RGB(d[0] * 17, d[1] * 17, d[2] * 17);
    else if (n == 6 || n == 8)
        *color = RGB(d[0] * 16 + d[1], d[2] * 16 + d[3], d[4] * 16 + d[5]);
    else
        return 0;
    return n + 1;
}

static int Byte(double v)
{
    return v < 0 ? 0 : v > 255 ? 255
                               : (int)(v + 0.5);
}

static double HslPart(double h, double s, double l, int n)
{
    double k = fmod(n + h / 30.0, 12.0), a = s * (l < 0.5 ? l : 1 - l);
    double m = k - 3 < 9 - k ? k - 3 : 9 - k;
    m = m < -1 ? -1 : m > 1 ? 1
                            : m;
    return l - a * m;
}

/* rgb() rgba() hsl() hsla(): returns the length or 0 */
static int ParseFunction(const char *s, COLORREF *color)
{
    int hsl = !_strnicmp(s, "hsl", 3), i;
    const char *p = s + 3;
    double v[3];
    int percent[3];

    if (!hsl && _strnicmp(s, "rgb", 3))
        return 0;
    if (*p == 'a' || *p == 'A')
        p++;
    if (*p++ != '(')
        return 0;
    for (i = 0; i < 3; i++)
    {
        char *end;
        while (*p == ' ' || *p == ',')
            p++;
        v[i] = strtod(p, &end);
        if (end == p)
            return 0; /* e.g. var(--x) */
        p = end;
        percent[i] = *p == '%';
        if (percent[i])
            p++;
        else if (!strncmp(p, "deg", 3))
            p += 3;
    }
    p = strchr(p, ')');
    if (!p)
        return 0;
    if (hsl)
    {
        double h = fmod(fmod(v[0], 360.0) + 360.0, 360.0);
        double sat = v[1] / 100.0, light = v[2] / 100.0;
        sat = sat < 0 ? 0 : sat > 1 ? 1
                                    : sat;
        light = light < 0 ? 0 : light > 1 ? 1
                                          : light;
        *color = RGB(Byte(255 * HslPart(h, sat, light, 0)), Byte(255 * HslPart(h, sat, light, 8)),
                     Byte(255 * HslPart(h, sat, light, 4)));
    }
    else
        *color = RGB(Byte(percent[0] ? v[0] * 2.55 : v[0]), Byte(percent[1] ? v[1] * 2.55 : v[1]),
                     Byte(percent[2] ? v[2] * 2.55 : v[2]));
    return (int)(p - s) + 1;
}

/* common color names, only right after a ':' */
static int ParseName(const char *s, COLORREF *color)
{
    static const struct
    {
        const char *name;
        COLORREF color;
    } NAMES[] = {
        {"black", RGB(0, 0, 0)}, {"white", RGB(255, 255, 255)}, {"red", RGB(255, 0, 0)}, {"green", RGB(0, 128, 0)}, {"blue", RGB(0, 0, 255)}, {"yellow", RGB(255, 255, 0)}, {"orange", RGB(255, 165, 0)}, {"purple", RGB(128, 0, 128)}, {"pink", RGB(255, 192, 203)}, {"gray", RGB(128, 128, 128)}, {"grey", RGB(128, 128, 128)}, {"silver", RGB(192, 192, 192)}, {"navy", RGB(0, 0, 128)}, {"teal", RGB(0, 128, 128)}, {"lime", RGB(0, 255, 0)}, {"aqua", RGB(0, 255, 255)}, {"cyan", RGB(0, 255, 255)}, {"maroon", RGB(128, 0, 0)}, {"olive", RGB(128, 128, 0)}, {"brown", RGB(165, 42, 42)}, {"gold", RGB(255, 215, 0)}};
    int n = 0, i;
    while (IsName(s[n]))
        n++;
    if (s[n] == '(')
        return 0;
    for (i = 0; i < ARRAYSIZE(NAMES); i++)
        if ((int)strlen(NAMES[i].name) == n && !_strnicmp(s, NAMES[i].name, n))
        {
            *color = NAMES[i].color;
            return n;
        }
    return 0;
}

/* "#add {" is a selector, not a color */
static int IsSelector(const char *s)
{
    for (; *s; s++)
        if (*s == ';' || *s == '}')
            return 0;
        else if (*s == '{')
            return 1;
    return 0;
}

static void ScanLine(const char *line, int *swatch, int *under)
{
    int i = 0, k, colon = 0;

    while (line[i])
    {
        COLORREF color = 0;
        int n = 0, prev = i - 1, value;

        while (prev >= 0 && (line[prev] == ' ' || line[prev] == '\t'))
            prev--;
        if (line[i] == ':')
            colon = 1;
        /* not in href="#..." */
        if (colon && (prev < 0 || (line[prev] != '"' && line[prev] != '\'')))
        {
            if (line[i] == '#')
                n = ParseHex(line + i, &color);
            else if (i == 0 || !IsName(line[i - 1]))
            {
                n = ParseFunction(line + i, &color);
                if (!n && prev >= 0 && line[prev] == ':')
                    n = ParseName(line + i, &color);
            }
        }
        if (!n || IsSelector(line + i + n))
        {
            i++;
            continue;
        }
        value = (int)(SC_INDICVALUEBIT | color); /* the bit lets black show */
        if (i > 0 && (line[i - 1] == ' ' || line[i - 1] == '\t'))
            swatch[i - 1] = value;
        else
            for (k = 0; k < n; k++)
                under[i + k] = value;
        i += n;
    }
}

/* change only what differs: every change raises another SCN_UPDATEUI */
static void Apply(HWND e, int indicator, sptr_t start, const int *want, int len)
{
    int i = 0, j;
    Msg(e, SCI_SETINDICATORCURRENT, indicator, 0);
    while (i < len)
    {
        if ((int)Msg(e, SCI_INDICATORVALUEAT, indicator, start + i) == want[i])
        {
            i++;
            continue;
        }
        for (j = i + 1; j < len && want[j] == want[i]; j++)
            ;
        if (want[i])
        {
            Msg(e, SCI_SETINDICATORVALUE, want[i], 0);
            Msg(e, SCI_INDICATORFILLRANGE, start + i, j - i);
        }
        else
            Msg(e, SCI_INDICATORCLEARRANGE, start + i, j - i);
        i = j;
    }
}

static void Setup(HWND e)
{
    Msg(e, SCI_INDICSETSTYLE, INDIC_SWATCH, INDIC_STRAIGHTBOX);
    Msg(e, SCI_INDICSETALPHA, INDIC_SWATCH, 255);
    Msg(e, SCI_INDICSETOUTLINEALPHA, INDIC_SWATCH, 255);
    Msg(e, SCI_INDICSETFLAGS, INDIC_SWATCH, SC_INDICFLAG_VALUEFORE);
    Msg(e, SCI_INDICSETSTYLE, INDIC_LINE, INDIC_COMPOSITIONTHICK);
    Msg(e, SCI_INDICSETOUTLINEALPHA, INDIC_LINE, 255);
    Msg(e, SCI_INDICSETFLAGS, INDIC_LINE, SC_INDICFLAG_VALUEFORE);
}

void Colors_Update(HWND e)
{
    static int ready;
    char lexer[64] = {0}, line[MAX_LINE];
    sptr_t first, last, row, start, end;
    int *swatch, *under, len, css;

    if (!ready)
    {
        Setup(e);
        ready = 1;
    }
    if (Msg(e, SCI_GETLEXERLANGUAGE, 0, 0) < (sptr_t)sizeof(lexer))
        Msg(e, SCI_GETLEXERLANGUAGE, 0, (sptr_t)lexer);
    css = !strcmp(lexer, "css") || !strcmp(lexer, "hypertext");

    /* only the lines on screen */
    row = Msg(e, SCI_GETFIRSTVISIBLELINE, 0, 0);
    first = Msg(e, SCI_DOCLINEFROMVISIBLE, row, 0);
    last = Msg(e, SCI_DOCLINEFROMVISIBLE, row + Msg(e, SCI_LINESONSCREEN, 0, 0) + 1, 0);
    start = Msg(e, SCI_POSITIONFROMLINE, first, 0);
    end = Msg(e, SCI_GETLINEENDPOSITION, last, 0);
    len = (int)(end - start);
    if (len <= 0 || len > 200000)
        return;
    swatch = (int *)calloc(len, sizeof(int));
    under = (int *)calloc(len, sizeof(int));
    if (swatch && under)
    {
        for (row = first; css && row <= last; row++)
        {
            sptr_t from = Msg(e, SCI_POSITIONFROMLINE, row, 0);
            sptr_t n = Msg(e, SCI_GETLINEENDPOSITION, row, 0) - from;
            if (n <= 0 || n >= MAX_LINE || from - start + n > len)
                continue;
            memcpy(line, (const char *)Msg(e, SCI_GETRANGEPOINTER, from, n), n);
            line[n] = 0;
            ScanLine(line, swatch + (from - start), under + (from - start));
        }
        Apply(e, INDIC_SWATCH, start, swatch, len);
        Apply(e, INDIC_LINE, start, under, len);
    }
    free(swatch);
    free(under);
}