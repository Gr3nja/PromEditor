/* tab bar: one Scintilla document per tab, with back / forward buttons */
#include <windows.h>
#include <windowsx.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include <wchar.h>
#include "tabs.h"
#include "git.h"
#include "ui.h"
#include "run.h"
#include "image.h"
#include "browser.h"
#include "theme.h"

#define TAB_MAX_W 240
#define NAV_W 56   /* back / forward buttons */
#define SPLIT_W 34 /* split editor button, at the right end */
#define ICON_X 8
#define NAME_X 30 /* icon, then the name */
#define CLOSE_W 24
#define WIDE 90   /* narrower tabs drop the x */
#define CUR_W 120 /* the current tab is not squeezed below this, so it keeps its x */
#define HISTORY 64
#define EDGE RGB(46, 50, 60)
#define STRIP RGB(31, 34, 41)
#define ACTIVE Theme_Color(RAW_RGB(18, 20, 24), 1) /* the editor's color */
#define HOVER RGB(26, 29, 35)
#define ROUND 8 /* top corners of a tab */
#define FLARE 6 /* the current tab widens into the editor */

/* g_bar and g_group: the bar being handled, set on every message */
static HWND g_main, g_edit, g_bar, g_bars[2], g_hotBar;
static int g_group, g_split, g_side;
static sptr_t g_otherDoc;
static Tab g_tabs[TABS_MAX];
static int g_count, g_cur;
static int g_hot = -1, g_hotClose, g_hotRun, g_hotSplit;
static int g_hotNav;              /* -1 back, 1 forward, 0 none */
static sptr_t g_history[HISTORY]; /* documents in the order they were shown */
static int g_histCount, g_histPos, g_navigating;
static int g_press, g_moving, g_pressX; /* dragging the current tab */

static sptr_t Sci(UINT m, uptr_t w, sptr_t l)
{
    return (sptr_t)SendMessageW(g_edit, m, (WPARAM)w, (LPARAM)l);
}

int Tabs_Count(void) { return g_count; }
int Tabs_Current(void) { return g_cur; }
const Tab *Tabs_Get(int index) { return &g_tabs[index]; }
Tab *Tabs_Edit(int index) { return &g_tabs[index]; }
void Tabs_Changed(void) { g_tabs[g_cur].rev++; }
int Tabs_Page(void) { return g_count ? g_tabs[g_cur].page : 0; }

/* the welcome page cannot be closed while it is the only tab */
static int Closable(int i) { return g_tabs[i].page != PAGE_WELCOME || g_count > 1; }

int Tabs_Find(const wchar_t *path)
{
    int i;
    for (i = 0; i < g_count; i++)
        if (g_tabs[i].path[0] && !_wcsicmp(g_tabs[i].path, path))
            return i;
    return -1;
}

int Tabs_Under(const wchar_t *path, const wchar_t *base)
{
    size_t n = wcslen(base);
    return n && !_wcsnicmp(path, base, n) && (path[n] == L'\0' || path[n] == L'\\');
}

static void Redraw(void)
{
    InvalidateRect(g_bars[0], NULL, FALSE);
    InvalidateRect(g_bars[1], NULL, FALSE);
}

static void Use(HWND bar)
{
    g_bar = bar;
    g_group = bar == g_bars[1];
}

static int Shows(int i, int group)
{
    return (g_tabs[i].groups >> group) & 1;
}

/* the tab shown on this bar's side, or -1 */
static int Cur(void)
{
    int i;
    if (g_group == g_side)
        return g_cur;
    for (i = 0; i < g_count; i++)
        if (g_tabs[i].doc == g_otherDoc && Shows(i, g_group))
            return i;
    return -1;
}

/* the arrows are on the left bar only, the split button on the rightmost one */
static int NavW(void) { return g_group ? 6 : NAV_W; }
static int SplitW(void) { return !g_split || g_group ? SPLIT_W : 0; }

void Tabs_SetSplit(int split, int active, sptr_t other)
{
    g_split = split;
    g_side = active;
    g_otherDoc = other;
    g_hot = -1;
    Redraw();
}

void Tabs_Join(int index, int group)
{
    g_tabs[index].groups |= 1 << group;
    Redraw();
}

void Tabs_Leave(int index, int group)
{
    g_tabs[index].groups &= ~(1 << group);
    Redraw();
}

void Tabs_Merge(void)
{
    int i;
    for (i = 0; i < g_count; i++)
        g_tabs[i].groups = 1;
    Redraw();
}

/* the next tab on the active side, going step by step; -1 past the end */
static int Step(int index, int step)
{
    for (index += step; index >= 0 && index < g_count; index += step)
        if (Shows(index, g_side))
            return index;
    return -1;
}

int Tabs_Next(int index)
{
    int i = Step(index, 1);
    return i >= 0 ? i : Step(index, -1);
}

int Tabs_Cycle(int step)
{
    int i = Step(g_cur, step);
    if (i < 0)
        i = Step(step > 0 ? -1 : g_count, step);
    return i < 0 ? g_cur : i;
}

void Tabs_Redraw(void) { Redraw(); }

void Tabs_Rename(const wchar_t *path, const wchar_t *newPath)
{
    int i;
    for (i = 0; i < g_count; i++)
        if (Tabs_Under(g_tabs[i].path, path))
        {
            wchar_t moved[MAX_PATH];
            if (_snwprintf_s(moved, MAX_PATH, _TRUNCATE, L"%s%s", newPath, g_tabs[i].path + wcslen(path)) >= 0)
                wcscpy_s(g_tabs[i].path, MAX_PATH, moved);
            g_tabs[i].rev++; /* the backup stores the path */
        }
    Redraw();
}

int Tabs_Add(void)
{
    Tab *t;
    if (g_count >= TABS_MAX)
        return -1;
    t = &g_tabs[g_count];
    memset(t, 0, sizeof(*t));
    t->groups = 1 << g_side;
    t->doc = Sci(SCI_CREATEDOCUMENT, 0, 0);
    if (!t->doc)
        return -1;
    Redraw();
    return g_count++;
}

static void Remember(sptr_t doc);
static void Forget(sptr_t doc);

/* one step, so that no empty tab or second tab is ever painted */
void Tabs_MakeWelcome(void)
{
    Tab *t = &g_tabs[g_cur];
    sptr_t old = t->doc, doc = Sci(SCI_CREATEDOCUMENT, 0, 0);
    if (!doc)
        return;
    Browser_Close(t->web);
    memset(t, 0, sizeof(*t));
    t->doc = doc;
    t->groups = 1 << g_side;
    t->page = PAGE_WELCOME;
    Sci(SCI_SETDOCPOINTER, 0, doc);
    Sci(SCI_SETREADONLY, 1, 0);
    Forget(old);
    Sci(SCI_RELEASEDOCUMENT, 0, old);
    Remember(doc);
    g_hot = -1;
    Redraw();
}

static void Remember(sptr_t doc)
{
    if (g_navigating || (g_histCount && g_history[g_histPos] == doc))
        return;
    if (g_histCount)
        g_histPos++;
    if (g_histPos >= HISTORY)
    {
        memmove(g_history, g_history + 1, (HISTORY - 1) * sizeof(g_history[0]));
        g_histPos = HISTORY - 1;
    }
    g_history[g_histPos] = doc;
    g_histCount = g_histPos + 1; /* going somewhere new drops the forward list */
}

/* a closed document leaves the history */
static void Forget(sptr_t doc)
{
    int i, n = 0, pos = 0;
    for (i = 0; i < g_histCount; i++)
    {
        if (g_history[i] != doc && (!n || g_history[n - 1] != g_history[i]))
            g_history[n++] = g_history[i];
        if (i == g_histPos)
            pos = n - 1;
    }
    g_histCount = n;
    g_histPos = pos < 0 ? 0 : pos;
}

/* tab index one step back (-1) or forward (1), or -1 */
static int Neighbor(int step)
{
    int h = g_histPos + step, i;
    if (h < 0 || h >= g_histCount)
        return -1;
    for (i = 0; i < g_count; i++)
        if (g_tabs[i].doc == g_history[h])
            return i;
    return -1;
}

void Tabs_SaveView(void)
{
    Tab *t = &g_tabs[g_cur];
    t->anchor = Sci(SCI_GETANCHOR, 0, 0);
    t->caret = Sci(SCI_GETCURRENTPOS, 0, 0);
    t->top = Sci(SCI_GETFIRSTVISIBLELINE, 0, 0);
    t->xoffset = Sci(SCI_GETXOFFSET, 0, 0);
}

void Tabs_Select(int index)
{
    Tab *t;
    if (index < 0 || index >= g_count)
        return;
    Tabs_Join(index, g_side); /* opening a tab shows it on the active side */
    if (index == g_cur)
        return;
    Tabs_SaveView();

    g_cur = index;
    t = &g_tabs[g_cur];
    Sci(SCI_SETDOCPOINTER, 0, t->doc);
    Sci(SCI_SETSCROLLWIDTH, 1, 0);
    Sci(SCI_SETSEL, t->anchor, t->caret);
    Sci(SCI_SETFIRSTVISIBLELINE, t->top, 0);
    Sci(SCI_SETXOFFSET, t->xoffset, 0);
    Remember(t->doc);
    Redraw();
}

void Tabs_Remove(int index)
{
    if (index == g_cur || index < 0 || index >= g_count)
        return;
    Forget(g_tabs[index].doc);
    Browser_Close(g_tabs[index].web); /* 0 for other tabs: nothing happens */
    Sci(SCI_RELEASEDOCUMENT, 0, g_tabs[index].doc);
    memmove(&g_tabs[index], &g_tabs[index + 1], (g_count - index - 1) * sizeof(Tab));
    g_count--;
    if (g_cur > index)
        g_cur--;
    g_hot = -1;
    Redraw();
}

void Tabs_Update(const wchar_t *path, int bom, int modified)
{
    Tab *t = &g_tabs[g_cur];
    if (!g_count)
        return;
    wcscpy_s(t->path, MAX_PATH, path);
    t->bom = bom;
    t->modified = modified;
    Redraw();
}

static const wchar_t *NameOf(const Tab *t)
{
    const wchar_t *slash = wcsrchr(t->path, L'\\');
    return t->page == PAGE_WELCOME    ? L"ようこそ"
           : t->page == PAGE_SETTINGS ? L"設定"
           : t->page == PAGE_BROWSER  ? Browser_Title(t->web)
           : !t->path[0]              ? L"無題"
           : slash                    ? slash + 1
                                      : t->path;
}

/* width of tab i when long names are cut to cap */
static int Width(const int *w, int i, int cap)
{
    int keep = i == Cur() ? (w[i] < CUR_W ? w[i] : CUR_W) : 0;
    int cut = w[i] < cap ? w[i] : cap;
    return cut > keep ? cut : keep;
}

/* tab i covers x[i] .. x[i + 1]: as wide as its name, shrunk when they do not fit */
static void Positions(int *x)
{
    int w[TABS_MAX], i, room, cap;
    RECT r;
    SIZE size;
    HDC dc = GetDC(g_bar);
    HGDIOBJ old = SelectObject(dc, Ui_Font());

    for (i = 0; i < g_count; i++)
    {
        const wchar_t *name = NameOf(&g_tabs[i]);
        if (!Shows(i, g_group))
        {
            w[i] = 0;
            continue;
        }
        GetTextExtentPoint32W(dc, name, (int)wcslen(name), &size);
        w[i] = NAME_X + size.cx + 6 + CLOSE_W;
        if (w[i] > TAB_MAX_W)
            w[i] = TAB_MAX_W;
        if (w[i] < WIDE)
            w[i] = WIDE; /* a short name still gets an x */
    }
    SelectObject(dc, old);
    ReleaseDC(g_bar, dc);
    GetClientRect(g_bar, &r);
    room = r.right - NavW() - SplitW();
    /* cut only the long ones, down to a common limit */
    for (cap = TAB_MAX_W; cap > 1; cap--)
    {
        int used = 0;
        for (i = 0; i < g_count; i++)
            used += Width(w, i, cap);
        if (used <= room)
            break;
    }
    x[0] = NavW();
    for (i = 0; i < g_count; i++)
        x[i + 1] = x[i] + Width(w, i, cap);
}

static int OnSplit(LPARAM lp)
{
    RECT r;
    int x = GET_X_LPARAM(lp);
    GetClientRect(g_bar, &r);
    return x >= r.right - SplitW() && x < r.right;
}

static int TabAt(LPARAM lp, int *onClose)
{
    int x[TABS_MAX + 1], mx = GET_X_LPARAM(lp), i;
    Positions(x);
    if (OnSplit(lp))
        return -1;
    for (i = 0; i < g_count; i++)
        if (mx >= x[i] && mx < x[i + 1])
        {
            *onClose = Closable(i) && x[i + 1] - x[i] >= WIDE && mx >= x[i + 1] - CLOSE_W;
            return i;
        }
    return -1;
}

/* the current tab shows the run mark in place of its icon */
static int HasRun(int i, int w)
{
    return g_group == g_side && i == g_cur && w >= WIDE && !g_tabs[i].page && Run_Can(g_tabs[i].path);
}

/* the mark is a button */
static int OnRun(LPARAM lp)
{
    int x[TABS_MAX + 1], mx = GET_X_LPARAM(lp), onClose, i = TabAt(lp, &onClose);
    if (i < 0)
        return 0;
    Positions(x);
    return HasRun(i, x[i + 1] - x[i]) && mx >= x[i] + ICON_X - 2 && mx < x[i] + NAME_X - 2;
}

static int NavAt(LPARAM lp)
{
    int x = GET_X_LPARAM(lp);
    return g_group || x < 0 || x >= NAV_W ? 0 : x < NAV_W / 2 ? -1
                                                              : 1;
}

static void Fill(HDC dc, const RECT *r, COLORREF color)
{
    SetDCBrushColor(dc, color);
    FillRect(dc, r, (HBRUSH)GetStockObject(DC_BRUSH));
}

/* a smooth quarter circle in the size x size square at left, top: the circle
   around (cx, cy) has the color inside, the rest of the square has outside */
static void Corner(HDC dc, int left, int top, int size, int cx, int cy, COLORREF inside, COLORREF outside)
{
    int x, y;
    for (y = top; y < top + size; y++)
        for (x = left; x < left + size; x++)
        {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            float a = size - sqrtf(dx * dx + dy * dy) + 0.5f;
            a = a < 0 ? 0 : a > 1 ? 1
                                  : a;
            SetPixelV(dc, x, y, RAW_RGB(GetRValue(inside) * a + GetRValue(outside) * (1 - a) + 0.5f, GetGValue(inside) * a + GetGValue(outside) * (1 - a) + 0.5f, GetBValue(inside) * a + GetBValue(outside) * (1 - a) + 0.5f));
        }
}

/* a tab with rounded top corners; in the modern theme, a floating pill */
static void TabShape(HDC dc, const RECT *r, COLORREF color)
{
    if (Theme_Dark(0) && !Theme_Dark(1))
    {
        RECT p = {r->left + 2, r->top + 4, r->right - 2, r->bottom - 4};
        int k;
        Fill(dc, &p, color);
        for (k = 0; k < 4; k++)
        {
            int left = k & 1 ? p.right - ROUND : p.left, top = k & 2 ? p.bottom - ROUND : p.top;
            Corner(dc, left, top, ROUND, k & 1 ? left : left + ROUND, k & 2 ? top : top + ROUND, color, STRIP);
        }
        return;
    }
    Fill(dc, r, color);
    Corner(dc, r->left, r->top, ROUND, r->left + ROUND, r->top + ROUND, color, STRIP);
    Corner(dc, r->right - ROUND, r->top, ROUND, r->right - ROUND, r->top + ROUND, color, STRIP);
}

/* icon font for the marks */
static HFONT IconFont(void)
{
    static HFONT font;
    if (!font)
        font = CreateFontW(-12, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                           0, 0, CLEARTYPE_QUALITY, 0, L"Segoe MDL2 Assets");
    return font;
}

/* a single letter is drawn larger */
static HFONT LetterFont(void)
{
    static HFONT font;
    if (!font)
        font = CreateFontW(-14, 0, 0, 0, FW_BLACK, 0, 0, 0, DEFAULT_CHARSET,
                           0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    return font;
}

/* small letters used as file type icons */
static HFONT MarkFont(void)
{
    static HFONT font;
    if (!font)
        font = CreateFontW(-11, 0, 0, 0, FW_BLACK, 0, 0, 0, DEFAULT_CHARSET,
                           0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    return font;
}

/* a plain branch: a trunk, a side line and three dots */
static void BranchIcon(HDC dc, const RECT *r, COLORREF color)
{
    static const POINT dot[3] = {{-3, -4}, {-3, 4}, {3, -2}};
    int x = (r->left + r->right) / 2, y = (r->top + r->bottom) / 2, i;
    int saved = SaveDC(dc);

    SelectObject(dc, GetStockObject(DC_PEN));
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCPenColor(dc, color);
    SetDCBrushColor(dc, color);
    MoveToEx(dc, x - 3, y - 4, NULL);
    LineTo(dc, x - 3, y + 4);
    MoveToEx(dc, x + 3, y - 2, NULL);
    LineTo(dc, x - 3, y + 3);
    for (i = 0; i < 3; i++)
        Ellipse(dc, x + dot[i].x - 2, y + dot[i].y - 2, x + dot[i].x + 2, y + dot[i].y + 2);
    RestoreDC(dc, saved);
}

/* a thick down arrow: a 3 pixel shaft and a pointed head, row by row */
static void ArrowIcon(HDC dc, const RECT *r, COLORREF color)
{
    int x = (r->left + r->right) / 2, y = (r->top + r->bottom) / 2, i;
    HBRUSH brush = (HBRUSH)GetStockObject(DC_BRUSH);
    COLORREF before = SetDCBrushColor(dc, color);
    RECT part = {x - 1, y - 5, x + 2, y + 1};

    FillRect(dc, &part, brush);
    for (i = 0; i < 5; i++)
    {
        SetRect(&part, x - 4 + i, y + 1 + i, x + 5 - i, y + 2 + i);
        FillRect(dc, &part, brush);
    }
    SetDCBrushColor(dc, before);
}

void Tabs_FileIcon(HDC dc, const wchar_t *path, RECT *r)
{
    static const struct
    {
        const wchar_t *ext, *mark;
        COLORREF color;
    } marks[] = {
        {L".c", L"C", RAW_RGB(81, 154, 186)},
        {L".h", L"C", RAW_RGB(160, 116, 196)},
        {L".cpp", L"C+", RAW_RGB(232, 106, 146)},
        {L".hpp", L"C+", RAW_RGB(160, 116, 196)},
        {L".cs", L"C#", RAW_RGB(106, 190, 120)},
        {L".py", L"Py", RAW_RGB(86, 156, 230)},
        {L".js", L"JS", RAW_RGB(229, 196, 83)},
        {L".mjs", L"JS", RAW_RGB(229, 196, 83)},
        {L".jsx", L"JS", RAW_RGB(229, 196, 83)},
        {L".ts", L"TS", RAW_RGB(74, 144, 217)},
        {L".tsx", L"TS", RAW_RGB(74, 144, 217)},
        {L".html", L"<>", RAW_RGB(230, 125, 60)},
        {L".htm", L"<>", RAW_RGB(230, 125, 60)},
        {L".xml", L"<>", RAW_RGB(230, 125, 60)},
        {L".svg", L"<>", RAW_RGB(230, 125, 60)},
        {L".css", L"#", RAW_RGB(184, 120, 220)},
        {L".scss", L"#", RAW_RGB(184, 120, 220)},
        {L".less", L"#", RAW_RGB(184, 120, 220)},
        {L".json", L"{}", RAW_RGB(212, 168, 75)},
        {L".md", L" ", RAW_RGB(66, 150, 245)}, /* a blue down arrow, drawn by ArrowIcon */
        {L".markdown", L" ", RAW_RGB(66, 150, 245)},
        {L".java", L"J", RAW_RGB(224, 108, 90)},
        {L".go", L"Go", RAW_RGB(80, 200, 220)},
        {L".rs", L"Rs", RAW_RGB(222, 145, 100)},
        {L".sql", L"DB", RAW_RGB(220, 130, 170)},
        {L".bat", L">_", RAW_RGB(130, 175, 60)},
        {L".cmd", L">_", RAW_RGB(130, 175, 60)},
        {L".ps1", L">_", RAW_RGB(130, 175, 60)},
        {L".php", L"P", RAW_RGB(170, 130, 220)},
        {L".sh", L"$", RAW_RGB(130, 175, 60)},
        {L".bash", L"$", RAW_RGB(130, 175, 60)},
        {L".rb", L"Rb", RAW_RGB(224, 90, 90)},
        {L".lua", L"Lu", RAW_RGB(90, 110, 220)},
        {L".kt", L"Kt", RAW_RGB(200, 100, 190)},
        {L".kts", L"Kt", RAW_RGB(200, 100, 190)},
        {L".swift", L"Sw", RAW_RGB(240, 135, 60)},
        {L".dart", L"Dt", RAW_RGB(80, 200, 220)},
        {L".vue", L"V", RAW_RGB(90, 190, 130)},
        {L".svelte", L"S", RAW_RGB(240, 100, 60)},
        {L".astro", L"A", RAW_RGB(240, 100, 60)},
        {L"Dockerfile", L"Dk", RAW_RGB(70, 150, 230)},
        {L"Makefile", L"Mk", RAW_RGB(185, 140, 100)},
        {L".mk", L"Mk", RAW_RGB(185, 140, 100)},
        {L"CMakeLists.txt", L"Cm", RAW_RGB(150, 150, 150)},
        {L".cmake", L"Cm", RAW_RGB(150, 150, 150)},
        {L".env", L"\x2699", RAW_RGB(150, 150, 150)},
        {L".gitignore", L"", RAW_RGB(230, 110, 70)}, /* drawn by BranchIcon */
        {L".properties", L"\x2699", RAW_RGB(150, 150, 150)},
        {L".r", L"R", RAW_RGB(86, 156, 230)},
        {L".pl", L"Pl", RAW_RGB(100, 120, 200)},
        {L".pm", L"Pl", RAW_RGB(100, 120, 200)},
        {L".zig", L"Z", RAW_RGB(240, 160, 60)},
        {L".asm", L"As", RAW_RGB(150, 150, 150)},
        {L".s", L"As", RAW_RGB(150, 150, 150)},
        {L".hs", L"Hs", RAW_RGB(160, 116, 196)},
        {L".jsonl", L"{}", RAW_RGB(212, 168, 75)},
        {L".ndjson", L"{}", RAW_RGB(212, 168, 75)},
        {L".csv", L",", RAW_RGB(106, 190, 120)},
        {L".tsv", L",", RAW_RGB(106, 190, 120)},
        {L".graphql", L"GQ", RAW_RGB(220, 90, 170)},
        {L".gql", L"GQ", RAW_RGB(220, 90, 170)},
        {L".proto", L"Pb", RAW_RGB(80, 200, 220)},
        {L".log", L"\x2261", RAW_RGB(150, 150, 150)},
    };
    const wchar_t *ext = wcsrchr(path, L'.'), *mark = NULL;
    COLORREF before = GetTextColor(dc), color = before;
    int i;

    for (i = 0; i < ARRAYSIZE(marks); i++) /* an extension, or a whole file name */
    {
        const wchar_t *file = wcsrchr(path, L'\\'), *part = marks[i].ext[0] == L'.' ? ext : file ? file + 1
                                                                                                 : path;
        if (part && !_wcsicmp(part, marks[i].ext))
        {
            mark = marks[i].mark;
            color = Theme_Color(marks[i].color, 0);
            if (marks[i].ext[0] != L'.')
                break;
        }
    }
    if (!mark && Image_IsImage(path) && !Image_IsUnreadable(path))
        color = RGB(197, 134, 192);
    if (mark && !mark[0])
    {
        BranchIcon(dc, r, color);
        return;
    }
    if (mark && mark[0] == L' ')
    {
        ArrowIcon(dc, r, color);
        return;
    }
    SetTextColor(dc, color); /* other files keep the caller's color */
    SelectObject(dc, !mark ? IconFont() : mark[1] ? MarkFont()
                                                  : LetterFont());
    if (!mark)
        mark = Image_IsImage(path) && !Image_IsUnreadable(path) ? L"\xEB9F" : L"\xE7C3"; /* picture, page */
    if (ext && !_wcsicmp(ext, L".ico"))
    {
        mark = L"\xE735"; /* star */
        SetTextColor(dc, RGB(203, 203, 65));
    }
    DrawTextW(dc, mark, -1, r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, Ui_Font());
    SetTextColor(dc, before);
}

static void Paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC screen = BeginPaint(hwnd, &ps), dc = CreateCompatibleDC(screen);
    RECT all, r, part;
    HBITMAP bmp;
    HGDIOBJ oldBmp, oldFont;
    int i, x[TABS_MAX + 1], cur, hot;

    Positions(x);
    cur = Cur();
    hot = g_hotBar == hwnd ? g_hot : -1;
    GetClientRect(hwnd, &all);
    bmp = CreateCompatibleBitmap(screen, all.right, all.bottom);
    oldBmp = SelectObject(dc, bmp);
    oldFont = SelectObject(dc, Ui_Font());
    Fill(dc, &all, STRIP);
    SetBkMode(dc, TRANSPARENT);

    /* back and forward */
    SelectObject(dc, IconFont());
    for (i = 0; i < 2 && !g_group; i++)
    {
        int step = i ? 1 : -1, can = Neighbor(step) >= 0;
        SetRect(&r, i * NAV_W / 2 + 2, 4, (i + 1) * NAV_W / 2 - 2, all.bottom - 5);
        if (can && g_hotNav == step && g_hotBar == hwnd)
            Fill(dc, &r, RGB(52, 57, 69));
        SetTextColor(dc, can ? RGB(190, 194, 204) : RGB(78, 82, 94));
        DrawTextW(dc, i ? L"\xE72A" : L"\xE72B", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    SelectObject(dc, Ui_Font());

    for (i = 0; i < g_count; i++)
    {
        const Tab *t = &g_tabs[i];
        int w = x[i + 1] - x[i], wide = w >= WIDE;
        COLORREF text = i != cur            ? RGB(145, 149, 160)
                        : g_group == g_side ? RGB(255, 255, 255)
                                            : RGB(190, 194, 204);
        if (!w)
            continue; /* on the other side only */
        if (i == cur)
            text = Theme_Color(g_group == g_side ? RAW_RGB(255, 255, 255) : RAW_RGB(190, 194, 204), 1);

        /* the current tab joins the editor */
        SetRect(&r, x[i], 0, x[i + 1], all.bottom);
        if (i == cur || i == hot)
            TabShape(dc, &r, i == cur ? ACTIVE : HOVER);
        /* a short line between two plain tabs */
        if (i != cur && i != hot && i + 1 != cur && i + 1 != hot)
        {
            SetRect(&part, x[i + 1] - 1, 8, x[i + 1], all.bottom - 8);
            Fill(dc, &part, EDGE);
        }

        SetRect(&part, r.left + (wide ? ICON_X : 4), 5, r.left + (wide ? NAME_X - 4 : 22), all.bottom - 5);
        SetTextColor(dc, text);
        if (HasRun(i, w))
        {
            int running = Run_IsRunning(t->path);
            if (g_hotRun && g_hotBar == hwnd)
                Fill(dc, &part, Theme_Color(RAW_RGB(62, 68, 80), i == cur));
            SetTextColor(dc, running ? RGB(224, 90, 90) : RGB(0x82, 0xaf, 0x3c));
            SelectObject(dc, IconFont());
            DrawTextW(dc, running ? L"\xE73B" : L"\xF5B0", -1, &part, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dc, Ui_Font());
        }
        else if (!wide && t->modified)
            DrawTextW(dc, L"●", -1, &part, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        else if (w >= 50 && t->page)
        {
            SelectObject(dc, IconFont());
            DrawTextW(dc,
                      t->page == PAGE_SETTINGS  ? L"\xE713"
                      : t->page == PAGE_BROWSER ? L"\xE774"
                                                : L"\xE80F",
                      -1, &part, DT_CENTER | DT_VCENTER | DT_SINGLELINE); /* gear, globe, home */
            SelectObject(dc, Ui_Font());
        }
        else if (w >= 50)
            Tabs_FileIcon(dc, t->path, &part);

        SetTextColor(dc, Git_State(t->path) ? Git_Color(Git_State(t->path)) : text);
        SetRect(&part, r.left + (wide ? NAME_X : w >= 50 ? 26
                                                         : 4),
                0, r.right - (wide ? CLOSE_W : 2), all.bottom);
        DrawTextW(dc, NameOf(t), -1, &part, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

        /* M or U where the x is, unless the dot or the x is there */
        if (wide && !t->modified && i != hot && Git_State(t->path))
        {
            SetRect(&part, r.right - CLOSE_W + 2, 0, r.right - 4, all.bottom);
            DrawTextW(dc, Git_Letter(Git_State(t->path)), -1, &part,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }

        /* unsaved: a dot where the x is, until the mouse is over the tab */
        if (wide && t->modified && i != hot)
        {
            SetRect(&part, r.right - CLOSE_W + 2, 0, r.right - 4, all.bottom);
            SetTextColor(dc, i == cur ? text : RGB(255, 255, 255));
            DrawTextW(dc, L"●", -1, &part, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        if (wide && i == hot && Closable(i))
        {
            SetRect(&part, r.right - CLOSE_W + 2, 6, r.right - 4, all.bottom - 6);
            if (g_hotClose)
                Fill(dc, &part, Theme_Color(RAW_RGB(72, 78, 92), i == cur));
            SelectObject(dc, IconFont());
            DrawTextW(dc, L"\xE711", -1, &part, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dc, Ui_Font()); /* for the next tab name */
        }
    }
    if (cur >= 0 && !(Theme_Dark(0) && !Theme_Dark(1))) /* last, over the neighbors */
    {
        int l = x[cur], e = x[cur + 1], y = all.bottom - FLARE;
        Corner(dc, l - FLARE, y, FLARE, l - FLARE, y,
               cur > 0 && hot == cur - 1 ? HOVER : STRIP, ACTIVE);
        Corner(dc, e, y, FLARE, e + FLARE, y,
               cur + 1 < g_count && hot == cur + 1 ? HOVER : STRIP, ACTIVE);
    }
    if (SplitW())
    {
        /* split editor: a box divided in two */
        int left = all.right - SPLIT_W + 6, top = 5;
        HGDIOBJ pen = SelectObject(dc, GetStockObject(DC_PEN)), brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
        SetRect(&part, all.right - SPLIT_W, 0, all.right, all.bottom);
        Fill(dc, &part, STRIP);
        SetRect(&part, left, top, left + 22, top + 20);
        if (g_hotSplit && g_hotBar == hwnd)
            Fill(dc, &part, RGB(52, 57, 69));
        SetDCPenColor(dc, RGB(190, 194, 204));
        SelectObject(dc, GetStockObject(NULL_BRUSH));
        RoundRect(dc, left + 4, top + 4, left + 18, top + 17, 3, 3);
        MoveToEx(dc, left + 11, top + 4, NULL);
        LineTo(dc, left + 11, top + 17);
        SelectObject(dc, pen);
        SelectObject(dc, brush);
    }
    BitBlt(screen, 0, 0, all.right, all.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
    EndPaint(hwnd, &ps);
}

/* move the current tab once the mouse passes the middle of a neighbor */
static void Drag(int mx)
{
    int x[TABS_MAX + 1], to;
    Tab moved;
    if (!g_moving && abs(mx - g_pressX) < GetSystemMetrics(SM_CXDRAG))
        return;
    g_moving = 1;
    for (;;)
    {
        Positions(x);
        int next = Step(g_cur, 1), prev = Step(g_cur, -1);
        if (next >= 0 && mx > (x[next] + x[next + 1]) / 2)
            to = next;
        else if (prev >= 0 && mx < (x[prev] + x[prev + 1]) / 2)
            to = prev;
        else
            return;
        moved = g_tabs[g_cur];
        g_tabs[g_cur] = g_tabs[to];
        g_tabs[to] = moved;
        g_cur = g_hot = to;
        Redraw();
    }
}

static LRESULT CALLBACK BarProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    int i, onClose = 0;
    Use(hwnd);
    switch (msg)
    {
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE:
    {
        TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&track);
        if (g_press && (wp & MK_LBUTTON))
        {
            Drag(GET_X_LPARAM(lp));
            return 0;
        }
        i = TabAt(lp, &onClose);
        if (hwnd != g_hotBar || i != g_hot || onClose != g_hotClose || OnRun(lp) != g_hotRun || NavAt(lp) != g_hotNav || OnSplit(lp) != g_hotSplit)
        {
            g_hotBar = hwnd;
            g_hotNav = NavAt(lp);
            g_hotRun = OnRun(lp);
            g_hotSplit = OnSplit(lp);
            g_hot = i;
            g_hotClose = onClose;
            Redraw();
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        g_hot = -1;
        g_hotRun = 0;
        g_hotNav = 0;
        g_hotSplit = 0;
        Redraw();
        return 0;
    case WM_LBUTTONDBLCLK:
    case WM_LBUTTONDOWN:
        if (NavAt(lp))
        {
            int step = NavAt(lp), to = Neighbor(step);
            if (to >= 0)
            {
                SendMessageW(g_main, WM_APP_GROUP, 0, 0);
                g_navigating = 1;
                g_histPos += step;
                SendMessageW(g_main, WM_APP_TAB, to, 0);
                g_navigating = 0;
                Redraw();
            }
            return 0;
        }
        if (OnSplit(lp))
        {
            SendMessageW(g_main, WM_APP_SPLIT, 0, 0);
            return 0;
        }
        if (OnRun(lp))
        {
            SendMessageW(g_main, WM_APP_RUN, 0, 0);
            return 0;
        }
        i = TabAt(lp, &onClose);
        if (i >= 0)
        {
            SendMessageW(g_main, WM_APP_GROUP, g_group, 0);
            Use(hwnd); /* painting may have switched bars */
            SendMessageW(g_main, WM_APP_TAB, i, onClose);
            Use(hwnd);
            if (!onClose)
            {
                g_press = 1;
                g_moving = 0;
                g_pressX = GET_X_LPARAM(lp);
                SetCapture(hwnd);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_press)
            ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        g_press = 0;
        return 0;
    case WM_MBUTTONUP:
        i = TabAt(lp, &onClose);
        if (i >= 0)
        {
            SendMessageW(g_main, WM_APP_GROUP, g_group, 0);
            SendMessageW(g_main, WM_APP_TAB, i, 1);
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void Tabs_Create(HWND main, HWND edit, HINSTANCE inst)
{
    WNDCLASSW wc = {0};
    g_main = main;
    g_edit = edit;
    wc.style = CS_DBLCLKS; /* quick clicks on the arrows all count */
    wc.lpfnWndProc = BarProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"PromEditorTabs";
    RegisterClassW(&wc);
    for (int i = 0; i < 2; i++)
        g_bars[i] = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD,
                                    0, 0, 0, 0, main, NULL, inst, NULL);
    Use(g_bars[0]);
    /* the first tab owns the document the editor started with */
    g_tabs[0].doc = Sci(SCI_GETDOCPOINTER, 0, 0);
    Sci(SCI_ADDREFDOCUMENT, 0, g_tabs[0].doc);
    g_tabs[0].groups = 1;
    g_tabs[0].page = PAGE_WELCOME;
    g_count = 1;
    Remember(g_tabs[0].doc);
}

void Tabs_Move(int group, int x, int y, int width)
{
    ShowWindow(g_bars[group], width > 0 ? SW_SHOW : SW_HIDE);
    MoveWindow(g_bars[group], x, y, width, TABS_H, TRUE);
    Redraw(); /* the tab widths follow the bar width */
}