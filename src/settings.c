/* the settings page, remembered in %APPDATA%\\PromEditor\\settings.ini */
#include <windows.h>
#include <windowsx.h>
#include <stdio.h>
#include <stdlib.h>
#include "settings.h"
#include "ui.h"
#define THEME_AREA 1
#include "theme.h"

#include <math.h>
#include <dwmapi.h>

#define BACK RGB(18, 20, 24) /* the editor's color */
#define ROWS 8
#define MARGIN 32
#define MIN_W 300
#define MAX_W 680 /* one readable column */
#define HEAD_H 104
#define CARD_HEAD 36 /* a section's name, above its card */
#define GAP 24
#define ROW_H 64
#define BTN_W 34
#define STEP_W 128
#define SWITCH_W 46
#define SWITCH_H 26
#define THEME_H 118
#define ANIM_MS 160.0f
#define ENGINE_H 52

/* grays only: the first for light pages, the second for the dark theme */
#define INK(light, dark) (Theme_Dark(1) ? RAW_RGB(dark, dark, dark) : RAW_RGB(light, light, light))

static HWND g_main, g_view;
static HFONT g_title, g_bold, g_small;
static Prefs g_prefs = {14, 4, 1, 1, 1, THEME_DARK, 1, 0, ENGINE_GOOGLE, 1};
static RECT g_cards[6], g_rows[ROWS];
static int g_hot = -1, g_scroll, g_content;
static int g_target;      /* where the scroll is gliding to */
static double g_frame;    /* when the last step was taken */
static void Redraw(void); /* also drops the picture cached for scrolling */
static float g_knob[ROWS];
static HFONT g_name;
static int IniPath(wchar_t *path, int createDir);
static void Text(HDC dc, HFONT font, COLORREF color, const wchar_t *s, RECT r, UINT flags);
static void Round(HDC dc, const RECT *r, int radius, COLORREF fill, COLORREF border);

#define KEY_H 44
#define MAX_KEYS 64
static ACCEL *g_keys, g_defaults[MAX_KEYS];
static int g_keyCount, g_shown, g_recording = -1; /* g_shown is the row "reset" */
static const WORD *g_ids;
static const wchar_t *const *g_keyNames;
static wchar_t g_warn[96];

static RECT KeyRow(int i)
{
    const RECT *c = &g_cards[4];
    RECT r = {c->left + 6, c->top + 4 + i * KEY_H, c->right - 6, c->top + 4 + (i + 1) * KEY_H};
    return r;
}

static const ACCEL *Find(WORD id)
{
    int i;
    for (i = 0; i < g_keyCount; i++)
        if (g_keys[i].cmd == id)
            return &g_keys[i];
    return NULL;
}

static void Assign(WORD id, BYTE virt, WORD key)
{
    int i;
    for (i = 0; i < g_keyCount; i++)
        if (g_keys[i].cmd == id)
        {
            g_keys[i].fVirt = virt;
            g_keys[i].key = key;
        }
}

void Settings_KeyText(WORD id, wchar_t *out, int size)
{
    const ACCEL *a = Find(id);
    wchar_t name[32] = L"";
    UINT scan;
    out[0] = 0;
    if (!a)
        return;
    scan = MapVirtualKeyW(a->key, MAPVK_VK_TO_VSC) << 16;
    if (a->key >= VK_PRIOR && a->key <= VK_DELETE)
        scan |= 1 << 24; /* not the number pad */
    GetKeyNameTextW(scan, name, ARRAYSIZE(name));
    swprintf_s(out, size, L"%s%s%s%s", a->fVirt & FCONTROL ? L"Ctrl+" : L"",
               a->fVirt & FSHIFT ? L"Shift+" : L"", a->fVirt & FALT ? L"Alt+" : L"", name);
}

void Settings_SetKeys(ACCEL *keys, int count, const WORD *ids, const wchar_t *const *names, int shown)
{
    wchar_t path[MAX_PATH], id[16];
    int i;
    g_keys = keys;
    g_keyCount = count > MAX_KEYS ? MAX_KEYS : count;
    g_ids = ids;
    g_keyNames = names;
    g_shown = shown;
    CopyMemory(g_defaults, keys, g_keyCount * sizeof(ACCEL));
    if (!IniPath(path, 0))
        return;
    for (i = 0; i < shown; i++)
    {
        UINT v;
        swprintf_s(id, ARRAYSIZE(id), L"%u", ids[i]);
        v = GetPrivateProfileIntW(L"keys", id, 0, path);
        if (v)
            Assign(ids[i], (BYTE)(v >> 16), (WORD)v);
    }
}

static void KeysChanged(void)
{
    wchar_t path[MAX_PATH], id[16], value[16];
    int i;
    if (IniPath(path, 1))
        for (i = 0; i < g_shown; i++)
        {
            const ACCEL *a = Find(g_ids[i]);
            if (!a)
                continue;
            swprintf_s(id, ARRAYSIZE(id), L"%u", g_ids[i]);
            swprintf_s(value, ARRAYSIZE(value), L"%u", (UINT)a->fVirt << 16 | a->key);
            WritePrivateProfileStringW(L"keys", id, value, path);
        }
    SendMessageW(g_main, WM_APP_KEYS, 0, 0);
}

int Settings_Recording(const MSG *msg)
{
    return g_recording >= 0 && msg->hwnd == g_view && IsWindowVisible(g_view) &&
           (msg->message == WM_KEYDOWN || msg->message == WM_SYSKEYDOWN);
}

static void Record(WORD key)
{
    BYTE virt = FVIRTKEY;
    int i;
    if (key == VK_CONTROL || key == VK_SHIFT || key == VK_MENU || key == VK_LWIN || key == VK_PROCESSKEY)
        return; /* wait for the key itself */
    virt |= GetKeyState(VK_CONTROL) < 0 ? FCONTROL : 0;
    virt |= GetKeyState(VK_SHIFT) < 0 ? FSHIFT : 0;
    virt |= GetKeyState(VK_MENU) < 0 ? FALT : 0;
    g_warn[0] = 0;
    if (key != VK_ESCAPE)
    {
        if (!(virt & (FCONTROL | FALT)) && (key < VK_F1 || key > VK_F24))
            wcscpy_s(g_warn, ARRAYSIZE(g_warn), L"Ctrl か Alt を組み合わせるか、F キーを使ってください");
        else if (virt == (FVIRTKEY | FCONTROL) && wcschr(L"ACVXYZ", key))
            wcscpy_s(g_warn, ARRAYSIZE(g_warn), L"コピーや元に戻すなどの編集キーは使えません");
        else
        {
            for (i = 0; i < g_keyCount; i++)
                if (g_keys[i].cmd != g_ids[g_recording] && g_keys[i].key == key && g_keys[i].fVirt == virt)
                    break;
            if (i < g_keyCount)
                wcscpy_s(g_warn, ARRAYSIZE(g_warn), L"そのキーは別の操作で使われています");
            else
            {
                Assign(g_ids[g_recording], virt, key);
                KeysChanged();
            }
        }
        if (g_warn[0])
        {
            Redraw();
            return; /* still waiting */
        }
    }
    g_recording = -1;
    Redraw();
}

static void KeyRows(HDC dc)
{
    int i;
    RECT r = g_cards[4];
    Round(dc, &r, 14, BACK, INK(228, 48));
    SetRect(&r, r.left + 2, r.top - CARD_HEAD, r.right, r.top - 6);
    Text(dc, g_bold, INK(20, 235), L"ショートカット", r, DT_LEFT);
    Text(dc, g_small, INK(120, 140), g_warn[0] ? g_warn : L"キーをクリックして変更(Esc で中止)", r, DT_RIGHT);
    for (i = 0; i <= g_shown; i++)
    {
        RECT row = KeyRow(i), chip;
        wchar_t text[64];
        if (i)
        {
            SetRect(&r, row.left + 14, row.top, row.right - 14, row.top + 1);
            SetDCBrushColor(dc, INK(238, 38));
            FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
        }
        SetRect(&r, row.left + 14, row.top, row.right - 200, row.bottom);
        if (i == g_shown)
        {
            Text(dc, g_bold, INK(20, 235), L"すべて初期設定に戻す", r, DT_LEFT);
            break;
        }
        Text(dc, g_name, INK(20, 235), g_keyNames[i], r, DT_LEFT | DT_END_ELLIPSIS);
        SetRect(&chip, row.right - 190, row.top + 8, row.right - 14, row.bottom - 8);
        Round(dc, &chip, 8, i == g_recording ? INK(20, 235) : INK(243, 34), i == g_recording ? INK(20, 235) : INK(243, 34));
        Settings_KeyText(g_ids[i], text, ARRAYSIZE(text));
        Text(dc, g_small, i == g_recording ? INK(255, 20) : INK(20, 235),
             i == g_recording ? L"キーを押してください" : text, chip, DT_CENTER);
    }
}

Prefs *Settings_Get(void) { return &g_prefs; }

static int IniPath(wchar_t *path, int createDir)
{
    wchar_t base[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"APPDATA", base, MAX_PATH);
    if (!n || n >= MAX_PATH)
        return 0;
    swprintf_s(path, MAX_PATH, L"%s\\PromEditor", base);
    if (createDir)
        CreateDirectoryW(path, NULL);
    wcscat_s(path, MAX_PATH, L"\\settings.ini");
    return 1;
}

static int Read(const wchar_t *path, const wchar_t *key, int fallback)
{
    return (int)GetPrivateProfileIntW(L"editor", key, fallback, path);
}

static void Write(const wchar_t *path, const wchar_t *key, int value)
{
    wchar_t text[16];
    swprintf_s(text, ARRAYSIZE(text), L"%d", value);
    WritePrivateProfileStringW(L"editor", key, text, path);
}

void Settings_Load(void)
{
    wchar_t path[MAX_PATH];
    if (!IniPath(path, 0))
        return;
    g_prefs.fontPx = Read(path, L"fontPx", 14);
    if (g_prefs.fontPx < 10 || g_prefs.fontPx > 28)
        g_prefs.fontPx = 14;
    g_prefs.tabWidth = Read(path, L"tabWidth", 4);
    if (g_prefs.tabWidth != 2 && g_prefs.tabWidth != 8)
        g_prefs.tabWidth = 4;
    g_prefs.lineNumbers = Read(path, L"lineNumbers", 1) != 0;
    g_prefs.caretLine = Read(path, L"caretLine", 1) != 0;
    g_prefs.trimOnSave = Read(path, L"trimOnSave", 1) != 0;
    g_prefs.wordWrap = Read(path, L"wordWrap", 0) != 0;
    g_prefs.confirmOverwrite = Read(path, L"confirmOverwrite", 1) != 0;
    g_prefs.theme = Read(path, L"theme", THEME_DARK);
    if (g_prefs.theme < THEME_LIGHT || g_prefs.theme > THEME_MODERN)
        g_prefs.theme = THEME_DARK;
    g_prefs.engine = Read(path, L"engine", ENGINE_GOOGLE);
    if (g_prefs.engine < 0 || g_prefs.engine >= ENGINES)
        g_prefs.engine = ENGINE_GOOGLE;
}

static void Save(void)
{
    wchar_t path[MAX_PATH];
    if (!IniPath(path, 1))
        return;
    Write(path, L"fontPx", g_prefs.fontPx);
    Write(path, L"tabWidth", g_prefs.tabWidth);
    Write(path, L"lineNumbers", g_prefs.lineNumbers);
    Write(path, L"caretLine", g_prefs.caretLine);
    Write(path, L"trimOnSave", g_prefs.trimOnSave);
    Write(path, L"wordWrap", g_prefs.wordWrap);
    Write(path, L"confirmOverwrite", g_prefs.confirmOverwrite);
    Write(path, L"theme", g_prefs.theme);
    Write(path, L"engine", g_prefs.engine);
}

/* the whole page is drawn once and then only copied, until something changes */
static HDC g_cacheDC;
static HBITMAP g_cacheBmp, g_cacheOld;

static void DropCache(void)
{
    if (!g_cacheDC)
        return;
    SelectObject(g_cacheDC, g_cacheOld);
    DeleteObject(g_cacheBmp);
    DeleteDC(g_cacheDC);
    g_cacheDC = NULL;
}

static void Redraw(void)
{
    DropCache();
    InvalidateRect(g_view, NULL, FALSE);
}

/* one centered column: theme, preview, editor, saving */
static void Arrange(void)
{
    static const int order[4] = {3, 2, 0, 1};
    RECT all;
    int width, left, i, y;
    GetClientRect(g_view, &all);
    width = all.right - 2 * MARGIN;
    width = width > MAX_W ? MAX_W : width < MIN_W ? MIN_W
                                                  : width;
    left = (all.right - width) / 2;
    left = left < 8 ? 8 : left;
    y = HEAD_H - g_scroll;
    for (i = 0; i < 4; i++)
    {
        int c = order[i];
        int h = c == 3 ? THEME_H : c == 2 ? 6 * (g_prefs.fontPx + 8) + 32
                                          : (c ? ROWS - 4 : 4) * ROW_H + 8;
        SetRect(&g_cards[c], left, y + CARD_HEAD, left + width, y + CARD_HEAD + h);
        y = g_cards[c].bottom + GAP;
    }
    for (i = 0; i < ROWS; i++)
    {
        const RECT *c = &g_cards[i >= 4];
        int top = c->top + 4 + (i < 4 ? i : i - 4) * ROW_H;
        SetRect(&g_rows[i], c->left + 6, top, c->right - 6, top + ROW_H);
    }
    SetRect(&g_cards[5], left, y + CARD_HEAD, left + width, y + CARD_HEAD + ENGINE_H);
    y = g_cards[5].bottom + GAP;
    SetRect(&g_cards[4], left, y + CARD_HEAD, left + width, y + CARD_HEAD + (g_shown + 1) * KEY_H + 8);
    g_content = g_cards[4].bottom + g_scroll + MARGIN;
}

/* one of the three theme tiles */
static RECT Tile(int i)
{
    const RECT *c = &g_cards[3];
    int w = (c->right - c->left - 24) / 3, x = c->left + i * (w + 12);
    RECT r;
    SetRect(&r, x, c->top, x + w, c->bottom);
    return r;
}

/* rows 0 and 1: part 0 is "-", 1 is "+"; the others have one switch */
static RECT Control(int i, int part)
{
    RECT r;
    int right = g_rows[i].right - 14, mid = (g_rows[i].top + g_rows[i].bottom) / 2;
    if (i < 2)
    {
        int x = part ? right - BTN_W : right - STEP_W;
        SetRect(&r, x, mid - 17, x + BTN_W, mid + 17);
    }
    else
        SetRect(&r, right - SWITCH_W, mid - SWITCH_H / 2, right, mid + SWITCH_H / 2);
    return r;
}

static void Text(HDC dc, HFONT font, COLORREF color, const wchar_t *s, RECT r, UINT flags)
{
    SelectObject(dc, font);
    SetTextColor(dc, color);
    DrawTextW(dc, s, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | flags);
}

static COLORREF Blend(COLORREF a, COLORREF b, float t);

static float Cover(float v) { return v < 0 ? 0 : v > 1 ? 1
                                                       : v; }

/* a smooth rounded box; only the corners are worked out pixel by pixel, so it is fast */
static void Round(HDC dc, const RECT *r, int radius, COLORREF fill, COLORREF border)
{
    HBRUSH brush = (HBRUSH)GetStockObject(DC_BRUSH);
    RECT wide = {r->left, r->top + radius, r->right, r->bottom - radius};
    RECT tall = {r->left + radius, r->top, r->right - radius, r->bottom};
    RECT top = {tall.left, r->top, tall.right, r->top + 1};
    RECT bottom = {tall.left, r->bottom - 1, tall.right, r->bottom};
    RECT left = {r->left, wide.top, r->left + 1, wide.bottom};
    RECT right = {r->right - 1, wide.top, r->right, wide.bottom};
    int x, y, k;
    SetDCBrushColor(dc, fill);
    FillRect(dc, &wide, brush);
    FillRect(dc, &tall, brush);
    SetDCBrushColor(dc, border);
    FillRect(dc, &top, brush);
    FillRect(dc, &bottom, brush);
    FillRect(dc, &left, brush);
    FillRect(dc, &right, brush);
    for (y = 0; y < radius; y++)
        for (x = 0; x < radius; x++)
        {
            float dx = radius - x - 0.5f, dy = radius - y - 0.5f;
            float d = sqrtf(dx * dx + dy * dy);
            float all = Cover(radius - d + 0.5f), core = Cover(radius - 0.5f - d);
            for (k = 0; k < 4; k++)
            {
                int px = k & 1 ? r->right - 1 - x : r->left + x;
                int py = k & 2 ? r->bottom - 1 - y : r->top + y;
                COLORREF c = Blend(border, fill, all > 0 ? core / all : 0);
                SetPixelV(dc, px, py, Blend(GetPixel(dc, px, py), c, all));
            }
        }
}

static COLORREF Blend(COLORREF a, COLORREF b, float t)
{
    return RAW_RGB(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * t,
                   GetGValue(a) + (GetGValue(b) - GetGValue(a)) * t,
                   GetBValue(a) + (GetBValue(b) - GetBValue(a)) * t);
}

static int *Flag(int i)
{
    int *flags[] = {&g_prefs.lineNumbers, &g_prefs.caretLine, &g_prefs.minimap, &g_prefs.trimOnSave,
                    &g_prefs.wordWrap, &g_prefs.confirmOverwrite};
    return flags[i - 2];
}

/* t: 0 is off, 1 is on. Drawn whole into its own pixels, so the knob can stand
   between two pixels and slides smoothly */
static void Switch(HDC dc, RECT r, float t, COLORREF back)
{
    static DWORD bits[SWITCH_W * SWITCH_H];
    BITMAPINFO info = {{sizeof(BITMAPINFOHEADER), SWITCH_W, -SWITCH_H, 1, 32, BI_RGB}};
    COLORREF track = Blend(INK(212, 62), INK(20, 235), t);
    COLORREF knob = Theme_Dark(1) ? Blend(RAW_RGB(235, 235, 235), RAW_RGB(20, 20, 20), t) : RAW_RGB(255, 255, 255);
    float rad = SWITCH_H / 2.0f, center = rad + (SWITCH_W - SWITCH_H) * t;
    int x, y;
    for (y = 0; y < SWITCH_H; y++)
        for (x = 0; x < SWITCH_W; x++)
        {
            float px = x + 0.5f, py = y + 0.5f - rad;
            float near_ = px < rad ? rad : px > SWITCH_W - rad ? SWITCH_W - rad
                                                               : px;
            float a = Cover(rad - sqrtf((px - near_) * (px - near_) + py * py) + 0.5f);
            float k = Cover(rad - 3 - sqrtf((px - center) * (px - center) + py * py) + 0.5f);
            COLORREF c = Blend(Blend(back, track, a), knob, k);
            bits[y * SWITCH_W + x] = GetRValue(c) << 16 | GetGValue(c) << 8 | GetBValue(c);
        }
    SetDIBitsToDevice(dc, r.left, r.top, SWITCH_W, SWITCH_H, 0, 0, 0, SWITCH_H, bits, &info, DIB_RGB_COLORS);
}

/* a small picture of the window in that theme */
static void Themes(HDC dc)
{
    static const wchar_t *names[3] = {L"ライト", L"ダーク", L"モダン"};
    int i;
    for (i = 0; i < 3; i++)
    {
        int on = i == g_prefs.theme;
        RECT tile = Tile(i), r, side, page, line, text, ring;
        COLORREF around = i == THEME_LIGHT ? RAW_RGB(236, 236, 236) : i == THEME_DARK ? RAW_RGB(38, 38, 38)
                                                                                      : RAW_RGB(0, 0, 0);
        COLORREF paper = i == THEME_DARK ? RAW_RGB(20, 20, 20) : RAW_RGB(255, 255, 255);
        int k;
        SetRect(&r, tile.left, tile.top, tile.right, tile.bottom - 30);
        ring = r;
        Round(dc, &ring, 12, on ? INK(20, 235) : INK(228, 48), on ? INK(20, 235) : INK(228, 48));
        InflateRect(&r, on ? -2 : -1, on ? -2 : -1);
        Round(dc, &r, on ? 10 : 11, around, around);
        SetRect(&side, r.left + 8, r.top + 10, r.left + 28, r.top + 14);
        for (k = 0; k < 3; k++, OffsetRect(&side, 0, 10))
            Round(dc, &side, 2, RAW_RGB(128, 128, 128), RAW_RGB(128, 128, 128));
        SetRect(&page, r.left + 38, r.top + 8, r.right - 8, r.bottom - 8);
        Round(dc, &page, 6, paper, paper);
        SetRect(&line, page.left + 8, page.top + 10, page.left + (page.right - page.left) * 2 / 3, page.top + 14);
        for (k = 0; k < 3; k++, OffsetRect(&line, 0, 10), line.right -= 12)
            Round(dc, &line, 2, RAW_RGB(160, 160, 160), RAW_RGB(160, 160, 160));
        SetRect(&text, tile.left, tile.bottom - 24, tile.right, tile.bottom);
        Text(dc, on ? g_bold : Ui_Font(), on ? INK(20, 235) : INK(115, 145), names[i], text, DT_CENTER);
    }
}

/* one of the search engines, side by side */
static RECT Engine(int i)
{
    const RECT *c = &g_cards[5];
    int w = (c->right - c->left - 12) / ENGINES, x = c->left + 6 + i * w;
    RECT r = {x, c->top + 6, x + w, c->bottom - 6};
    return r;
}

static void Engines(HDC dc)
{
    static const wchar_t *names[ENGINES] = {L"Google", L"Bing", L"DuckDuckGo", L"Yahoo! JAPAN"};
    RECT r = g_cards[5];
    int i;
    Round(dc, &r, 14, BACK, INK(228, 48));
    SetRect(&r, r.left + 2, r.top - CARD_HEAD, r.right, r.top - 6);
    Text(dc, g_bold, INK(20, 235), L"ブラウザー", r, DT_LEFT);
    Text(dc, g_small, INK(120, 140), L"既定の検索エンジン(新しいタブと検索で使う)", r, DT_RIGHT);
    for (i = 0; i < ENGINES; i++)
    {
        int on = i == g_prefs.engine;
        r = Engine(i);
        if (on)
            Round(dc, &r, 10, INK(20, 235), INK(20, 235));
        Text(dc, on ? g_bold : Ui_Font(), on ? INK(255, 20) : INK(115, 145), names[i], r,
             DT_CENTER | DT_END_ELLIPSIS);
    }
}

/* a few lines of code that follow the settings */
static void Preview(HDC dc, RECT card)
{
    static const struct
    {
        int depth;
        const wchar_t *text;
        COLORREF color;
    } code[] = {{0, L"// プレビュー", RAW_RGB(106, 153, 85)}, {0, L"int main(void)", RAW_RGB(197, 134, 192)}, {0, L"{", RAW_RGB(212, 212, 212)}, {1, L"puts(\"PromEditor\");", RAW_RGB(206, 145, 120)}, {1, L"return 0;", RAW_RGB(224, 160, 80)}, {0, L"}", RAW_RGB(212, 212, 212)}};
    HFONT mono = CreateFontW(-g_prefs.fontPx, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                             0, 0, CLEARTYPE_QUALITY, 0, L"Consolas");
    int i, line = g_prefs.fontPx + 8, gutter, map, saved = SaveDC(dc);
    SIZE space;
    RECT box = card, r;

    Round(dc, &box, 14, BACK, INK(228, 48));
    IntersectClipRect(dc, box.left + 1, box.top + 1, box.right - 1, box.bottom - 1);
    SelectObject(dc, mono);
    GetTextExtentPoint32W(dc, L" ", 1, &space);
    gutter = g_prefs.lineNumbers ? space.cx * 4 : 12;
    map = g_prefs.minimap ? 56 : 0;
    for (i = 0; i < ARRAYSIZE(code); i++)
    {
        int y = box.top + 16 + i * line;
        COLORREF ink = Theme_Color(code[i].color, 1);
        if (i == 3 && g_prefs.caretLine)
        {
            SetRect(&r, box.left + 1, y, box.right - map - 1, y + line);
            SetDCBrushColor(dc, INK(244, 34));
            FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
        }
        if (g_prefs.lineNumbers)
        {
            wchar_t n[4];
            swprintf_s(n, ARRAYSIZE(n), L"%d", i + 1);
            SetRect(&r, box.left, y, box.left + gutter - space.cx, y + line);
            Text(dc, mono, INK(165, 100), n, r, DT_RIGHT);
        }
        SetRect(&r, box.left + gutter + code[i].depth * g_prefs.tabWidth * space.cx, y,
                box.right - map - 4, y + line);
        Text(dc, mono, ink, code[i].text, r, DT_LEFT | DT_END_ELLIPSIS);
        if (map)
        {
            int x = box.right - map + 8 + code[i].depth * 6;
            SetRect(&r, x, box.top + 16 + i * 5, x + 30 - code[i].depth * 6, box.top + 18 + i * 5);
            SetDCBrushColor(dc, Blend(BACK, ink, 0.4f));
            FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
        }
    }
    RestoreDC(dc, saved);
    DeleteObject(mono);
}

/* the page at the current g_scroll; all is the area of the bitmap */
static void Draw(HDC dc, RECT all)
{
    static const wchar_t *names[ROWS] = {L"文字の大きさ", L"タブの幅", L"行番号", L"現在の行を強調",
                                         L"ミニマップ", L"行末の空白を削除",
                                         L"行の折り返し", L"上書き前に確認"};
    static const wchar_t *notes[ROWS] = {L"エディターの文字サイズ", L"インデントの空白の数",
                                         L"左側に番号を表示する", L"カーソルのある行に色を付ける",
                                         L"右側に全体の縮図を表示する", L"保存するときに整える",
                                         L"長い行を画面の幅で折り返す",
                                         L"ドロップで置き換える前に聞く"};
    static const wchar_t *heads[4] = {L"エディター", L"表示と保存", L"プレビュー", L"テーマ"};
    RECT r;
    HGDIOBJ oldFont;
    int i;

    oldFont = SelectObject(dc, Ui_Font());
    SetDCBrushColor(dc, BACK);
    FillRect(dc, &all, (HBRUSH)GetStockObject(DC_BRUSH));
    SetBkMode(dc, TRANSPARENT);

    SetRect(&r, g_cards[0].left, 28 - g_scroll, all.right, 68 - g_scroll);
    Text(dc, g_title, INK(20, 240), L"設定", r, DT_LEFT);
    SetRect(&r, g_cards[0].left, 70 - g_scroll, all.right, 92 - g_scroll);
    Text(dc, Ui_Font(), INK(115, 145), L"変更はすぐに反映され、自動で保存されます", r, DT_LEFT);

    for (i = 0; i < 4; i++)
    {
        if (i < 2)
            Round(dc, &g_cards[i], 14, BACK, INK(228, 48));
        SetRect(&r, g_cards[i].left + 2, g_cards[i].top - CARD_HEAD, g_cards[i].right, g_cards[i].top - 6);
        Text(dc, g_bold, INK(20, 235), heads[i], r, DT_LEFT);
    }
    for (i = 0; i < ROWS; i++)
    {
        RECT row = g_rows[i];
        int reserve = i < 2 ? STEP_W + 28 : SWITCH_W + 28;
        COLORREF back = i == g_hot ? INK(246, 30) : BACK;
        if (i == g_hot)
            Round(dc, &row, 10, back, back);
        if (i != 0 && i != 4) /* a hairline between rows */
        {
            SetRect(&r, row.left + 14, row.top, row.right - 14, row.top + 1);
            SetDCBrushColor(dc, INK(238, 38));
            FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
        }
        SetRect(&r, row.left + 14, row.top + 11, row.right - reserve, row.top + 33);
        Text(dc, g_name, INK(20, 235), names[i], r, DT_LEFT | DT_END_ELLIPSIS);
        SetRect(&r, row.left + 14, row.top + 34, row.right - reserve, row.top + 53);
        Text(dc, g_small, INK(120, 140), notes[i], r, DT_LEFT | DT_END_ELLIPSIS);
        if (i < 2)
        {
            wchar_t value[16];
            RECT minus = Control(i, 0), plus = Control(i, 1), pill = minus;
            pill.right = plus.right;
            Round(dc, &pill, 17, INK(243, 34), INK(243, 34));
            Text(dc, g_name, INK(20, 235), L"−", minus, DT_CENTER);
            Text(dc, g_name, INK(20, 235), L"+", plus, DT_CENTER);
            swprintf_s(value, ARRAYSIZE(value), i ? L"%d" : L"%d px", i ? g_prefs.tabWidth : g_prefs.fontPx);
            SetRect(&r, minus.right, minus.top, plus.left, minus.bottom);
            Text(dc, g_bold, INK(20, 235), value, r, DT_CENTER);
        }
        else
            Switch(dc, Control(i, 0), g_knob[i], back);
    }
    KeyRows(dc);
    Engines(dc);
    Themes(dc);
    Preview(dc, g_cards[2]);

    SelectObject(dc, oldFont);
}

static void Paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC screen = BeginPaint(hwnd, &ps);
    RECT all;

    Arrange();
    GetClientRect(hwnd, &all);
    if (!g_cacheDC)
    {
        /* a DIB lives in memory: Round() reads pixels back, which is very slow
           from a bitmap held by the display driver */
        BITMAPINFO info = {0};
        void *bits;
        RECT page = all;
        int at = g_scroll;
        if (g_content > page.bottom)
            page.bottom = g_content;
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = page.right;
        info.bmiHeader.biHeight = -page.bottom;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        g_cacheDC = CreateCompatibleDC(screen);
        g_cacheBmp = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, NULL, 0);
        g_cacheOld = (HBITMAP)SelectObject(g_cacheDC, g_cacheBmp);
        g_scroll = 0; /* draw from the top of the page */
        Arrange();
        Draw(g_cacheDC, page);
        g_scroll = at;
        Arrange(); /* the hit areas follow the screen again */
    }
    BitBlt(screen, 0, 0, all.right, all.bottom, g_cacheDC, 0, g_scroll, SRCCOPY);
    EndPaint(hwnd, &ps);
}

/* runs the whole slide at once: WM_TIMER is too coarse and irregular for it */
static void Slide(int i)
{
    LARGE_INTEGER rate, start, now;
    HDC dc = GetDC(g_view);
    float from = g_knob[i], to = (float)*Flag(i), t;
    QueryPerformanceFrequency(&rate);
    QueryPerformanceCounter(&start);
    do
    {
        DwmFlush(); /* one frame for each refresh */
        QueryPerformanceCounter(&now);
        t = Cover((now.QuadPart - start.QuadPart) * 1000.0f / rate.QuadPart / ANIM_MS);
        g_knob[i] = from + (to - from) * (t * t * (3 - 2 * t));
        Switch(dc, Control(i, 0), g_knob[i], i == g_hot ? INK(246, 30) : BACK);
        GdiFlush();
    } while (t < 1);
    g_knob[i] = to;
    ReleaseDC(g_view, dc);
}

/* the row under the mouse; a switch row can be clicked anywhere */
static int RowAt(POINT pt)
{
    int i;
    for (i = 0; i < ROWS; i++)
        if (PtInRect(&g_rows[i], pt))
            return i;
    return -1;
}

static void Click(POINT pt)
{
    int i, part;
    Arrange();
    SetFocus(g_view);
    g_recording = -1;
    g_warn[0] = 0;
    Redraw();
    for (i = 0; i <= g_shown; i++)
    {
        RECT row = KeyRow(i);
        if (!PtInRect(&row, pt))
            continue;
        if (i < g_shown)
            g_recording = i;
        else
        {
            CopyMemory(g_keys, g_defaults, g_keyCount * sizeof(ACCEL));
            KeysChanged();
        }
        return;
    }
    for (i = 0; i < 3; i++)
    {
        RECT tile = Tile(i);
        if (PtInRect(&tile, pt))
        {
            g_prefs.theme = i;
            Save();
            SendMessageW(g_main, WM_APP_PREFS, 0, 0);
            return;
        }
    }
    for (i = 0; i < ENGINES; i++)
    {
        RECT r = Engine(i);
        if (PtInRect(&r, pt))
        {
            g_prefs.engine = i;
            Save();
            return;
        }
    }
    i = RowAt(pt);
    if (i < 0)
        return;
    if (i < 2)
    {
        for (part = 0; part < 2; part++)
        {
            RECT r = Control(i, part);
            if (PtInRect(&r, pt))
                break;
        }
        if (part == 2)
            return;
        if (i == 0)
        {
            int px = g_prefs.fontPx + (part ? 1 : -1);
            g_prefs.fontPx = px < 10 ? 10 : px > 28 ? 28
                                                    : px;
        }
        else
        {
            int w = part ? g_prefs.tabWidth * 2 : g_prefs.tabWidth / 2;
            g_prefs.tabWidth = w < 2 ? 2 : w > 8 ? 8
                                                 : w;
        }
    }
    else
    {
        *Flag(i) = !*Flag(i);
        Slide(i);
    }
    Save();
    Redraw();
    SendMessageW(g_main, WM_APP_PREFS, 0, 0);
}

/* milliseconds, with fractions */
static double Now(void)
{
    LARGE_INTEGER count, rate;
    QueryPerformanceCounter(&count);
    QueryPerformanceFrequency(&rate);
    return count.QuadPart * 1000.0 / rate.QuadPart;
}

static void ScrollTo(int to)
{
    RECT all;
    int max;
    GetClientRect(g_view, &all);
    Arrange();
    max = g_content - all.bottom;
    to = to > max ? max : to;
    to = to < 0 ? 0 : to;
    if (g_scroll == g_target)
        g_frame = Now() - 16; /* a new glide */
    g_target = to;
    if (to != g_scroll)
        InvalidateRect(g_view, NULL, FALSE);
}

/* one step toward the target for each frame, easing out */
static void Glide(void)
{
    double now;
    int left, step;
    if (g_scroll == g_target)
        return;
    DwmFlush();
    now = Now();
    left = g_target - g_scroll;
    step = (int)(left * (1.0f - expf(-(float)(now - g_frame) / 70.0f)));
    g_frame = now;
    g_scroll += step ? step : left > 0 ? 1
                                       : -1;
}

static LRESULT CALLBACK ViewProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_PAINT:
        Glide();
        Paint(hwnd);
        if (g_scroll != g_target)
            InvalidateRect(hwnd, NULL, FALSE); /* input is handled in between */
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        ScrollTo(g_scroll);
        Redraw();
        return 0;
    case WM_MOUSEWHEEL:
        ScrollTo(g_target - GET_WHEEL_DELTA_WPARAM(wp) * 2 / 3);
        return 0;
    case WM_MOUSEMOVE:
    {
        TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int row;
        TrackMouseEvent(&track);
        if (g_scroll != g_target)
            return 0; /* a new highlight would redraw the page in mid-scroll */
        Arrange();
        row = RowAt(pt);
        if (row != g_hot)
        {
            g_hot = row;
            Redraw();
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        g_hot = -1;
        Redraw();
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (g_recording < 0)
            break;
        Record((WORD)wp);
        return 0;
    case WM_KILLFOCUS:
        g_recording = -1;
        Redraw();
        return 0;
    case WM_LBUTTONDBLCLK:
    case WM_LBUTTONDOWN:
    {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        Click(pt);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void Settings_Create(HWND main, HINSTANCE inst)
{
    WNDCLASSW wc = {0};
    g_main = main;
    wc.style = CS_DBLCLKS; /* quick clicks on + all count */
    wc.lpfnWndProc = ViewProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"PromEditorSettings";
    RegisterClassW(&wc);
    g_name = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                         0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_bold = CreateFontW(-14, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                         0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_small = CreateFontW(-12, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                          0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_title = CreateFontW(-30, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                          0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_view = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD, 0, 0, 0, 0, main, NULL, inst, NULL);
}

void Settings_Show(int x, int y, int width, int height)
{
    int i;
    for (i = 2; i < ROWS; i++)
        g_knob[i] = (float)*Flag(i); /* no sliding when the page appears */
    g_target = g_scroll;
    DropCache();
    MoveWindow(g_view, x, y, width, height, TRUE);
    SetWindowPos(g_view, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    Redraw();
}

void Settings_ToggleWrap(void)
{
    g_prefs.wordWrap = !g_prefs.wordWrap;
    g_knob[6] = (float)g_prefs.wordWrap;
    Save();
    Redraw();
}

void Settings_StopOverwriteConfirm(void)
{
    g_prefs.confirmOverwrite = 0;
    g_knob[7] = 0;
    Save();
    Redraw();
}

void Settings_Hide(void)
{
    ShowWindow(g_view, SW_HIDE);
}