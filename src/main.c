#include <windows.h>
#include <shlwapi.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <ole2.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include <wchar.h>
#include "Scintilla.h"
#include "SciLexer.h"
#include "tree.h"
#include "lang.h"
#include "ui.h"
#include "caption.h"
#include "autoedit.h"
#include "find.h"
#include "tabs.h"
#include "session.h"
#include "run.h"
#include "image.h"
#include "colors.h"
#include "dialog.h"
#include "gotoline.h"
#include "terminal.h"
#include "minimap.h"
#include "backup.h"
#include "git.h"
#include "changes.h"
#include "gitpanel.h"
#include "gitview.h"
#include "publish.h"
#include "account.h"
#include "repos.h"
#include "diffview.h"
#include "preview.h"
#include "welcome.h"
#include "settings.h"
#include "palette.h"
#include "browser.h"
#include <uxtheme.h>
#include <dwmapi.h>
#include "theme.h"

static HWND g_edit; /* the active view: everything works on this one */
/* split editor: a second view. Clicking it swaps places and documents with g_edit */
static HWND g_other;
static int g_split, g_side; /* g_side: 1 = the active view is on the right */
static RECT g_divider;
static int g_ratio = 500, g_dragSplit; /* width of the left side, per thousand */
#define GAP 5                          /* between the sides; drag to resize */
static CreateLexerFn g_create;
static void Layout(void);
static void SyncOther(void);
static void Unsplit(void);
static const wchar_t *g_lang;
static int g_ready, g_quitting; /* startup is over; the window is about to close */

static sptr_t Sci(UINT msg, uptr_t w, sptr_t l)
{
    return SendMessageW(g_edit, msg, w, l);
}

#define MARK_CARETLINE 0
#define INDIC_BRACE 11 /* 8 to 10 are taken by autoedit.c and colors.c */

/* box the bracket before or after the caret, and its partner; nothing if it has none */
static void HighlightBrace(void)
{
    sptr_t pos = Sci(SCI_GETCURRENTPOS, 0, 0), p, at = -1, match = -1;

    if (Sci(SCI_GETSELECTIONEMPTY, 0, 0))
        for (p = pos - 1; p <= pos && match < 0; p++)
        {
            int c = p < 0 ? 0 : (int)Sci(SCI_GETCHARAT, p, 0);
            if (c && strchr("()[]{}", c))
            {
                match = Sci(SCI_BRACEMATCH, p, 0);
                at = p;
            }
        }
    Sci(SCI_BRACEHIGHLIGHT, match < 0 ? -1 : at, match);
}

/* like the line in the text, the margins are marked only while the editor has the focus */
static void MarkCaretLine(int focused)
{
    sptr_t line = Sci(SCI_LINEFROMPOSITION, Sci(SCI_GETCURRENTPOS, 0, 0), 0);
    if (!Settings_Get()->caretLine)
        focused = 0;
    if (focused && (Sci(SCI_MARKERGET, line, 0) & (1 << MARK_CARETLINE)))
        return;
    Sci(SCI_MARKERDELETEALL, MARK_CARETLINE, 0);
    if (focused)
        Sci(SCI_MARKERADD, line, MARK_CARETLINE);
}

static HMODULE g_lexilla;
static int g_theme = THEME_DARK; /* the one on screen */
static HACCEL g_accel;
static ACCEL *g_keyTable;
static int g_keyTotal;

/* the settings that belong to one view; tab width belongs to the document */
static void ApplyPrefs(HWND view)
{
    const Prefs *p = Settings_Get();
    SendMessageW(view, SCI_STYLESETSIZEFRACTIONAL, STYLE_DEFAULT, p->fontPx * 75);
    SendMessageW(view, SCI_SETMARGINWIDTHN, 0, p->lineNumbers ? 48 * p->fontPx / 14 : 0);
    SendMessageW(view, SCI_SETCARETLINEVISIBLE, p->caretLine, 0);
    SendMessageW(view, SCI_SETTABWIDTH, p->tabWidth, 0);
    SendMessageW(view, SCI_SETINDENT, p->tabWidth, 0);
    SendMessageW(view, SCI_SETWRAPINDENTMODE, SC_WRAPINDENT_SAME, 0);
    SendMessageW(view, SCI_SETWRAPMODE, p->wordWrap ? SC_WRAP_WORD : SC_WRAP_NONE, 0);
    if (p->wordWrap)
        SendMessageW(view, SCI_SETXOFFSET, 0, 0);
}

#undef THEME_AREA
#define THEME_AREA 1 /* the editor's own colors */
static void SetupEditor(HMODULE lexilla)
{
    CreateLexerFn create = (CreateLexerFn)GetProcAddress(lexilla, "CreateLexer");
    if (!create)
        ExitProcess(1);

    Sci(SCI_SETTECHNOLOGY, SC_TECHNOLOGY_DIRECTWRITE, 0);
    Sci(SCI_SETCODEPAGE, SC_CP_UTF8, 0);
    Sci(SCI_SETLAYOUTCACHE, SC_CACHE_PAGE, 0);
    Sci(SCI_STYLESETFONT, STYLE_DEFAULT, (sptr_t) "Consolas");
    Sci(SCI_STYLESETSIZEFRACTIONAL, STYLE_DEFAULT, 1050); /* 14 px, same as the tree */
    Sci(SCI_STYLESETBACK, STYLE_DEFAULT, RGB(18, 20, 24));
    Sci(SCI_STYLESETFORE, STYLE_DEFAULT, RGB(212, 212, 212));
    Sci(SCI_SETCARETFORE, RGB(220, 220, 220), 0);
    Sci(SCI_SETSELBACK, 1, RGB(38, 79, 120));
    Sci(SCI_SETMARGINTYPEN, 0, SC_MARGIN_NUMBER);
    Sci(SCI_SETMARGINWIDTHN, 0, 48);
    Sci(SCI_SETMARGINCURSORN, 0, SC_CURSORARROW);
    /* margin 1: the gap between the numbers and the text */
    Sci(SCI_SETMARGINWIDTHN, 1, 24);
    Sci(SCI_SETMARGINCURSORN, 1, SC_CURSORARROW);
    /* the current line color over both margins: translucent, so that the number
       shows through. 0xAABBGGRR; on the margin color it gives RGB(42, 46, 55) */
    Sci(SCI_SETMARGINMASKN, 0, 1 << MARK_CARETLINE);
    Sci(SCI_MARKERDEFINE, MARK_CARETLINE, SC_MARK_FULLRECT);
    Sci(SCI_MARKERSETBACKTRANSLUCENT, MARK_CARETLINE, RGB(184, 208, 237) | (37u << 24));
    Changes_Setup(g_edit);
    Sci(SCI_SETTABWIDTH, 4, 0);
    AutoEdit_Init(g_edit);
    Sci(SCI_SETMARGINLEFT, 0, 0);
    Sci(SCI_SETEXTRAASCENT, 1, 0);
    Sci(SCI_SETEXTRADESCENT, 1, 0);
    Sci(SCI_SETCARETLINEBACK, RGB(42, 46, 55), 0);
    Sci(SCI_SETCARETLINEVISIBLE, 1, 0);
    Sci(SCI_INDICSETSTYLE, INDIC_BRACE, INDIC_STRAIGHTBOX);
    Sci(SCI_INDICSETFORE, INDIC_BRACE, RGB(150, 160, 180));
    Sci(SCI_INDICSETALPHA, INDIC_BRACE, 40);
    Sci(SCI_INDICSETOUTLINEALPHA, INDIC_BRACE, 170);
    Sci(SCI_INDICSETUNDER, INDIC_BRACE, 1);
    Sci(SCI_BRACEHIGHLIGHTINDICATOR, 1, INDIC_BRACE);
    Sci(SCI_SETSCROLLWIDTH, 1, 0);
    Sci(SCI_SETSCROLLWIDTHTRACKING, 1, 0);
    Sci(SCI_SETVSCROLLBAR, 0, 0);
    Sci(SCI_SETHSCROLLBAR, 0, 0);
    SetWindowTheme(g_edit, L"DarkMode_Explorer", NULL);
    g_create = create;
    g_lang = Lang_Apply(g_edit, g_create, L"");
}
#undef THEME_AREA
#define THEME_AREA 0

enum
{
    ID_NEW = 100,
    ID_OPEN,
    ID_SETTINGS,
    ID_SAVE,
    ID_SAVEAS,
    ID_EXIT,
    ID_FOLDER,
    ID_TOGGLE,
    ID_MENU_FILE,
    ID_MENU_VIEW,
    ID_SPLITEDIT,
    ID_FIND,
    ID_REPLACE,
    ID_FINDNEXT,
    ID_FINDPREV,
    ID_CLOSETAB,
    ID_NEXTTAB,
    ID_PREVTAB,
    ID_RUN,
    ID_STOP,
    ID_GOTO,
    ID_MINIMAP,
    ID_TERMINAL,
    ID_NEWTERM,
    ID_SPLITTERM,
    ID_CLOSEFOLDER,
    ID_ENC_UTF8, /* no longer used; kept so later numbers stay */
    ID_ENC_SJIS,
    ID_GITPANEL,
    ID_PREVIEW,
    ID_QUICKOPEN,
    ID_SEARCH,
    ID_COMMENT,
    ID_WRAP, /* new ids go last: settings.ini keeps shortcuts by number */
    ID_BROWSER,
    ID_SAVE_ENC,                   /* one for each ENC_ */
    ID_OPEN_ENC = ID_SAVE_ENC + 6, /* the same, to read the file again */
    ID_EOL_CRLF = ID_OPEN_ENC + 6,
    ID_EOL_LF,
    ID_TREESPLIT
};

#define SPLIT 6      /* between the explorer and the editor; drag to resize */
#define PANEL_R 10   /* corner radius of the panels */
#define PANEL_CAP 6  /* below the right panel's content, for its corners */
#define PANEL_TOP 2  /* above the tabs */
#define TABS_INSET 5 /* the tabs stay this far from the sides, clear of the corners */
#define PAD_TOP 1    /* under the caption: as much room below its text as above */
#define PAD_Y 3      /* under both panels; TREE_PAD is the side gap */
#define TIMER_RUN 1  /* watches for the end of running programs */
#define TIMER_BACKUP 2
#define TIMER_DISK 3 /* looks for changes made by other programs */
#define DISK_MS 2000
#define TIMER_OPEN 4    /* retries files that arrived while a dialog was open */
#define TIMER_CHANGES 5 /* compares with git shortly after typing */
#define CHANGES_MS 150
#define COPY_OPEN 0x50454F /* WM_COPYDATA: a path from another instance */
#define QUEUE_MAX 128
#define WM_APP_DISK (WM_APP + 80)          /* check the current file now */
#define WM_APP_IMPORT (WM_APP + 81)        /* lParam = Import*: copy into an explorer */
#define GIT_W 320                          /* the Git panel, between the explorer and the editor */
#define TREE_MIN 165                       /* dragging below half of this folds the tree */
#define TREE_MAX 400                       /* and never more than half the window */
#define STATUS GetSystemMetrics(SM_CYMENU) /* same height as the menu bar */
static const WORD g_keyIds[] = {ID_NEW, ID_OPEN, ID_SAVE, ID_SAVEAS, ID_CLOSETAB, ID_FIND, ID_REPLACE,
                                ID_FINDNEXT, ID_FINDPREV, ID_GOTO, ID_TOGGLE, ID_GITPANEL, ID_SPLITEDIT,
                                ID_PREVIEW, ID_TERMINAL, ID_NEWTERM, ID_RUN, ID_STOP,
                                ID_QUICKOPEN, ID_SEARCH, ID_COMMENT, ID_WRAP, ID_BROWSER};

static HWND g_tree;
static int g_splitTree;                      /* two explorers, one above the other */
static int g_treeRatio = 500, g_dragTreeGap; /* height of the upper one, per thousand */
#define PREVIEW_MIN 220
static int g_showPreview;  /* chosen in the menu */
static int g_previewShown; /* and the current file is Markdown */
static int g_previewWidth; /* 0: half of the room, until dragged */
static int g_dragPreview;
static int g_treeWidth = 220, g_hasFolder, g_showTree = 1, g_drag;

static HWND g_main;
static HWND g_gitPanel, g_diffView;
static int g_showGit;
static HMENU g_menu;
static int g_showMap = 1;
static HWND g_term;
static int g_showTerm, g_termHeight = 240, g_termFocus;
static wchar_t g_path[MAX_PATH]; /* empty = untitled */
/* the encoding of the file; the editor itself always holds UTF-8 */
enum
{
    ENC_UTF8,
    ENC_UTF8_BOM, /* kept if the file had one */
    ENC_SJIS,     /* code page 932 */
    ENC_EUCJP,    /* new ones go last: backups keep the number */
    ENC_UTF16LE,
    ENC_UTF16BE,
    ENC_COUNT
};
static int g_enc;

/* a cloaked window is drawn but not yet shown: no white flash at startup */
static void Cloak(BOOL on)
{
    DwmSetWindowAttribute(g_main, 13 /* DWMWA_CLOAK */, &on, sizeof(on));
}

static void Error(const wchar_t *text)
{
    Cloak(FALSE); /* a message must never be hidden during startup */
    Dialog_Box(g_main, text, L"PromEditor", MB_ICONERROR);
}

/* needs saving */
static int Dirty(void)
{
    return Sci(SCI_GETMODIFY, 0, 0) || (Tabs_Count() && Tabs_Get(Tabs_Current())->unsynced);
}

#define HASH_START 1469598103934665603ULL
static ULONGLONG Hash(ULONGLONG h, const void *data, size_t len)
{
    const unsigned char *p = (const unsigned char *)data;
    while (len--)
        h = (h ^ *p++) * 1099511628211ULL;
    return h;
}

/* time and size only; 0 = cannot tell, -1 = the file is gone */
static int GetStamp(const wchar_t *path, FileStamp *s)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    memset(s, 0, sizeof(*s));
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &d))
    {
        DWORD e = GetLastError();
        return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? -1 : 0;
    }
    s->time = d.ftLastWriteTime;
    s->size = ((ULONGLONG)d.nFileSizeHigh << 32) | d.nFileSizeLow;
    return 1;
}

/* the whole file with a final NUL, or NULL; free() the result */
static char *ReadWhole(const wchar_t *path, DWORD *len)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    LARGE_INTEGER size;
    char *data = NULL;

    if (f == INVALID_HANDLE_VALUE)
        return NULL;
    if (GetFileSizeEx(f, &size) && size.QuadPart <= 100 * 1024 * 1024 &&
        (data = (char *)malloc((size_t)size.QuadPart + 1)) != NULL)
    {
        if (ReadFile(f, data, (DWORD)size.QuadPart, len, NULL) && *len == size.QuadPart)
            data[*len] = '\0';
        else
        {
            free(data);
            data = NULL;
        }
    }
    CloseHandle(f);
    return data;
}

static UINT CodePage(int enc) /* 0 means UTF-8 */
{
    return enc == ENC_SJIS ? 932 : enc == ENC_EUCJP ? 20932
                               : enc == ENC_UTF16LE ? 1200
                               : enc == ENC_UTF16BE ? 1201
                                                    : 0;
}

/* only full-width pairs and half-width kana, with some kana: Shift_JIS text does not pass */
static int LooksEucJp(const unsigned char *s, int n)
{
    int i = 0, kana = 0;
    while (i < n)
    {
        if (s[i] < 0x80)
            i++;
        else if (i + 1 < n && s[i] == 0x8E && s[i + 1] >= 0xA1 && s[i + 1] <= 0xDF)
            i += 2;
        else if (i + 1 < n && s[i] >= 0xA1 && s[i] <= 0xFE && s[i + 1] >= 0xA1 && s[i + 1] <= 0xFE)
        {
            kana |= s[i] == 0xA4 || s[i] == 0xA5;
            i += 2;
        }
        else
            return 0;
    }
    return kana;
}

/* UTF-8 to file bytes: 1 = done, 0 = a character is not in the encoding, -1 = no memory */
static int Encode(const char *text, size_t len, int enc, char **out, size_t *size)
{
    UINT cp = CodePage(enc);
    int wn, n, i, bom = enc == ENC_UTF8_BOM ? 3 : 0;
    BOOL missing = FALSE;
    wchar_t *wide;

    if (!cp)
    {
        *size = len + bom;
        if ((*out = (char *)malloc(*size + 1)) == NULL)
            return -1;
        memcpy(*out, "\xEF\xBB\xBF", bom);
        memcpy(*out + bom, text, len);
        return 1;
    }
    wn = len ? MultiByteToWideChar(CP_UTF8, 0, text, (int)len, NULL, 0) : 0;
    if ((wide = (wchar_t *)malloc((wn + 1) * sizeof(wchar_t))) == NULL)
        return -1;
    if (wn)
        MultiByteToWideChar(CP_UTF8, 0, text, (int)len, wide + 1, wn);
    if (cp == 1200 || cp == 1201) /* always written with a byte order mark */
    {
        wide[0] = 0xFEFF;
        if (cp == 1201)
            for (i = 0; i <= wn; i++)
                wide[i] = (wchar_t)((wide[i] >> 8) | (wide[i] << 8));
        *size = (size_t)(wn + 1) * sizeof(wchar_t);
        *out = (char *)wide;
        return 1;
    }
    n = wn ? WideCharToMultiByte(cp, WC_NO_BEST_FIT_CHARS, wide + 1, wn, NULL, 0, NULL, &missing) : 0;
    *out = missing ? NULL : (char *)malloc((size_t)n + 1);
    if (*out && wn)
        WideCharToMultiByte(cp, WC_NO_BEST_FIT_CHARS, wide + 1, wn, *out, n, NULL, NULL);
    *size = n;
    free(wide);
    return missing ? 0 : *out ? 1
                              : -1;
}

/* file bytes to UTF-8, as the encoding `want`, or guessed if want < 0. Returns 0 if it does
 not fit; *out is free()d by the caller. *inexact: saving would not give back the same bytes */
static int Decode(const char *data, size_t size, int want, char **out, size_t *len, int *enc, int *inexact)
{
    const unsigned char *u = (const unsigned char *)data;
    int bom = size >= 3 && !memcmp(data, "\xEF\xBB\xBF", 3);
    int le = size >= 2 && u[0] == 0xFF && u[1] == 0xFE, be = size >= 2 && u[0] == 0xFE && u[1] == 0xFF;
    const char *src;
    int n, wn, i, found = want;
    UINT cp;
    wchar_t *wide;

    *inexact = 0;
    if (found < 0 && (le || be))
        found = le ? ENC_UTF16LE : ENC_UTF16BE;
    if (found == ENC_UTF16LE || found == ENC_UTF16BE)
    {
        int skip = (found == ENC_UTF16LE ? le : be) ? 2 : 0;
        if ((size - skip) % 2)
            return 0;
        wn = (int)((size - skip) / 2);
        if ((wide = (wchar_t *)malloc((wn + 1) * sizeof(wchar_t))) == NULL)
            return 0;
        memcpy(wide, data + skip, (size_t)wn * 2);
        for (i = 0; i < wn; i++)
        {
            if (found == ENC_UTF16BE)
                wide[i] = (wchar_t)((wide[i] >> 8) | (wide[i] << 8));
            if (!wide[i])
            {
                free(wide);
                return 0;
            }
        }
    }
    else
    {
        src = data + (bom ? 3 : 0);
        n = (int)(size - (bom ? 3 : 0));
        if (memchr(src, '\0', n))
            return 0;
        if (found < 0 || found == ENC_UTF8 || found == ENC_UTF8_BOM)
        {
            if (!n || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, src, n, NULL, 0))
            {
                if ((*out = (char *)malloc((size_t)n + 1)) == NULL)
                    return 0;
                memcpy(*out, src, n);
                (*out)[n] = '\0';
                *len = n;
                *enc = bom ? ENC_UTF8_BOM : ENC_UTF8;
                return 1;
            }
            if (found >= 0 || bom)
                return 0;
            found = LooksEucJp((const unsigned char *)src, n) ? ENC_EUCJP : ENC_SJIS;
        }
        cp = CodePage(found);
        src = data, n = (int)size;
        wn = n ? MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, src, n, NULL, 0) : 0;
        if ((n && wn <= 0) || (wide = (wchar_t *)malloc((wn + 1) * sizeof(wchar_t))) == NULL)
            return 0;
        if (wn)
            MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, src, n, wide, wn);
        /* Windows turns some unused bytes into these instead of failing */
        for (i = 0; i < wn; i++)
            if (wide[i] == 0x80 || (wide[i] >= 0xF8F0 && wide[i] <= 0xF8F3))
            {
                free(wide);
                return 0;
            }
    }
    *len = wn ? WideCharToMultiByte(CP_UTF8, 0, wide, wn, NULL, 0, NULL, NULL) : 0;
    if ((*out = (char *)malloc(*len + 1)) != NULL)
    {
        if (wn)
            WideCharToMultiByte(CP_UTF8, 0, wide, wn, *out, (int)*len, NULL, NULL);
        (*out)[*len] = '\0';
        *enc = found;
        if (CodePage(found) == 932 || CodePage(found) == 20932)
        {
            char *back = NULL;
            size_t backn = 0;
            *inexact = Encode(*out, *len, found, &back, &backn) != 1 || backn != size || memcmp(back, data, size);
            free(back);
        }
    }
    free(wide);
    return *out != NULL;
}

static void UpdateTitle(void)
{
    wchar_t title[MAX_PATH + 32];
    wchar_t dir[MAX_PATH];
    const wchar_t *name = Tabs_Page() == PAGE_WELCOME   ? L"ようこそ"
                          : Tabs_Page() == PAGE_BROWSER ? Browser_Title(Tabs_Get(Tabs_Current())->web)
                          : Tabs_Page()                 ? L"設定"
                                                        : L"無題",
                  *folder = L"";
    wchar_t *slash;

    wcscpy_s(dir, MAX_PATH, g_path);
    slash = wcsrchr(dir, L'\\');
    if (slash)
    {
        *slash = L'\0';
        name = slash + 1;
        slash = wcsrchr(dir, L'\\');
        folder = slash ? slash + 1 : dir;
    }
    _snwprintf_s(title, ARRAYSIZE(title), _TRUNCATE, L"%s%s%s%s", Dirty() ? L"*" : L"",
                 name, folder[0] ? L" - " : L"", folder);
    SetWindowTextW(g_main, title);
    Tabs_Update(g_path, g_enc, Dirty() != 0);
    Minimap_Update(); /* the colors may have changed */
    {
        int i, lf = Sci(SCI_GETEOLMODE, 0, 0) == SC_EOL_LF;
        for (i = 0; i < ENC_COUNT; i++)
            CheckMenuItem(g_menu, ID_SAVE_ENC + i, i == g_enc ? MF_CHECKED : MF_UNCHECKED);
        CheckMenuItem(g_menu, ID_EOL_CRLF, lf ? MF_UNCHECKED : MF_CHECKED);
        CheckMenuItem(g_menu, ID_EOL_LF, lf ? MF_CHECKED : MF_UNCHECKED);
    }
    Caption_Redraw(g_main);
}

/* Replace the whole buffer and reset the undo history */
static void SetDocument(const char *text, size_t len)
{
    Sci(SCI_SETUNDOCOLLECTION, 0, 0);
    Sci(SCI_CLEARALL, 0, 0);
    if (len)
        Sci(SCI_ADDTEXT, len, (sptr_t)text);
    Sci(SCI_SETUNDOCOLLECTION, 1, 0);
    Sci(SCI_EMPTYUNDOBUFFER, 0, 0);
    Sci(SCI_SETSAVEPOINT, 0, 0);
    Sci(SCI_GOTOPOS, 0, 0);
}

/* an image tab keeps an empty read-only document, so it can never be saved over */
static int LoadImageTab(const wchar_t *path)
{
    if (!Image_Load(path))
    {
        Error(L"画像を読み込めません。");
        return 0;
    }
    SetDocument("", 0);
    Sci(SCI_SETREADONLY, 1, 0);
    g_enc = 0;
    wcscpy_s(g_path, MAX_PATH, path);
    GetStamp(path, &Tabs_Edit(Tabs_Current())->disk);
    Tabs_Edit(Tabs_Current())->unsynced = 0;
    g_lang = Lang_Apply(g_edit, g_create, g_path);
    UpdateTitle();
    Layout();
    return 1;
}

static int LoadDocument(const wchar_t *path)
{
    HANDLE f;
    LARGE_INTEGER size;
    DWORD read = 0;
    char *data, *text, *lf;
    size_t len;
    int enc, inexact;
    FileStamp stamp;

    Image_SetUnreadable(path, 0); /* try again: the file may have changed */
    if (Image_IsImage(path))
        return LoadImageTab(path);

    f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
    {
        Error(L"ファイルを開けません。");
        return 0;
    }
    if (!GetFileSizeEx(f, &size) || size.QuadPart > 100 * 1024 * 1024)
    {
        CloseHandle(f);
        Error(L"ファイルが大きすぎます(上限100MB)。");
        return 0;
    }
    GetStamp(path, &stamp); /* before reading, so a later write is noticed */
    data = (char *)malloc((size_t)size.QuadPart + 1);
    if (!data || !ReadFile(f, data, (DWORD)size.QuadPart, &read, NULL) || read != size.QuadPart)
    {
        CloseHandle(f);
        free(data);
        Error(L"読み込みに失敗しました。");
        return 0;
    }
    CloseHandle(f);
    data[read] = '\0';
    stamp.hash = Hash(HASH_START, data, read);

    if (!Decode(data, read, -1, &text, &len, &enc, &inexact))
    {
        free(data);
        Image_SetUnreadable(path, 1); /* the tab itself says so */
        return LoadImageTab(path);
    }
    free(data);

    lf = strchr(text, '\n');
    Sci(SCI_SETEOLMODE, (lf && (lf == text || lf[-1] != '\r')) ? SC_EOL_LF : SC_EOL_CRLF, 0);
    Tabs_Edit(Tabs_Current())->disk = stamp;
    Tabs_Edit(Tabs_Current())->unsynced = 0;
    g_enc = enc; /* before SetDocument, which updates the title */
    SetDocument(text, len);
    free(text);
    wcscpy_s(g_path, MAX_PATH, path);
    g_lang = Lang_Apply(g_edit, g_create, g_path);
    UpdateTitle();
    if (inexact)
    {
        Cloak(FALSE);
        Dialog_Box(g_main, L"このファイルには、保存すると内部の番号が変わる文字があります(見た目は同じです)。", L"PromEditor", MB_ICONINFORMATION);
    }
    return 1;
}

/* cut spaces and tabs at line ends, except on the line being typed */
static void TrimLineEnds(const wchar_t *path)
{
    const wchar_t *ext = wcsrchr(path, L'.');
    sptr_t i, lines = Sci(SCI_GETLINECOUNT, 0, 0);
    sptr_t caret = Sci(SCI_LINEFROMPOSITION, Sci(SCI_GETCURRENTPOS, 0, 0), 0);

    /* two trailing spaces are a line break in Markdown;
       in CSV and TSV, trailing spaces and tabs are data */
    if (ext && (!_wcsicmp(ext, L".md") || !_wcsicmp(ext, L".markdown") ||
                !_wcsicmp(ext, L".csv") || !_wcsicmp(ext, L".tsv")))
        return;
    Sci(SCI_BEGINUNDOACTION, 0, 0);
    for (i = 0; i < lines; i++)
    {
        sptr_t start = Sci(SCI_POSITIONFROMLINE, i, 0);
        sptr_t end = Sci(SCI_GETLINEENDPOSITION, i, 0), p = end;
        if (i == caret)
            continue;
        while (p > start)
        {
            int c = (int)Sci(SCI_GETCHARAT, p - 1, 0);
            if (c != ' ' && c != '\t')
                break;
            p--;
        }
        if (p < end)
            Sci(SCI_DELETERANGE, p, end - p);
    }
    Sci(SCI_ENDUNDOACTION, 0, 0);
}

/* Write to a temporary file first, then swap it in */
static int WriteDocument(const wchar_t *path, ULONGLONG *hash)
{
    wchar_t tmp[MAX_PATH + 16];
    DWORD written = 0;
    char *data;
    size_t size;
    HANDLE f;
    int ok;

    if (Encode((const char *)Sci(SCI_GETCHARACTERPOINTER, 0, 0), (size_t)Sci(SCI_GETLENGTH, 0, 0), g_enc, &data, &size) != 1)
        return 0;
    *hash = Hash(HASH_START, data, size);

    swprintf_s(tmp, ARRAYSIZE(tmp), L"%s.promtmp", path);
    f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
    {
        free(data);
        return 0;
    }
    ok = WriteFile(f, data, (DWORD)size, &written, NULL) && written == size;
    free(data);
    if (ok)
        ok = FlushFileBuffers(f);
    CloseHandle(f);
    if (ok)
    {
        if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES)
            ok = ReplaceFileW(path, tmp, NULL, 0, NULL, NULL);
        else
            ok = MoveFileExW(tmp, path, MOVEFILE_WRITE_THROUGH);
    }
    if (!ok)
        DeleteFileW(tmp);
    return ok;
}

static int AskPath(wchar_t *path, int save)
{
    OPENFILENAMEW ofn = {0};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_main;
    ofn.lpstrFilter = L"すべてのファイル\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_NOCHANGEDIR | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    return save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn);
}

static int Save(int saveAs)
{
    wchar_t path[MAX_PATH];
    ULONGLONG hash;
    int old;

    if (Tabs_Page() || Image_IsImage(g_path))
        return 1; /* view only: nothing to save */
    wcscpy_s(path, MAX_PATH, g_path);
    if ((saveAs || !path[0]) && !AskPath(path, 1))
        return 0;
    if (Tabs_Find(path) >= 0 && Tabs_Find(path) != Tabs_Current())
    {
        Error(L"このファイルは別のタブで開いています。");
        return 0;
    }
    if (Image_IsImage(path))
    {
        Error(L"画像の拡張子では保存できません。");
        return 0;
    }
    if (!_wcsicmp(path, g_path))
    {
        DWORD len;
        char *data = ReadWhole(path, &len);
        int changed = data && Hash(HASH_START, data, len) != Tabs_Get(Tabs_Current())->disk.hash;
        free(data);
        if (changed && Dialog_Box(g_main, L"このファイルは他のプログラムで変更されています。上書きしますか?",
                                  L"PromEditor", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
            return 0;
    }
    old = g_enc;
    if (g_enc == ENC_SJIS || g_enc == ENC_EUCJP)
    {
        char *data = NULL;
        size_t size;
        int fits = Encode((const char *)Sci(SCI_GETCHARACTERPOINTER, 0, 0), (size_t)Sci(SCI_GETLENGTH, 0, 0), g_enc, &data, &size);
        free(data);
        if (!fits)
        {
            if (Dialog_Box(g_main, L"選んだ文字コードで表せない文字(絵文字など)があります。\n\nOK: UTF-8で保存する\nキャンセル: 保存を中止する",
                           L"PromEditor", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK)
                return 0;
            g_enc = ENC_UTF8;
        }
    }
    if (Settings_Get()->trimOnSave)
        TrimLineEnds(path);
    if (!WriteDocument(path, &hash))
    {
        g_enc = old;
        Error(L"保存に失敗しました。");
        return 0;
    }
    wcscpy_s(g_path, MAX_PATH, path);
    g_lang = Lang_Apply(g_edit, g_create, g_path);
    {
        Tab *t = Tabs_Edit(Tabs_Current());
        GetStamp(path, &t->disk);
        t->disk.hash = hash;
        t->unsynced = 0;
    }
    Sci(SCI_SETSAVEPOINT, 0, 0);
    UpdateTitle();
    Backup_Sync(); /* drop the copy now */
    SyncOther();
    return 1;
}

/* save if needed, then run the current file */
static void RunCurrent(void)
{
    if (Tabs_Page() || !Run_Can(g_path) || Run_IsRunning(g_path))
        return;
    if ((!g_path[0] || Dirty() ||
         GetFileAttributesW(g_path) == INVALID_FILE_ATTRIBUTES) &&
        !Save(0))
        return;
    if (!Run_Can(g_path))
    {
        Error(L"この種類のファイルは実行できません。");
        return;
    }
    Run_File(g_main, g_path, g_hasFolder ? Tree_Folder() : L"");
    if (Run_Active())
        SetTimer(g_main, TIMER_RUN, 200, NULL);
    Tabs_Redraw();
}

static void StopCurrent(void)
{
    Run_Stop(g_path);
    Tabs_Redraw();
}

/* Returns 1 when it is OK to throw away the current buffer */
static int ConfirmDiscard(void)
{
    int answer;
    if (!Dirty())
        return 1;
    answer = Dialog_Box(g_main, L"変更を保存しますか?", L"PromEditor",
                        MB_YESNOCANCEL | MB_ICONWARNING);
    if (answer == IDYES)
        return Save(0);
    return answer == IDNO;
}

/* replace the text with the new file content; Ctrl+Z brings the old text back */
static void Reload(const char *data, DWORD size, int want)
{
    Tab *t = Tabs_Edit(Tabs_Current());
    char *text, *lf;
    size_t len;
    int enc, inexact;
    sptr_t pos = Sci(SCI_GETCURRENTPOS, 0, 0), top = Sci(SCI_GETFIRSTVISIBLELINE, 0, 0);
    sptr_t line = Sci(SCI_LINEFROMPOSITION, pos, 0), column = Sci(SCI_GETCOLUMN, pos, 0);

    int ok = Decode(data, size, want, &text, &len, &enc, &inexact);

    /* keep the legacy encoding the person chose over the guess */
    if (ok && want < 0 && (enc == ENC_SJIS || enc == ENC_EUCJP) && (g_enc == ENC_SJIS || g_enc == ENC_EUCJP) && enc != g_enc)
    {
        char *other;
        size_t n;
        int e, x;
        if (Decode(data, size, g_enc, &other, &n, &e, &x))
        {
            free(text);
            text = other, len = n, enc = e, inexact = x;
        }
    }
    if (!ok)
    {
        t->unsynced = UNSYNCED_KEPT;
        UpdateTitle();
        Error(L"この文字コードでは読み込めないため、読み直しませんでした。");
        return;
    }
    lf = strchr(text, '\n');
    Sci(SCI_SETEOLMODE, (lf && (lf == text || lf[-1] != '\r')) ? SC_EOL_LF : SC_EOL_CRLF, 0);
    g_enc = enc;
    t->unsynced = 0;
    Sci(SCI_BEGINUNDOACTION, 0, 0);
    Sci(SCI_CLEARALL, 0, 0);
    Sci(SCI_ADDTEXT, len, (sptr_t)text);
    Sci(SCI_ENDUNDOACTION, 0, 0);
    Sci(SCI_SETSAVEPOINT, 0, 0);
    Sci(SCI_GOTOPOS, Sci(SCI_FINDCOLUMN, line, column), 0);
    Sci(SCI_SETFIRSTVISIBLELINE, top, 0);
    free(text);
    UpdateTitle();
}

/* did another program change the current file? other tabs are checked when shown */
static int g_importing; /* a drop is replacing files: one may be gone for a moment */

static void CheckDisk(void)
{
    static int busy;
    GUITHREADINFO gui = {sizeof(gui)};
    FileStamp now;
    Tab *t;
    char *data;
    DWORD len;
    int found;

    /* not during a dialog, a menu or a drag */
    if (busy || g_importing || !g_path[0] || !IsWindowEnabled(g_main) || GetCapture() ||
        (GetGUIThreadInfo(GetCurrentThreadId(), &gui) && (gui.flags & GUI_INMENUMODE)))
        return;
    t = Tabs_Edit(Tabs_Current());
    found = GetStamp(g_path, &now);
    if (found < 0 && (t->disk.time.dwLowDateTime || t->disk.time.dwHighDateTime))
    {
        memset(&t->disk.time, 0, sizeof(t->disk.time));
        t->disk.size = 0;
        if (!Image_IsImage(g_path))
        {
            t->unsynced = UNSYNCED_GONE;
            t->rev++;
            UpdateTitle();
        }
        return;
    }
    if (found <= 0 || (now.size == t->disk.size && !CompareFileTime(&now.time, &t->disk.time)))
        return;
    if (Image_IsImage(g_path))
    {
        t->disk = now;
        Image_Load(g_path);
        return;
    }
    data = ReadWhole(g_path, &len);
    if (!data)
        return; /* still being written: try again later */
    now.hash = Hash(HASH_START, data, len);
    busy = 1;
    if (now.hash == t->disk.hash)
    {
        /* same content; a file that came back is in step again */
        t->disk = now;
        if (t->unsynced == UNSYNCED_GONE)
            t->unsynced = 0;
        t->rev++;
        UpdateTitle();
    }
    else if (!Dirty())
    {
        t->disk = now;
        Reload(data, len, -1);
    }
    else if (GetForegroundWindow() == g_main) /* never ask from the background */
    {
        t->disk = now; /* ask once per change */
        if (Dialog_Box(g_main,
                       L"このファイルは他のプログラムで変更されました。\n\n"
                       L"はい: ディスクの内容を読み込む(Ctrl+Zで戻せます)\nいいえ: 編集中の内容を残す",
                       L"PromEditor", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES)
            Reload(data, len, -1);
        else
        {
            t->unsynced = UNSYNCED_KEPT;
            t->rev++;
            UpdateTitle();
        }
    }
    busy = 0;
    free(data);
}

/* Show another tab and load its file settings */
static int TabOfDoc(sptr_t doc)
{
    int i;
    for (i = 0; i < Tabs_Count(); i++)
        if (Tabs_Get(i)->doc == doc)
            return i;
    return -1;
}

static int WebOfDoc(sptr_t doc)
{
    int i = TabOfDoc(doc);
    return i < 0 ? 0 : Tabs_Get(i)->web;
}

static void Unsplit(void)
{
    g_split = g_side = 0;
    SendMessageW(g_other, SCI_SETDOCPOINTER, 0, 0);
    Tabs_Merge();
    Tabs_SetSplit(0, 0, 0);
    Layout();
}

/* the other view keeps its own document and needs the colors for it */
static int g_otherWeb; /* the browser page that Layout put on the other side */

static int WebOfDoc(sptr_t doc); /* 0 if it is not a browser tab */

static void SyncOther(void)
{
    int i, bit;
    if (!g_split)
        return;
    bit = 1 << !g_side;
    i = TabOfDoc(SendMessageW(g_other, SCI_GETDOCPOINTER, 0, 0));
    if (i < 0 || !(Tabs_Get(i)->groups & bit)) /* its tab was closed */
    {
        for (i = 0; i < Tabs_Count() && !(Tabs_Get(i)->groups & bit); i++)
            ;
        if (i == Tabs_Count())
        {
            Unsplit();
            return;
        }
        SendMessageW(g_other, SCI_SETDOCPOINTER, 0, Tabs_Get(i)->doc);
    }
    Lang_Apply(g_other, g_create, Tabs_Get(i)->path);
    Tabs_SetSplit(1, g_side, Tabs_Get(i)->doc);
    if (Tabs_Get(i)->web != g_otherWeb)
        Layout(); /* a page came to the other side or left it */
}

static int WantsPreview(void)
{
    return g_showPreview && !DiffView_Path()[0] && Preview_IsMarkdown(g_path);
}

static void CloseDiff(void)
{
    if (!DiffView_Path()[0])
        return;
    DiffView_Close();
    Layout();
    SetFocus(g_edit);
}

static void OpenDiff(const wchar_t *path)
{
    Goto_Close();
    Find_Close();
    DiffView_Open(path);
    Layout();
    DiffView_Focus();
}

/* the change bars of the current file; edited: its text changed */
static void UpdateChanges(int edited)
{
    if (!Image_IsImage(g_path))
        Changes_Update(g_edit, g_path, (int)CodePage(g_enc), edited);
}

static void SwitchTab(int index)
{
    const Tab *t;
    Goto_Close(); /* it belongs to the old document */
    DiffView_Close();
    Tabs_Select(index);
    if (Tabs_Page())
        Find_Close();
    t = Tabs_Get(Tabs_Current());
    wcscpy_s(g_path, MAX_PATH, t->path);
    g_enc = t->bom;
    if (t->page && t->page != PAGE_BROWSER && g_split)
        Unsplit(); /* these pages take the whole width */
    if (t->page == PAGE_BROWSER && g_split)
        Tabs_Leave(Tabs_Current(), !g_side); /* a web page is on one side only */
    /* these belong to the document, so set them again */
    Sci(SCI_SETCODEPAGE, SC_CP_UTF8, 0);
    AutoEdit_Init(g_edit);
    Sci(SCI_SETTABWIDTH, Settings_Get()->tabWidth, 0);
    Sci(SCI_SETINDENT, Settings_Get()->tabWidth, 0);
    g_lang = Lang_Apply(g_edit, g_create, g_path);
    UpdateTitle();
    if (Image_IsImage(g_path))
        Image_Load(g_path); /* the view shows a message if this fails */
    Layout();
    if (t->page == PAGE_BROWSER)
    {
        Sci(SCI_SETREADONLY, 1, 0); /* the hidden editor must not take typing */
        /* a selected tab loads; one merely restored at startup waits */
        if (g_ready && !g_quitting)
        {
            Browser_Load(t->web);
            Browser_Focus(t->web);
        }
    }
    MarkCaretLine(GetFocus() == g_edit);
    HighlightBrace();
    SyncOther();
    UpdateChanges(1);
    PostMessageW(g_main, WM_APP_DISK, 0, 0);
}

static int NewTab(void)
{
    int i = Tabs_Add();
    if (i < 0)
    {
        Error(L"これ以上タブを開けません。");
        return 0;
    }
    SwitchTab(i);
    Sci(SCI_SETEOLMODE, SC_EOL_CRLF, 0);
    return 1;
}

static void OpenSettings(void)
{
    int i;
    for (i = 0; i < Tabs_Count() && Tabs_Get(i)->page != PAGE_SETTINGS; i++)
        ;
    if (i < Tabs_Count())
    {
        SwitchTab(i);
        return;
    }
    i = Tabs_Add();
    if (i < 0)
    {
        Error(L"これ以上タブを開けません。");
        return;
    }
    Tabs_Edit(i)->page = PAGE_SETTINGS;
    SwitchTab(i);
    Sci(SCI_SETREADONLY, 1, 0);
}

/* a new browser tab at the end; does not switch. Returns its index, or -1 */
static int AddBrowserTab(const wchar_t *url)
{
    int web = Browser_New(url), i = web ? Tabs_Add() : -1;
    if (i < 0)
    {
        Browser_Close(web);
        return -1;
    }
    Tabs_Edit(i)->page = PAGE_BROWSER;
    Tabs_Edit(i)->web = web;
    return i;
}

static void OpenBrowserTab(const wchar_t *url)
{
    int i;
    CloseDiff();
    i = AddBrowserTab(url);
    if (i < 0)
        Error(L"これ以上タブを開けません。");
    else
        SwitchTab(i);
}

/* a key pressed inside a web page: run it if it is one of the editor's own */
static int BrowserKey(UINT vk, int mods)
{
    static const WORD ours[] = {ID_NEW, ID_OPEN, ID_QUICKOPEN, ID_SEARCH, ID_CLOSETAB, ID_NEXTTAB, ID_PREVTAB,
                                ID_TOGGLE, ID_GITPANEL, ID_TERMINAL, ID_NEWTERM, ID_SPLITTERM, ID_BROWSER,
                                ID_SPLITEDIT, ID_MENU_FILE, ID_MENU_VIEW};
    ACCEL keys[64];
    int i, k, n = CopyAcceleratorTableW(g_accel, keys, ARRAYSIZE(keys));
    for (i = 0; i < n; i++)
        if (keys[i].key == vk && (keys[i].fVirt & (FCONTROL | FSHIFT | FALT)) == mods)
            for (k = 0; k < ARRAYSIZE(ours); k++)
                if (keys[i].cmd == ours[k])
                {
                    /* later: a tab must not close inside its own callback */
                    PostMessageW(g_main, WM_COMMAND, keys[i].cmd, 0);
                    return 1;
                }
    return 0;
}

/* at startup the welcome page is only for when there is nothing else */
static void DropWelcome(void)
{
    int i;
    for (i = 0; i < Tabs_Count() && Tabs_Get(i)->page != PAGE_WELCOME; i++)
        ;
    if (i == Tabs_Count() || Tabs_Count() < 2)
        return;
    if (i == Tabs_Current())
        SwitchTab(Tabs_Next(i));
    Tabs_Remove(i);
}

static void OpenInTab(const wchar_t *path)
{
    int i = Tabs_Find(path), previous = Tabs_Current(), reuse;
    CloseDiff();
    if (i >= 0)
    {
        SwitchTab(i);
        return;
    }
    /* an untouched empty tab is reused */
    reuse = !Tabs_Page() && !g_path[0] && !Dirty() && !Sci(SCI_GETLENGTH, 0, 0);
    if (!reuse && !NewTab())
        return;
    if (!LoadDocument(path) && !reuse)
    {
        int failed = Tabs_Current();
        SwitchTab(previous);
        Tabs_Remove(failed);
    }
    SyncOther();
}

typedef struct
{
    sptr_t doc, anchor, caret, top, xoffset;
} View;

static View GetView(HWND w)
{
    View v;
    v.doc = SendMessageW(w, SCI_GETDOCPOINTER, 0, 0);
    v.anchor = SendMessageW(w, SCI_GETANCHOR, 0, 0);
    v.caret = SendMessageW(w, SCI_GETCURRENTPOS, 0, 0);
    v.top = SendMessageW(w, SCI_GETFIRSTVISIBLELINE, 0, 0);
    v.xoffset = SendMessageW(w, SCI_GETXOFFSET, 0, 0);
    return v;
}

static void Scroll(HWND w, View v)
{
    SendMessageW(w, SCI_SETSEL, v.anchor, v.caret);
    SendMessageW(w, SCI_SETFIRSTVISIBLELINE, v.top, 0);
    SendMessageW(w, SCI_SETXOFFSET, v.xoffset, 0);
}

/* closes a tab on the active side; the file stays open if the other side has it */
static void CloseTab(int index)
{
    int side = g_side, shared;
    if (Tabs_Get(index)->page == PAGE_WELCOME && Tabs_Count() == 1)
        return;
    if (g_split && !(Tabs_Get(index)->groups & (1 << side)))
    {
        Tabs_Remove(index); /* on neither side: its file was deleted */
        SyncOther();
        Backup_Sync();
        return;
    }
    shared = g_split && (Tabs_Get(index)->groups & (1 << !side));
    if (!shared && Tabs_Get(index)->modified)
    {
        SwitchTab(index);
        if (!ConfirmDiscard())
            return;
    }
    if (index == Tabs_Current())
    {
        int next = Tabs_Next(index);
        if (next >= 0)
            SwitchTab(next);
        else if (g_split)
        {
            /* the last tab of this side: the other side takes the whole width */
            View theirs = GetView(g_other);
            Unsplit();
            SwitchTab(TabOfDoc(theirs.doc));
            Scroll(g_edit, theirs);
            if (!shared)
                Tabs_Remove(index);
            Backup_Sync();
            return;
        }
        else
        {
            g_path[0] = L'\0';
            g_enc = 0;
            Tabs_MakeWelcome();
            SwitchTab(Tabs_Current());
            Backup_Sync();
            return;
        }
    }
    if (shared)
        Tabs_Leave(index, side);
    else
        Tabs_Remove(index);
    SyncOther();
    Backup_Sync();
}

/* the tree is renaming or deleting something that tabs may show */
static int FileOp(int op, const TreeFile *f)
{
    int i, flags = 0;
    if (op == FILEOP_RENAMED)
    {
        Tabs_Rename(f->path, f->newPath);
        if (Tabs_Under(g_path, f->path))
        {
            wcscpy_s(g_path, MAX_PATH, Tabs_Get(Tabs_Current())->path);
            g_lang = Lang_Apply(g_edit, g_create, g_path);
            UpdateTitle();
        }
        return 0;
    }
    for (i = Tabs_Count() - 1; i >= 0; i--)
    {
        const Tab *t = Tabs_Get(i);
        if (!Tabs_Under(t->path, f->path))
            continue;
        if (op == FILEOP_DELETED)
        {
            if (!t->modified)
            {
                if (g_split)
                    Tabs_Leave(i, !g_side); /* gone from both sides */
                CloseTab(i);
            }
            continue;
        }
        if (Run_IsRunning(t->path))
            flags |= FILE_RUNNING;
        if (t->modified)
            flags |= FILE_MODIFIED;
        if (f->newPath && !Image_IsImage(t->path) != !Image_IsImage(f->newPath))
            flags |= FILE_KIND;
    }
    return flags;
}

/* before quitting: ask about every unsaved tab */
static int ConfirmAll(void)
{
    int i;
    for (i = 0; i < Tabs_Count(); i++)
    {
        Tab *t = Tabs_Edit(i);
        FileStamp now;
        if (t->path[0] && !Image_IsImage(t->path) && GetStamp(t->path, &now) < 0 &&
            (t->disk.time.dwLowDateTime || t->disk.time.dwHighDateTime))
        {
            t->unsynced = UNSYNCED_GONE;
            t->modified = 1;
        }
    }
    for (i = 0; i < Tabs_Count(); i++)
        if (Tabs_Get(i)->modified)
        {
            SwitchTab(i);
            if (!ConfirmDiscard())
                return 0;
        }
    return 1;
}

static COLORREF Mix(float outside, float line, float inside, COLORREF a, COLORREF b, COLORREF c)
{
    return RAW_RGB(GetRValue(a) * outside + GetRValue(b) * line + GetRValue(c) * inside + 0.5f,
                   GetGValue(a) * outside + GetGValue(b) * line + GetGValue(c) * inside + 0.5f,
                   GetBValue(a) * outside + GetBValue(b) * line + GetBValue(c) * inside + 0.5f);
}

static float Cover(float v)
{
    return v < 0 ? 0 : v > 1 ? 1
                             : v;
}

/* a rounded box with a 1px border; GDI's RoundRect has jagged corners */
/* the upper end of the gap between the two explorers; it is SPLIT high */
static int TreeGapTop(void)
{
    const int least = TREE_HEAD_H + 2 * TREE_INSET + 44;
    RECT c;
    int top = CAPTION + PAD_TOP, room, upper;

    GetClientRect(g_main, &c);
    room = c.bottom - STATUS - PAD_Y - top - SPLIT;
    upper = room * g_treeRatio / 1000;
    if (upper > room - least - ACCOUNT_H)
        upper = room - least - ACCOUNT_H;
    if (upper < least)
        upper = least;
    return top + upper;
}

static int OnTreeGap(int x, int y)
{
    int gap;
    if (!g_showTree || !g_splitTree || x < TREE_PAD || x >= TREE_PAD + g_treeWidth)
        return 0;
    gap = TreeGapTop();
    return y >= gap && y < gap + SPLIT;
}

static void PaintPanel(HDC dc, RECT r, COLORREF top, COLORREF bottom)
{
    const COLORREF back = RGB(16, 18, 22);
    COLORREF line = RGB(46, 50, 62);
    HBRUSH brush = (HBRUSH)GetStockObject(DC_BRUSH);
    RECT half = r;
    int x, y;

    if (r.right - r.left < 2 * PANEL_R || r.bottom - r.top < 2 * PANEL_R)
        return;
    /* the middle is covered by the child windows */
    SetDCBrushColor(dc, top);
    FillRect(dc, &r, brush);
    half.top = (r.top + r.bottom) / 2;
    SetDCBrushColor(dc, bottom);
    FillRect(dc, &half, brush);
    if (g_theme == THEME_MODERN)
        line = top; /* no outlines: the black around sets the panels apart */
    SetDCBrushColor(dc, line);
    FrameRect(dc, &r, brush);
    for (y = 0; y < PANEL_R; y++)
        for (x = 0; x < PANEL_R; x++)
        {
            float dx = PANEL_R - x - 0.5f, dy = PANEL_R - y - 0.5f;
            float d = sqrtf(dx * dx + dy * dy);
            float all = Cover(PANEL_R - d + 0.5f), core = Cover(PANEL_R - 1 - d + 0.5f);
            COLORREF c = Mix(1 - all, all - core, core, back, line, top);
            SetPixelV(dc, r.left + x, r.top + y, c);
            SetPixelV(dc, r.right - 1 - x, r.top + y, c);
            c = Mix(1 - all, all - core, core, back, line, bottom);
            SetPixelV(dc, r.left + x, r.bottom - 1 - y, c);
            SetPixelV(dc, r.right - 1 - x, r.bottom - 1 - y, c);
        }
}

static int GitLeft(void)
{
    return g_showTree ? TREE_PAD + g_treeWidth + SPLIT : TREE_PAD;
}

/* the right panel: tabs, search bars, editor, minimap and terminal */
static RECT EditorPanel(void)
{
    RECT r;
    GetClientRect(g_main, &r);
    r.left = GitLeft() + (g_showGit ? GIT_W + SPLIT : 0);
    r.top = CAPTION + PAD_TOP;
    r.right -= TREE_PAD;
    r.bottom -= STATUS + PAD_Y;
    if (g_previewShown)
    {
        int room = r.right - r.left - SPLIT, max = room - 300;
        int w = g_previewWidth ? g_previewWidth : room / 2;
        w = w > max ? max : w;
        w = w < PREVIEW_MIN ? PREVIEW_MIN : w;
        w = w > room - PREVIEW_MIN ? room / 2 : w; /* a very narrow window */
        r.right -= (w > 0 ? w : 0) + SPLIT;
    }
    return r;
}

/* right of the editor panel, up to the window's edge */
static RECT PreviewPanel(void)
{
    RECT r = EditorPanel(), client;
    GetClientRect(g_main, &client);
    r.left = r.right + SPLIT;
    r.right = client.right - TREE_PAD;
    return r;
}

static int OnPreviewSplitter(int x, int y)
{
    RECT r = EditorPanel();
    return g_previewShown && y >= r.top && y < r.bottom && x >= r.right && x < r.right + SPLIT;
}

/* returns at once; WM_APP_GIT follows if anything changed */
static void UpdateGit(void)
{
    Git_Refresh(Tree_Folder());
}

/* a branch symbol and the name, at the left of the status bar */
static void DrawBranch(HDC dc, int height, int right)
{
    const COLORREF color = RGB(170, 175, 186);
    int y = height / 2;
    RECT r = {38, 0, right, height};
    HPEN pen;
    HGDIOBJ oldPen, oldBrush;
    if (!Git_Branch()[0])
        return;
    pen = CreatePen(PS_SOLID, 1, color);
    oldPen = SelectObject(dc, pen);
    oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    MoveToEx(dc, 23, y - 3, NULL); /* the trunk */
    LineTo(dc, 23, y + 3);
    MoveToEx(dc, 30, y - 2, NULL); /* the branch joining it */
    LineTo(dc, 30, y);
    LineTo(dc, 27, y + 3);
    LineTo(dc, 23, y + 3);
    Ellipse(dc, 21, y - 7, 26, y - 2);
    Ellipse(dc, 21, y + 3, 26, y + 8);
    Ellipse(dc, 28, y - 6, 33, y - 1);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(pen);
    DrawTextW(dc, Git_Branch(), -1, &r, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
}

static void DrawStatus(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC screen = BeginPaint(hwnd, &ps), dc;
    HBITMAP bmp;
    HGDIOBJ oldBmp, oldFont;
    RECT client, above, r;
    wchar_t text[128];
    sptr_t pos = Sci(SCI_GETCURRENTPOS, 0, 0);

    GetClientRect(hwnd, &client);
    Caption_Paint(hwnd, screen);
    above = client;
    above.top = CAPTION;
    above.bottom -= STATUS;
    SetDCBrushColor(screen, RGB(16, 18, 22));
    FillRect(screen, &above, (HBRUSH)GetStockObject(DC_BRUSH));
    if (g_showTree)
    {
        RECT panel = {TREE_PAD, CAPTION + PAD_TOP, TREE_PAD + g_treeWidth, above.bottom - PAD_Y};
        if (g_splitTree) /* two rounded panels with a gap between */
        {
            RECT upper = panel;
            upper.bottom = TreeGapTop();
            panel.top = upper.bottom + SPLIT;
            PaintPanel(screen, upper, RGB(24, 26, 31), RGB(24, 26, 31));
        }
        PaintPanel(screen, panel, RGB(24, 26, 31), RGB(24, 26, 31));
        if (g_splitTree) /* a line down the left side of the active one */
        {
            int low = Tree_Active();
            RECT bar = {TREE_PAD + 1, low ? panel.top : CAPTION + PAD_TOP,
                        TREE_PAD + 3, low ? panel.bottom : TreeGapTop()};
            InflateRect(&bar, 0, -PANEL_R); /* clear of the round corners */
            SetDCBrushColor(screen, RGB(0x82, 0xaf, 0x3c));
            FillRect(screen, &bar, (HBRUSH)GetStockObject(DC_BRUSH));
        }
    }
    if (g_showGit)
    {
        RECT panel = {GitLeft(), CAPTION + PAD_TOP, GitLeft() + GIT_W, above.bottom - PAD_Y};
        PaintPanel(screen, panel, RGB(24, 26, 31), RGB(24, 26, 31));
    }
    /* the colours that meet the top and bottom of the content */
    PaintPanel(screen, EditorPanel(), RGB(31, 34, 41), g_showTerm ? RAW_RGB(25, 28, 33) : Theme_Color(RAW_RGB(18, 20, 24), 1));
    if (g_previewShown)
        PaintPanel(screen, PreviewPanel(), RGB(24, 26, 31), RGB(24, 26, 31));

    if (g_split)
    {
        RECT line = {g_divider.left + GAP / 2, g_divider.top, g_divider.left + GAP / 2 + 1, g_divider.bottom};
        SetDCBrushColor(screen, RGB(24, 26, 31));
        FillRect(screen, &g_divider, (HBRUSH)GetStockObject(DC_BRUSH));
        SetDCBrushColor(screen, RGB(46, 50, 62));
        FillRect(screen, &line, (HBRUSH)GetStockObject(DC_BRUSH));
    }

    SetRect(&r, 0, 0, client.right, STATUS);
    dc = CreateCompatibleDC(screen);
    bmp = CreateCompatibleBitmap(screen, r.right, r.bottom);
    oldBmp = SelectObject(dc, bmp);
    SetDCBrushColor(dc, g_theme == THEME_MODERN ? RGB(16, 18, 22) : RGB(24, 26, 31));
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    if (g_theme != THEME_MODERN)
    {
        RECT accent = {0, 0, 10, r.bottom};
        SetDCBrushColor(dc, RGB(0x82, 0xaf, 0x3c));
        FillRect(dc, &accent, (HBRUSH)GetStockObject(DC_BRUSH));
    }
    text[0] = L'\0';
    if (!Tabs_Page())
        swprintf_s(text, ARRAYSIZE(text), L"行 %d、列 %d      %s      %s      %s",
                   (int)Sci(SCI_LINEFROMPOSITION, pos, 0) + 1, (int)Sci(SCI_GETCOLUMN, pos, 0) + 1,
                   g_enc == ENC_SJIS ? L"Shift_JIS" : g_enc == ENC_EUCJP ? L"EUC-JP"
                                                  : g_enc == ENC_UTF16LE ? L"UTF-16 LE"
                                                  : g_enc == ENC_UTF16BE ? L"UTF-16 BE"
                                                  : g_enc                ? L"UTF-8 (BOM)"
                                                                         : L"UTF-8",
                   Sci(SCI_GETEOLMODE, 0, 0) == SC_EOL_LF ? L"LF" : L"CRLF", g_lang);
    oldFont = SelectObject(dc, Ui_Font());
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(170, 175, 186));
    DrawBranch(dc, r.bottom, r.right / 3);
    r.right -= 14;
    if (Image_IsImage(g_path))
        Image_Info(text, ARRAYSIZE(text));
    DrawTextW(dc, text, -1, &r, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    BitBlt(screen, 0, above.bottom, client.right, STATUS, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
    EndPaint(hwnd, &ps);
}

/* while a diff is shown it takes the place of the tabs and the editor */
static void LayoutDiff(int left, int top, int right, int bottom)
{
    int v;
    Tabs_Move(0, left, top, 0);
    Tabs_Move(1, left, top, 0);
    SetRectEmpty(&g_divider);
    if (g_showTerm)
    {
        int h = g_termHeight, max = bottom - top - 90;
        h = h > max ? max : h;
        h = h < 80 ? 80 : h;
        bottom -= h;
        MoveWindow(g_term, left, bottom, right - left, h, TRUE);
    }
    ShowWindow(g_term, g_showTerm ? SW_SHOW : SW_HIDE);
    for (v = 0; v < 2; v++)
        Minimap_Hide(v);
    ShowWindow(g_edit, SW_HIDE);
    ShowWindow(g_other, SW_HIDE);
    Image_Hide();
    Welcome_Hide();
    Settings_Hide();
    Browser_HideOthers(0, 0);
    DiffView_Move(left, top, right - left, bottom - top);
    Caption_SetPanels(g_showTree, g_showTerm, g_showGit);
    RedrawWindow(g_main, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

static void Layout(void)
{
    RECT r;
    int left, top, width, colX[2], colW[2], v;
    GetClientRect(g_main, &r);
    r.bottom -= STATUS;
    g_previewShown = WantsPreview(); /* EditorPanel() depends on it */
    if (g_showTree)
    {
        int max = r.right / 2 < TREE_MAX ? r.right / 2 : TREE_MAX;
        if (g_treeWidth > max)
            g_treeWidth = max;
        if (g_treeWidth < TREE_MIN)
            g_treeWidth = TREE_MIN;
    }
    else
        Account_Move(0, 0, 0, 0);
    EnableMenuItem(g_menu, ID_CLOSEFOLDER, g_hasFolder ? MF_ENABLED : MF_GRAYED);
    {
        int x = TREE_PAD + TREE_INSET, w = g_treeWidth - 2 * TREE_INSET, i;
        int top = CAPTION + PAD_TOP + TREE_INSET;
        int all = r.bottom - PAD_Y - TREE_INSET - top - ACCOUNT_H;
        int active = Tree_Use(0);

        if (g_showTree)
            Account_Move(1, x, top + all, w);
        for (i = 0; i < 2; i++)
        {
            int show = g_showTree && (i == 0 || g_splitTree);
            int y = !i || !g_splitTree ? top : TreeGapTop() + SPLIT + TREE_INSET;
            int end = !i && g_splitTree ? TreeGapTop() - TREE_INSET : top + all; /* the account box is below */
            int h = end - y - TREE_HEAD_H;
            h = h < 0 ? 0 : h;
            Tree_Use(i);
            if (show)
            {
                /* the scroll bar is pushed out of the visible region */
                MoveWindow(Tree_Window(), x, y + TREE_HEAD_H, w + GetSystemMetrics(SM_CXVSCROLL), h, TRUE);
                SetWindowRgn(Tree_Window(), CreateRectRgn(0, 0, w, h), FALSE);
                InvalidateRect(Tree_Window(), NULL, FALSE);
            }
            Tree_MoveHeader(show, x, y, w);
            ShowWindow(Tree_Window(), show && !Tree_Closed() ? SW_SHOW : SW_HIDE);
        }
        Tree_Use(active);
    }
    if (g_showGit)
        MoveWindow(g_gitPanel, GitLeft() + TREE_INSET, CAPTION + PAD_TOP + TREE_INSET, GIT_W - 2 * TREE_INSET,
                   r.bottom - PAD_Y - 2 * TREE_INSET - CAPTION - PAD_TOP, TRUE);
    ShowWindow(g_gitPanel, g_showGit ? SW_SHOW : SW_HIDE);
    {
        /* inside the border; when the tree is hidden the gap stays for dragging it out */
        RECT panel = EditorPanel();
        left = panel.left + 1;
        top = panel.top + PANEL_TOP;
        r.right = panel.right - 1;
        r.bottom = panel.bottom - PANEL_CAP;
    }
    if (g_previewShown)
    {
        RECT p = PreviewPanel();
        InflateRect(&p, -TREE_INSET, -TREE_INSET);
        Preview_Move(p.left, p.top, p.right - p.left, p.bottom - p.top);
        Preview_Changed(g_edit);
    }
    else
        Preview_Move(0, 0, 0, 0);
    if (DiffView_Path()[0])
    {
        LayoutDiff(left, top, r.right, r.bottom);
        return;
    }
    {
        /* the columns of the two sides, each with its own tabs */
        int total = r.right - left, a = total, min = total / 4;
        if (g_split)
        {
            a = (total - GAP) * g_ratio / 1000;
            a = a < min ? min : a > total - GAP - min ? total - GAP - min
                                                      : a;
        }
        colX[0] = left;
        colW[0] = a;
        colX[1] = left + a + GAP;
        colW[1] = g_split ? total - a - GAP : 0;
        Tabs_Move(0, left + TABS_INSET, top, a - (g_split ? TABS_INSET : 2 * TABS_INSET));
        Tabs_Move(1, colX[1], top, g_split ? colW[1] - TABS_INSET : 0);
        SetRect(&g_divider, left + a, top - PANEL_TOP, left + a + (g_split ? GAP : 0), r.bottom);
    }
    Find_Move(left, top + TABS_H, r.right - left);
    top += TABS_H + Find_Height();
    Goto_Move(left, top, r.right - left);
    top += Goto_Height();
    width = r.right - left;
    if (g_showTerm)
    {
        /* leave some of the editor visible; the wanted height is kept */
        int h = g_termHeight, max = r.bottom - top - 60;
        h = h > max ? max : h;
        h = h < 80 ? 80 : h;
        r.bottom -= h;
        MoveWindow(g_term, left, r.bottom, width, h, TRUE);
    }
    ShowWindow(g_term, g_showTerm ? SW_SHOW : SW_HIDE);
    /* view 0 is g_edit, on the active side; view 1 is the other one */
    for (v = 0; v < 2; v++)
    {
        HWND view = v ? g_other : g_edit;
        int col = v ? !g_side : g_side, x = colX[col], w = colW[col];
        if (v && !g_split)
        {
            ShowWindow(g_other, SW_HIDE);
            Minimap_Hide(1);
            break;
        }
        if (v)
        {
            g_otherWeb = WebOfDoc(SendMessageW(g_other, SCI_GETDOCPOINTER, 0, 0));
            if (g_otherWeb)
            {
                ShowWindow(g_other, SW_HIDE);
                Minimap_Hide(1);
                if (!IsIconic(g_main))
                    Browser_Show(g_otherWeb, x, top, w, r.bottom - top);
                break;
            }
        }
        /* the minimap needs a text file and enough room */
        if (g_showMap && (v || (!Image_IsImage(g_path) && !Tabs_Page())) && w >= (g_split ? 300 : 400))
        {
            w -= MINIMAP_W;
            Minimap_Show(v, x + w, top, r.bottom - top);
        }
        else
            Minimap_Hide(v);
        MoveWindow(view, x, top, w, r.bottom - top, TRUE);
        if (v)
            ShowWindow(g_other, SW_SHOW);
    }
    left = colX[g_side];
    r.right = left + colW[g_side];
    if (Tabs_Page() != PAGE_SETTINGS)
        Settings_Hide();
    if (!g_split)
        g_otherWeb = 0;
    /* also when minimized, so that the pages are suspended */
    if (IsIconic(g_main))
        Browser_HideOthers(0, 0);
    else
        Browser_HideOthers(Tabs_Page() == PAGE_BROWSER ? Tabs_Get(Tabs_Current())->web : 0, g_otherWeb);
    if (Tabs_Page())
    {
        if (Tabs_Page() == PAGE_SETTINGS)
        {
            Settings_Get()->minimap = g_showMap;
            Settings_Show(left, top, r.right - left, r.bottom - top);
            Welcome_Hide();
        }
        else if (Tabs_Page() == PAGE_BROWSER)
        {
            Welcome_Hide();
            if (!IsIconic(g_main))
                Browser_Show(Tabs_Get(Tabs_Current())->web, left, top, r.right - left, r.bottom - top);
        }
        else
            Welcome_Show(left, top, r.right - left, r.bottom - top);
        ShowWindow(g_edit, SW_HIDE);
        Image_Hide();
    }
    else if (Image_IsImage(g_path))
    {
        ShowWindow(g_edit, SW_HIDE);
        Welcome_Hide();
        Image_Show(left, top, r.right - left, r.bottom - top);
    }
    else
    {
        Welcome_Hide();
        Image_Hide();
        ShowWindow(g_edit, SW_SHOW);
    }
    Caption_SetPanels(g_showTree, g_showTerm, g_showGit);
    /* erase and repaint now, or parts of the old layout stay on screen */
    RedrawWindow(g_main, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

static int OnSplitter(int x)
{
    int edge = g_showTree ? TREE_PAD + g_treeWidth : 0;
    return x >= edge && x < edge + SPLIT;
}

static void DragTree(int x)
{
    int show;
    x -= TREE_PAD; /* the width of the panel */
    show = x >= TREE_MIN / 2;
    if (show)
        g_treeWidth = x;
    else if (!g_showTree)
        return;
    g_showTree = show;
    Layout();
}

/* the open folder, or else the folder of the current file; NULL if neither */
static const wchar_t *TerminalDir(void)
{
    static wchar_t dir[MAX_PATH];
    wchar_t *slash;

    if (g_hasFolder)
        return Tree_Folder();
    wcscpy_s(dir, MAX_PATH, g_path);
    slash = wcsrchr(dir, L'\\');
    if (slash)
        slash[1] = L'\0';
    return dir[0] ? dir : NULL;
}

static void ShowTerminal(int show)
{
    g_showTerm = show;
    CheckMenuItem(g_menu, ID_TERMINAL, show ? MF_CHECKED : MF_UNCHECKED);
    Layout();
    if (!show)
    {
        SetFocus(g_edit);
        return;
    }
    Terminal_Start(TerminalDir());
    SetFocus(g_term);
}

/* a new tab or a split; a hidden panel is shown first */
static void AddTerminal(int split)
{
    if (!g_showTerm)
    {
        ShowTerminal(1);
        if (!split)
            return;
    }
    if (split)
        Terminal_Split(TerminalDir());
    else
        Terminal_New(TerminalDir());
}

/* read the file again as another encoding; Ctrl+Z brings the old text back */
static void ReopenAs(int enc)
{
    char *data;
    DWORD len;

    if (Tabs_Page() || Image_IsImage(g_path) || !g_path[0])
        return;
    if (Dirty() && Dialog_Box(g_main, L"保存していない変更を破棄して読み直しますか?", L"PromEditor",
                              MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
        return;
    if ((data = ReadWhole(g_path, &len)) == NULL)
    {
        Error(L"読み込みに失敗しました。");
        return;
    }
    Reload(data, len, enc);
    GetStamp(g_path, &Tabs_Edit(Tabs_Current())->disk);
    Tabs_Edit(Tabs_Current())->disk.hash = Hash(HASH_START, data, len);
    free(data);
    InvalidateRect(g_main, NULL, FALSE);
}

static void SetEol(int mode)
{
    if (Tabs_Page() || Image_IsImage(g_path))
        return;
    Sci(SCI_CONVERTEOLS, mode, 0);
    Sci(SCI_SETEOLMODE, mode, 0);
    UpdateTitle();
    InvalidateRect(g_main, NULL, FALSE);
}

/* the encoding to save with from now on */
static void SetEncoding(int enc)
{
    Tab *t = Tabs_Edit(Tabs_Current());
    if (Tabs_Page() || Image_IsImage(g_path) || enc == g_enc)
        return;
    g_enc = enc;
    if (g_path[0] || Sci(SCI_GETLENGTH, 0, 0))
        t->unsynced = UNSYNCED_ENCODING;
    t->rev++; /* the backup stores it */
    UpdateTitle();
    InvalidateRect(g_main, NULL, FALSE);
}

/* the other view was clicked: it becomes the active one */
static void SwapSides(void)
{
    View mine = GetView(g_edit), theirs = GetView(g_other);
    int i = TabOfDoc(theirs.doc);
    if (i < 0)
        return;
    g_side = !g_side;
    SendMessageW(g_other, SCI_SETDOCPOINTER, 0, mine.doc);
    Tabs_SetSplit(1, g_side, mine.doc);
    SwitchTab(i);
    Layout(); /* the sides changed */
    Scroll(g_edit, theirs);
    Scroll(g_other, mine);
}

static int AddBrowserTab(const wchar_t *url);

static void ToggleSplit(void)
{
    View v;
    if (!g_split && Tabs_Page() == PAGE_BROWSER)
    {
        /* the right side gets a second tab with the same address */
        int i = AddBrowserTab(Browser_Url(Tabs_Get(Tabs_Current())->web));
        if (i < 0)
            return;
        DropWelcome();
        g_split = 1;
        g_side = 0; /* the current tab stays on the left for now */
        Tabs_Merge();
        i = TabOfDoc(Tabs_Get(Tabs_Count() - 1)->doc);
        Tabs_Leave(i, 0);
        Tabs_Join(i, 1);
        SendMessageW(g_other, SCI_SETDOCPOINTER, 0, Tabs_Get(i)->doc);
        SyncOther();
        SwapSides(); /* work in the new one */
        return;
    }
    if (!g_split && (Tabs_Page() || Image_IsImage(g_path)))
        return;
    v = GetView(g_edit);
    if (g_split)
        Unsplit();
    else
    {
        DropWelcome();        /* it is not shown in a split */
        g_split = g_side = 1; /* the new side is on the right */
        Tabs_Merge();
        Tabs_Join(Tabs_Current(), 1);
        SendMessageW(g_other, SCI_SETDOCPOINTER, 0, v.doc);
        SyncOther();
        Layout();
        Scroll(g_other, v);
    }
    Scroll(g_edit, v);
    SetFocus(g_edit);
}

static LRESULT CALLBACK OtherProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data)
{
    (void)id;
    (void)data;
    if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN)
    {
        SwapSides();
        SetFocus(g_edit);
        return SendMessageW(g_edit, msg, wp, lp); /* it is under the mouse now */
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

/* set again every color that a window keeps */
static void ApplyTheme(void)
{
    HWND first = g_edit;
    g_theme = Settings_Get()->theme;
    Theme_Set(g_theme);
    Ui_InitDarkMode(Theme_Dark(0));
    SetupEditor(g_lexilla);
    g_edit = g_other;
    SetupEditor(g_lexilla);
    g_edit = first;
    ApplyPrefs(g_other);
    AutoEdit_Init(g_edit);
    Tree_Retheme();
    DiffView_Retheme();
    Find_Retheme();
    Preview_Retheme();
    SyncOther();
    UpdateChanges(1);
    RedrawWindow(g_main, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

/* Ctrl+/: comment out the selected lines, or bring them back */
static void ToggleComment(void)
{
    char lexer[32] = "", head[256];
    const char *open = NULL, *close = "";
    const wchar_t *ext = wcsrchr(g_path, L'.');
    sptr_t a = Sci(SCI_GETSELECTIONSTART, 0, 0), b = Sci(SCI_GETSELECTIONEND, 0, 0);
    sptr_t first = Sci(SCI_LINEFROMPOSITION, a, 0), last = Sci(SCI_LINEFROMPOSITION, b, 0), i, pos, end;
    sptr_t indent = -1;
    int all = 1, style;
    size_t n, m, k;

    if (Sci(SCI_GETREADONLY, 0, 0))
        return;
    if (last > first && b == Sci(SCI_POSITIONFROMLINE, last, 0))
        last--;
    Sci(SCI_GETLEXERLANGUAGE, 0, (sptr_t)lexer);
    style = (int)Sci(SCI_GETSTYLEAT, Sci(SCI_GETLINEINDENTPOSITION, first, 0), 0) & 0xff;
    if (!strcmp(lexer, "cpp") || !strcmp(lexer, "rust") || !strcmp(lexer, "zig") || !strcmp(lexer, "json") ||
        (!strcmp(lexer, "hypertext") && ((style >= 40 && style <= 53) || style == 104 || (style >= 118 && style <= 127))) ||
        (ext && (!_wcsicmp(ext, L".scss") || !_wcsicmp(ext, L".less"))))
        open = "//";
    else if (ext && (!_wcsicmp(ext, L".ini") || !_wcsicmp(ext, L".cfg")))
        open = ";";
    else if (!strcmp(lexer, "asm"))
        open = ";";
    else if (!strcmp(lexer, "lua") || !strcmp(lexer, "sql") || !strcmp(lexer, "haskell"))
        open = "--";
    else if (!strcmp(lexer, "batch"))
        open = "rem ";
    else if (!strcmp(lexer, "css"))
        open = "/*", close = "*/";
    else if (!strcmp(lexer, "hypertext") || !strcmp(lexer, "xml") || !strcmp(lexer, "markdown"))
        open = "<!--", close = "-->";
    else if (!strcmp(lexer, "python") || !strcmp(lexer, "bash") || !strcmp(lexer, "ruby") || !strcmp(lexer, "yaml") ||
             !strcmp(lexer, "toml") || !strcmp(lexer, "makefile") || !strcmp(lexer, "cmake") || !strcmp(lexer, "r") ||
             !strcmp(lexer, "perl") || !strcmp(lexer, "powershell") || !strcmp(lexer, "props"))
        open = "#";
    if (!open)
        return;
    n = strlen(open);
    m = strlen(close);

    /* are all the lines with text commented already, and how deep are they? */
    for (i = first; i <= last; i++)
    {
        pos = Sci(SCI_GETLINEINDENTPOSITION, i, 0);
        end = Sci(SCI_GETLINEENDPOSITION, i, 0);
        if (pos == end)
            continue;
        k = Sci(SCI_GETLINEINDENTATION, i, 0);
        if (indent < 0 || (sptr_t)k < indent)
            indent = k;
        for (k = 0; k < n && pos + (sptr_t)k < end; k++)
            head[k] = (char)Sci(SCI_GETCHARAT, pos + k, 0);
        if (k < n || _strnicmp(head, open, n))
            all = 0;
    }
    if (indent < 0)
        all = 0;

    Sci(SCI_BEGINUNDOACTION, 0, 0);
    for (i = first; i <= last; i++)
    {
        pos = Sci(SCI_GETLINEINDENTPOSITION, i, 0);
        end = Sci(SCI_GETLINEENDPOSITION, i, 0);
        if (pos == end && first != last)
            continue;
        if (all)
        {
            if (m && end - pos >= (sptr_t)(n + m))
            {
                sptr_t from = end - m;
                for (k = 0; k < m && (char)Sci(SCI_GETCHARAT, from + k, 0) == close[k]; k++)
                    ;
                if (k == m)
                {
                    if (from > pos + (sptr_t)n && Sci(SCI_GETCHARAT, from - 1, 0) == ' ')
                        from--;
                    Sci(SCI_DELETERANGE, from, end - from);
                }
            }
            k = n;
            if (open[n - 1] != ' ' && Sci(SCI_GETCHARAT, pos + n, 0) == ' ')
                k++;
            Sci(SCI_DELETERANGE, pos, k);
        }
        else
        {
            sptr_t at = indent < 0 ? pos : Sci(SCI_FINDCOLUMN, i, indent);
            if (m)
            {
                sprintf_s(head, sizeof(head), " %s", close);
                Sci(SCI_INSERTTEXT, end, (sptr_t)head);
            }
            sprintf_s(head, sizeof(head), "%s%s", open, open[n - 1] == ' ' ? "" : " ");
            Sci(SCI_INSERTTEXT, at, (sptr_t)head);
            if (first == last && a == b && a == at) /* the caret moves along */
                Sci(SCI_GOTOPOS, a + strlen(head), 0);
        }
    }
    Sci(SCI_ENDUNDOACTION, 0, 0);
}

static void Command(int id)
{
    wchar_t path[MAX_PATH] = L"";

    /* most commands act on the editor, so bring it back first */
    if (DiffView_Path()[0] && id != ID_MENU_FILE && id != ID_MENU_VIEW && id != ID_TOGGLE &&
        id != ID_GITPANEL && id != ID_TREESPLIT && id != ID_MINIMAP && id != ID_TERMINAL && id != ID_NEWTERM && id != ID_SPLITTERM)
    {
        CloseDiff();
        if (id == ID_CLOSETAB) /* that closed "the tab" in front */
            return;
    }
    if (Tabs_Page() && (id == ID_FIND || id == ID_REPLACE || id == ID_FINDNEXT || id == ID_FINDPREV || id == ID_GOTO || id == ID_COMMENT))
        return;
    if (id >= ID_SAVE_ENC && id < ID_SAVE_ENC + ENC_COUNT)
    {
        SetEncoding(id - ID_SAVE_ENC);
        return;
    }
    if (id >= ID_OPEN_ENC && id < ID_OPEN_ENC + ENC_COUNT)
    {
        ReopenAs(id - ID_OPEN_ENC);
        return;
    }
    switch (id)
    {
    case ID_MENU_FILE:
        Caption_OpenMenu(g_main, 0);
        break;
    case ID_MENU_VIEW:
        Caption_OpenMenu(g_main, 1);
        break;
    case ID_FIND:
    case ID_REPLACE:
        Find_Show(id == ID_REPLACE);
        break;
    case ID_QUICKOPEN:
    case ID_SEARCH:
        Palette_Show(id == ID_SEARCH);
        break;
    case ID_COMMENT:
        ToggleComment();
        break;
    case ID_GOTO:
        if (!Image_IsImage(g_path))
            Goto_Show();
        break;
    case ID_SETTINGS:
        OpenSettings();
        SetFocus(g_edit);
        break;
    case ID_SPLITEDIT:
        ToggleSplit();
        break;
    case ID_PREVIEW:
        g_showPreview = !g_showPreview;
        CheckMenuItem(g_menu, ID_PREVIEW, g_showPreview ? MF_CHECKED : MF_UNCHECKED);
        Layout();
        if (g_showPreview && !g_previewShown)
            Dialog_Box(g_main, L"Markdown（.md）のファイルを開くと、右側にプレビューが表示されます。", L"PromEditor",
                       MB_ICONINFORMATION);
        break;
    case ID_WRAP:
        Settings_ToggleWrap();
        ApplyPrefs(g_edit);
        ApplyPrefs(g_other);
        CheckMenuItem(g_menu, ID_WRAP, Settings_Get()->wordWrap ? MF_CHECKED : MF_UNCHECKED);
        Minimap_Update();
        break;
    case ID_MINIMAP:
        g_showMap = !g_showMap;
        CheckMenuItem(g_menu, ID_MINIMAP, g_showMap ? MF_CHECKED : MF_UNCHECKED);
        Layout();
        break;
    case ID_TERMINAL:
        /* shown but not focused: move there first, like VS Code */
        if (g_showTerm && !Terminal_HasFocus())
            SetFocus(g_term);
        else
            ShowTerminal(!g_showTerm);
        break;
    case ID_NEWTERM:
    case ID_SPLITTERM:
        AddTerminal(id == ID_SPLITTERM);
        break;
    case ID_FINDNEXT:
    case ID_FINDPREV:
        Find_Next(id == ID_FINDPREV);
        break;
    case ID_BROWSER:
        SetFocus(g_edit);
        OpenBrowserTab(NULL);
        break;
    case ID_NEW:
        NewTab();
        SetFocus(g_edit);
        break;
    case ID_CLOSETAB:
        CloseTab(Tabs_Current());
        SetFocus(g_edit);
        break;
    case ID_NEXTTAB:
    case ID_PREVTAB:
        SwitchTab(Tabs_Cycle(id == ID_NEXTTAB ? 1 : -1));
        SetFocus(g_edit);
        break;
    case ID_OPEN:
        if (AskPath(path, 0))
            OpenInTab(path);
        break;
    case ID_FOLDER:
        if (Tree_OpenFolder(g_main))
        {
            g_hasFolder = g_showTree = 1;
            Layout();
            UpdateGit();
        }
        break;
    case ID_TREESPLIT:
        g_splitTree = !g_splitTree;
        CheckMenuItem(g_menu, ID_TREESPLIT, g_splitTree ? MF_CHECKED : MF_UNCHECKED);
        if (g_splitTree)
            g_showTree = 1;
        else
            Tree_SetActive(0); /* the lower folder is kept for the next split */
        g_hasFolder = Tree_Folder()[0] != 0;
        Layout();
        UpdateGit();
        InvalidateRect(g_main, NULL, FALSE);
        break;
    case ID_CLOSEFOLDER:
        if (!g_hasFolder)
            break;
        Tree_Close();
        g_hasFolder = 0;
        Layout();
        UpdateGit();
        SetFocus(g_edit);
        break;
    case ID_GITPANEL:
        g_showGit = !g_showGit;
        CheckMenuItem(g_menu, ID_GITPANEL, g_showGit ? MF_CHECKED : MF_UNCHECKED);
        Layout();
        UpdateGit();
        if (!g_showGit)
        {
            CloseDiff();
            SetFocus(g_edit);
        }
        break;
    case ID_TOGGLE:
        g_showTree = !g_showTree;
        Layout();
        if (!g_showTree)
            SetFocus(g_edit);
        break;
    case ID_RUN:
        RunCurrent();
        break;
    case ID_STOP:
        StopCurrent();
        break;
    case ID_SAVE:
        Save(0);
        break;
    case ID_SAVEAS:
        Save(1);
        break;
    case ID_EOL_CRLF:
    case ID_EOL_LF:
        SetEol(id == ID_EOL_LF ? SC_EOL_LF : SC_EOL_CRLF);
        break;
    case ID_EXIT:
        SendMessageW(g_main, WM_CLOSE, 0, 0);
        break;
    }
}

static HMENU CreateMainMenu(void)
{
    HMENU bar = CreateMenu(), file = CreatePopupMenu();
    AppendMenuW(file, MF_STRING, ID_NEW, L"新規(&N)\tCtrl+N");
    AppendMenuW(file, MF_STRING, ID_BROWSER, L"新しいブラウザー タブ(&B)\tCtrl+Shift+B");
    AppendMenuW(file, MF_STRING, ID_OPEN, L"開く(&O)...\tCtrl+O");
    AppendMenuW(file, MF_STRING, ID_QUICKOPEN, L"ファイルをすぐ開く(&Q)...\tCtrl+P");
    AppendMenuW(file, MF_STRING, ID_FOLDER, L"フォルダーを開く(&F)...");
    AppendMenuW(file, MF_STRING, ID_CLOSEFOLDER, L"フォルダーを閉じる(&L)");
    AppendMenuW(file, MF_STRING, ID_SAVE, L"保存(&S)\tCtrl+S");
    AppendMenuW(file, MF_STRING, ID_SAVEAS, L"名前を付けて保存(&A)...\tCtrl+Shift+S");
    {
        HMENU enc = CreatePopupMenu();
        HMENU open = CreatePopupMenu(), eol = CreatePopupMenu();
        static const wchar_t *const names[] = {L"UTF-8", L"UTF-8 (BOM)", L"Shift_JIS", L"EUC-JP",
                                               L"UTF-16 LE", L"UTF-16 BE"};
        int i;
        for (i = 0; i < ENC_COUNT; i++)
        {
            AppendMenuW(enc, MF_STRING, ID_SAVE_ENC + i, names[i]);
            AppendMenuW(open, MF_STRING, ID_OPEN_ENC + i, names[i]);
        }
        AppendMenuW(eol, MF_STRING, ID_EOL_CRLF, L"CRLF");
        AppendMenuW(eol, MF_STRING, ID_EOL_LF, L"LF");
        AppendMenuW(file, MF_POPUP, (UINT_PTR)enc, L"保存する文字コード(&E)");
        AppendMenuW(file, MF_POPUP, (UINT_PTR)open, L"文字コードを指定して開き直す(&R)");
        AppendMenuW(file, MF_POPUP, (UINT_PTR)eol, L"改行コード(&N)");
    }
    AppendMenuW(file, MF_SEPARATOR, 0, NULL);
    AppendMenuW(file, MF_STRING, ID_CLOSETAB, L"タブを閉じる(&C)\tCtrl+W");
    AppendMenuW(file, MF_STRING, ID_EXIT, L"終了(&X)");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)file, L"ファイル(&F)");
    file = CreatePopupMenu();
    AppendMenuW(file, MF_STRING, ID_TOGGLE, L"ファイルツリー(&T)\tCtrl+B");
    AppendMenuW(file, MF_STRING, ID_GITPANEL, L"Git パネル(&I)\tCtrl+Shift+G");
    AppendMenuW(file, MF_STRING, ID_FIND, L"検索(&S)\tCtrl+F");
    AppendMenuW(file, MF_STRING, ID_REPLACE, L"置換(&R)\tCtrl+H");
    AppendMenuW(file, MF_STRING, ID_SEARCH, L"フォルダー内を検索(&A)\tCtrl+Shift+F");
    AppendMenuW(file, MF_STRING, ID_COMMENT, L"行コメントの切り替え(&O)\tCtrl+/");
    AppendMenuW(file, MF_STRING, ID_GOTO, L"行へ移動(&G)...\tCtrl+G");
    AppendMenuW(file, MF_STRING, ID_SPLITEDIT, L"エディターを分割(&E)\tCtrl+\\");
    AppendMenuW(file, MF_STRING | MF_CHECKED, ID_MINIMAP, L"ミニマップ(&M)");
    AppendMenuW(file, MF_STRING, ID_TREESPLIT, L"エクスプローラーを上下に分割(&X)");
    AppendMenuW(file, MF_STRING | (Settings_Get()->wordWrap ? MF_CHECKED : 0), ID_WRAP, L"行の折り返し(&W)\tAlt+Z");
    AppendMenuW(file, MF_STRING, ID_PREVIEW, L"Markdown プレビュー(&V)\tCtrl+Shift+V");
    AppendMenuW(file, MF_STRING, ID_TERMINAL, L"ターミナル(&L)\tCtrl+@");
    AppendMenuW(file, MF_STRING, ID_NEWTERM, L"新しいターミナル(&N)\tCtrl+Shift+@");
    AppendMenuW(file, MF_STRING, ID_SPLITTERM, L"ターミナルを分割(&P)\tCtrl+Shift+5");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)file, L"表示(&V)");
    g_menu = bar;
    return bar;
}

static Session g_session; /* too big for the stack */

static void SaveSession(void)
{
    Session *s = &g_session;
    WINDOWPLACEMENT place = {sizeof(place)};
    int i;

    memset(s, 0, sizeof(*s));
    if (GetWindowPlacement(g_main, &place))
    {
        s->window = place.rcNormalPosition;
        s->maximized = place.showCmd == SW_SHOWMAXIMIZED ||
                       (place.showCmd == SW_SHOWMINIMIZED && (place.flags & WPF_RESTORETOMAXIMIZED));
    }
    {
        int active = Tree_Use(0);
        wcscpy_s(s->folder, MAX_PATH, Tree_Folder());
        Tree_Use(1);
        wcscpy_s(s->folder2, MAX_PATH, Tree_Folder());
        Tree_Use(active);
    }
    s->splitTree = g_splitTree;
    s->treeRatio = g_treeRatio;
    s->treeWidth = g_treeWidth;
    s->showTree = g_showTree;
    s->showMinimap = g_showMap;
    s->termHeight = g_termHeight;
    s->active = -1;
    Tabs_SaveView();
    for (i = 0; i < Tabs_Count(); i++)
    {
        const Tab *t = Tabs_Get(i);
        if (t->page == PAGE_BROWSER)
        {
            const wchar_t *url = Browser_Url(t->web);
            if (wcslen(url) >= BROWSER_URL_MAX - 1)
                continue; /* cut off: not worth restoring */
            wcscpy_s(s->files[s->count].url, BROWSER_URL_MAX, url);
        }
        else if (!t->path[0])
            continue; /* untitled tabs are not restored */
        if (i == Tabs_Current())
            s->active = s->count;
        wcscpy_s(s->files[s->count].path, MAX_PATH, t->path);
        s->files[s->count].caret = (int)t->caret;
        s->files[s->count].top = (int)t->top;
        s->count++;
    }
    Session_Save(s);
}

/* call after the window has its final size */
static void RestoreFiles(const Session *s)
{
    int i, active, web = -1; /* web: the tab index, if a browser tab was active */
    for (i = 0; i < s->count; i++)
    {
        const wchar_t *path = s->files[i].path;
        DWORD attr;
        if (s->files[i].url[0])
        {
            /* only the URL: nothing is loaded until the tab is selected */
            int tab = AddBrowserTab(s->files[i].url);
            if (i == s->active)
                web = tab;
            continue;
        }
        attr = GetFileAttributesW(path);
        if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY))
            continue; /* moved or deleted */
        OpenInTab(path);
        if (_wcsicmp(g_path, path))
            continue;
        Sci(SCI_GOTOPOS, s->files[i].caret, 0);
        Sci(SCI_SETFIRSTVISIBLELINE, s->files[i].top, 0);
    }
    if (web >= 0)
        SwitchTab(web);
    else if (s->active >= 0 && s->active < s->count)
    {
        active = Tabs_Find(s->files[s->active].path);
        if (active >= 0)
            SwitchTab(active);
    }
}

static int g_recovered, g_conflicts;

/* put a backup into a tab, leaving it unsaved; the file itself is not touched */
static int RestoreBackup(const Backup *b)
{
    const wchar_t *path = b->path;
    int i = path[0] ? Tabs_Find(path) : -1;
    DWORD attr = path[0] ? GetFileAttributesW(path) : INVALID_FILE_ATTRIBUTES;

    /* two copies of one file: the second becomes untitled */
    if (i >= 0 && Tabs_Get(i)->modified)
        path = L"";
    if (path[0] && attr != INVALID_FILE_ATTRIBUTES)
    {
        OpenInTab(path);
        if (_wcsicmp(g_path, path))
            path = L""; /* cannot be opened any more */
        else if (b->bom == g_enc && (size_t)Sci(SCI_GETLENGTH, 0, 0) == b->len &&
                 !memcmp((const char *)Sci(SCI_GETCHARACTERPOINTER, 0, 0), b->text, b->len))
            return 1; /* already saved */
    }
    if (!path[0] || attr == INVALID_FILE_ATTRIBUTES)
    {
        if ((Tabs_Page() || g_path[0] || Sci(SCI_GETMODIFY, 0, 0) || Sci(SCI_GETLENGTH, 0, 0)) && !NewTab())
            return 0; /* no free tab: kept for the next start */
        wcscpy_s(g_path, MAX_PATH, path);
        g_lang = Lang_Apply(g_edit, g_create, g_path);
        UpdateTitle();
    }
    g_enc = b->bom;
    Sci(SCI_SETEOLMODE, b->eol, 0);
    Sci(SCI_BEGINUNDOACTION, 0, 0);
    Sci(SCI_CLEARALL, 0, 0);
    Sci(SCI_ADDTEXT, b->len, (sptr_t)b->text);
    Sci(SCI_ENDUNDOACTION, 0, 0);
    Sci(SCI_GOTOPOS, b->caret, 0);
    UpdateTitle();
    if (b->changed && path[0])
        Tabs_Edit(Tabs_Current())->disk.hash ^= 1;
    g_recovered++;
    if (b->changed && path[0])
        g_conflicts++;
    return 1;
}

static void RecoverBackups(void)
{
    wchar_t text[512];

    Backup_Recover(RestoreBackup);
    if (!g_recovered)
        return;
    swprintf_s(text, ARRAYSIZE(text),
               L"前回保存されなかった内容を %d 件復元しました。\nファイルにはまだ書き込んでいません。確認してから保存してください。",
               g_recovered);
    if (g_conflicts)
        swprintf_s(text + wcslen(text), ARRAYSIZE(text) - wcslen(text),
                   L"\n\n注意: %d 件は、バックアップ後にファイルが変更または削除されています。保存すると現在の内容を上書きします。",
                   g_conflicts);
    Dialog_Box(g_main, text, L"PromEditor", g_conflicts ? MB_ICONWARNING : MB_ICONINFORMATION);
}

/* files and folders from Explorer: opened when nothing else is in the way */
static wchar_t *g_queue[QUEUE_MAX];
static int g_queued;

/* full path with long names, so that one file never gets two tabs */
static int FullPath(const wchar_t *path, wchar_t *out)
{
    wchar_t full[MAX_PATH];
    DWORD n = GetFullPathNameW(path, MAX_PATH, full, NULL);
    if (!n || n >= MAX_PATH)
        return 0;
    n = GetLongPathNameW(full, out, MAX_PATH);
    if (!n || n >= MAX_PATH)
        wcscpy_s(out, MAX_PATH, full);
    return 1;
}

static void OpenQueued(void)
{
    static int busy;
    GUITHREADINFO gui = {sizeof(gui)};

    /* switching tabs under a Save dialog would save the wrong text */
    if (!g_ready || busy || !g_queued || !IsWindowEnabled(g_main) || GetCapture() ||
        (GetGUIThreadInfo(GetCurrentThreadId(), &gui) && (gui.flags & GUI_INMENUMODE)))
        return;
    busy = 1;
    while (g_queued)
    {
        wchar_t *path = g_queue[0];
        DWORD attr = GetFileAttributesW(path);
        memmove(g_queue, g_queue + 1, --g_queued * sizeof(g_queue[0]));
        if (attr == INVALID_FILE_ATTRIBUTES)
            Error(L"ファイルが見つかりません。");
        else if (!(attr & FILE_ATTRIBUTE_DIRECTORY))
            OpenInTab(path);
        else if (Tree_OpenPath(path))
        {
            g_hasFolder = g_showTree = 1;
            Layout();
            UpdateGit();
        }
        free(path);
    }
    busy = 0;
    KillTimer(g_main, TIMER_OPEN);
    SetFocus(g_edit);
}

static void QueueOpen(const wchar_t *path)
{
    wchar_t full[MAX_PATH];
    if (g_queued < QUEUE_MAX && FullPath(path, full) && (g_queue[g_queued] = _wcsdup(full)) != NULL)
    {
        g_queued++;
        SetTimer(g_main, TIMER_OPEN, 100, NULL);
    }
}

static void QueueDrop(HDROP drop)
{
    UINT i, count = DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0);
    wchar_t path[MAX_PATH];
    for (i = 0; i < count; i++)
        if (DragQueryFileW(drop, i, NULL, 0) < MAX_PATH && DragQueryFileW(drop, i, path, MAX_PATH))
            QueueOpen(path);
    SetForegroundWindow(g_main);
}

/* the highlight shown while files are dragged over the window: a tint and a small label.
   Both are click-through layered windows, so drops still reach what is underneath. */
static HWND g_tint, g_hint;
static const wchar_t *g_hintText;

static LRESULT CALLBACK HintProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    PAINTSTRUCT ps;
    RECT r;
    HDC dc;
    HGDIOBJ old;

    if (msg != WM_PAINT)
        return DefWindowProcW(hwnd, msg, wp, lp);
    dc = BeginPaint(hwnd, &ps);
    GetClientRect(hwnd, &r);
    SetDCBrushColor(dc, hwnd == g_tint ? RGB(97, 175, 239) : RGB(35, 38, 46));
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, RGB(97, 175, 239));
    FrameRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    InflateRect(&r, -1, -1);
    FrameRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    if (hwnd == g_hint)
    {
        old = SelectObject(dc, Ui_Font());
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(230, 232, 238));
        DrawTextW(dc, g_hintText, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, old);
    }
    EndPaint(hwnd, &ps);
    return 0;
}

static HWND HintWindow(BYTE alpha)
{
    int round = 2; /* DWMWCP_ROUND */
    HWND w = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                             L"PromEditorDrop", L"", WS_POPUP, 0, 0, 0, 0, g_main, NULL, GetModuleHandleW(NULL), NULL);
    SetLayeredWindowAttributes(w, 0, alpha, LWA_ALPHA);
    if (alpha > 128)
        DwmSetWindowAttribute(w, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &round, sizeof(round));
    return w;
}

static void HideDropHint(void)
{
    ShowWindow(g_tint, SW_HIDE);
    ShowWindow(g_hint, SW_HIDE);
}

/* over the tree for folders, otherwise over the editor.
   copyPane >= 0: over that explorer, to copy into its folder */
static void ShowDropHint(int folder, int copyPane)
{
    RECT r, term;
    POINT origin = {0, 0};
    int width = folder ? 240 : 160, x, y;

    GetClientRect(g_main, &r);
    r.bottom -= STATUS;
    if (copyPane >= 0)
    {
        r.top = copyPane ? TreeGapTop() + SPLIT : CAPTION + PAD_TOP;
        r.bottom = !copyPane && g_splitTree ? TreeGapTop() : r.bottom - PAD_Y;
        r.left = TREE_PAD;
        r.right = TREE_PAD + g_treeWidth;
    }
    else if (folder && g_showTree)
    {
        r.top = CAPTION + PAD_TOP;
        r.left = TREE_PAD;
        r.right = TREE_PAD + g_treeWidth;
        r.bottom -= PAD_Y;
    }
    else
    {
        r = EditorPanel();
        r.top += PANEL_TOP + TABS_H;
        r.bottom -= PANEL_CAP;
        if (g_showTerm && GetWindowRect(g_term, &term))
        {
            ScreenToClient(g_main, (POINT *)&term);
            r.bottom = term.top;
        }
    }
    ClientToScreen(g_main, &origin);
    OffsetRect(&r, origin.x, origin.y);
    g_hintText = copyPane >= 0 ? L"ドロップしてここにコピー" : folder ? L"ドロップしてフォルダーを開く"
                                                                      : L"ドロップして開く";
    if (width > r.right - r.left)
        width = r.right - r.left; /* a narrow tree */
    x = (r.left + r.right - width) / 2;
    y = (r.top + r.bottom - 36) / 2;
    SetWindowPos(g_tint, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetWindowPos(g_hint, HWND_TOP, x, y, width, 36, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    RedrawWindow(g_tint, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW);
    RedrawWindow(g_hint, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW);
}

/* OLE drop targets: one for the window, and one for the editor, because Scintilla's
   own takes text only. The editor's passes everything but files on to Scintilla's. */
static IDropTarget *g_sciDrop;
static IDropTarget g_editDrop, g_windowDrop;
static int g_dragFiles;
static FORMATETC g_hdrop = {CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};

/* 1 if everything dragged is a folder */
static int OnlyFolders(IDataObject *data)
{
    STGMEDIUM medium;
    UINT i, count;
    wchar_t path[MAX_PATH];
    int folders = 0;

    if (data->lpVtbl->GetData(data, &g_hdrop, &medium) != S_OK)
        return 0;
    count = DragQueryFileW((HDROP)medium.hGlobal, 0xFFFFFFFF, NULL, 0);
    for (i = 0; i < count; i++)
    {
        DWORD attr;
        if (!DragQueryFileW((HDROP)medium.hGlobal, i, path, MAX_PATH))
            break;
        attr = GetFileAttributesW(path);
        if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY))
            break;
    }
    folders = count && i == count;
    ReleaseStgMedium(&medium);
    return folders;
}

/* the explorer under a screen point, or -1 */
static int PaneAt(POINT pt)
{
    RECT r;
    GetClientRect(g_main, &r);
    ScreenToClient(g_main, &pt);
    if (!g_showTree || pt.x < TREE_PAD || pt.x >= TREE_PAD + g_treeWidth || pt.y < CAPTION + PAD_TOP ||
        pt.y >= r.bottom - STATUS - PAD_Y - ACCOUNT_H)
        return -1;
    return g_splitTree && pt.y >= TreeGapTop() + SPLIT;
}

static int g_dragFolders, g_hintState; /* what the hint shows now */

/* follows the pointer: copy into an explorer's folder, otherwise open */
static void DragHover(POINTL at)
{
    POINT pt = {at.x, at.y};
    wchar_t dir[MAX_PATH];
    int pane = PaneAt(pt), target = pane < 0 ? 0 : Tree_DropTarget(pane, pt, dir);
    /* 1: open, 2: a highlighted row says enough, 3 and 4: the top of a pane */
    int state = target == 2 ? 2 : target == 1 ? 3 + pane : 1;

    if (!target)
        Tree_DropEnd();
    if (state == g_hintState)
        return;
    g_hintState = state;
    if (state == 2)
        HideDropHint();
    else
        ShowDropHint(g_dragFolders, state == 1 ? -1 : pane);
}

/* what was dropped on an explorer, copied after the drop has returned */
typedef struct
{
    int pane, count;
    wchar_t dir[MAX_PATH];
    wchar_t paths[][MAX_PATH];
} Import;

static void PostImport(HDROP drop, int pane, const wchar_t *dir)
{
    UINT i, count = DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0);
    Import *im = (Import *)malloc(sizeof(Import) + count * sizeof(im->paths[0]));
    if (!im)
        return;
    im->pane = pane;
    im->count = 0;
    wcscpy_s(im->dir, MAX_PATH, dir);
    for (i = 0; i < count; i++)
        if (DragQueryFileW(drop, i, NULL, 0) < MAX_PATH && DragQueryFileW(drop, i, im->paths[im->count], MAX_PATH))
            im->count++;
    SetForegroundWindow(g_main);
    if (!PostMessageW(g_main, WM_APP_IMPORT, 0, (LPARAM)im))
        free(im);
}

static HRESULT STDMETHODCALLTYPE DropQuery(IDropTarget *self, REFIID id, void **out)
{
    if (IsEqualIID(id, &IID_IUnknown) || IsEqualIID(id, &IID_IDropTarget))
    {
        *out = self;
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE DropRef(IDropTarget *self)
{
    (void)self;
    return 1; /* static objects */
}

static HRESULT STDMETHODCALLTYPE DropEnter(IDropTarget *self, IDataObject *data, DWORD keys, POINTL pt, DWORD *effect)
{
    g_dragFiles = data->lpVtbl->QueryGetData(data, &g_hdrop) == S_OK;
    if (!g_dragFiles && self == &g_editDrop)
        return g_sciDrop->lpVtbl->DragEnter(g_sciDrop, data, keys, pt, effect);
    if (!g_dragFiles || !IsWindowEnabled(g_main))
    {
        g_dragFiles = g_dragFiles ? -1 : 0; /* -1: refused while a dialog is open */
        *effect = DROPEFFECT_NONE;
        return S_OK;
    }
    *effect &= DROPEFFECT_COPY; /* never "move": Explorer would delete the file */
    g_dragFolders = OnlyFolders(data);
    g_hintState = 0;
    DragHover(pt);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE DropOver(IDropTarget *self, DWORD keys, POINTL pt, DWORD *effect)
{
    if (!g_dragFiles && self == &g_editDrop)
        return g_sciDrop->lpVtbl->DragOver(g_sciDrop, keys, pt, effect);
    *effect &= g_dragFiles > 0 ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    if (g_dragFiles > 0)
        DragHover(pt);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE DropLeave(IDropTarget *self)
{
    if (!g_dragFiles && self == &g_editDrop)
        return g_sciDrop->lpVtbl->DragLeave(g_sciDrop);
    HideDropHint();
    Tree_DropEnd();
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE DropDone(IDropTarget *self, IDataObject *data, DWORD keys, POINTL pt, DWORD *effect)
{
    STGMEDIUM medium;
    if (!g_dragFiles && self == &g_editDrop)
        return g_sciDrop->lpVtbl->Drop(g_sciDrop, data, keys, pt, effect);
    HideDropHint();
    *effect &= g_dragFiles > 0 ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    if (g_dragFiles > 0 && data->lpVtbl->GetData(data, &g_hdrop, &medium) == S_OK)
    {
        POINT at = {pt.x, pt.y};
        wchar_t dir[MAX_PATH];
        int pane = PaneAt(at);
        if (pane >= 0 && Tree_DropTarget(pane, at, dir))
            PostImport((HDROP)medium.hGlobal, pane, dir);
        else
        {
            if (pane >= 0 && pane != Tree_Active()) /* a folder opens where it was dropped */
            {
                Tree_SetActive(pane);
                SendMessageW(g_main, WM_APP_TREEACTIVE, 0, 0);
            }
            QueueDrop((HDROP)medium.hGlobal);
        }
        ReleaseStgMedium(&medium);
    }
    Tree_DropEnd();
    return S_OK;
}

static IDropTargetVtbl g_dropVtbl = {DropQuery, DropRef, DropRef, DropEnter, DropOver, DropLeave, DropDone};
static IDropTarget g_editDrop = {&g_dropVtbl}, g_windowDrop = {&g_dropVtbl};

static void AcceptFiles(void)
{
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = HintProc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"PromEditorDrop";
    RegisterClassW(&wc);
    g_tint = HintWindow(55);
    g_hint = HintWindow(240);
    RegisterDragDrop(g_main, &g_windowDrop); /* everywhere except the editor */
    RevokeDragDrop(g_other);                 /* the window's target covers it */
    /* the property is where OLE keeps the registered target */
    g_sciDrop = (IDropTarget *)GetPropW(g_edit, L"OleDropTargetInterface");
    if (!g_sciDrop)
        return;
    g_sciDrop->lpVtbl->AddRef(g_sciDrop);
    RevokeDragDrop(g_edit);
    RegisterDragDrop(g_edit, &g_editDrop);
}

/* hand the paths to the frontmost running editor; 0 if there is none */
static int SendToRunning(wchar_t **paths, int count)
{
    HWND other = FindWindowW(L"PromEditorMain", NULL);
    DWORD pid = 0;
    int i;

    if (!other)
        return 0;
    GetWindowThreadProcessId(other, &pid);
    AllowSetForegroundWindow(pid);
    for (i = 0; i < count; i++)
    {
        wchar_t full[MAX_PATH];
        COPYDATASTRUCT copy = {COPY_OPEN, 0, full};
        DWORD_PTR taken = 0;
        if (!FullPath(paths[i], full))
            continue;
        copy.cbData = (DWORD)((wcslen(full) + 1) * sizeof(wchar_t));
        if (!SendMessageTimeoutW(other, WM_COPYDATA, 0, (LPARAM)&copy, SMTO_ABORTIFHUNG, 3000, &taken) || !taken)
            return i > 0;
    }
    return 1;
}

/* returns 0 if the user cancels */
static int Quit(void)
{
    int active = Tabs_Current();
    g_quitting = 1; /* a new file then gets its own window */
    if (!ConfirmAll())
    {
        g_quitting = 0;
        return 0;
    }
    SwitchTab(active);
    SaveSession();
    return 1;
}

static HWND g_gitFocus; /* the commit box to return to */

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    LRESULT result;
    /* remember where the keyboard was when leaving the window */
    if (msg == WM_ACTIVATE && LOWORD(wp) == WA_INACTIVE)
    {
        HWND focus = GetFocus();
        g_termFocus = g_term && Terminal_HasFocus();
        /* a commit box gets the keyboard back too */
        g_gitFocus = focus && g_gitPanel && IsChild(g_gitPanel, focus) ? focus : NULL;
    }
    if (msg == WM_ACTIVATE && LOWORD(wp) != WA_INACTIVE)
        PostMessageW(hwnd, WM_APP_DISK, 0, 0);
    if (Caption_Message(hwnd, msg, wp, lp, &result))
        return result;
    switch (msg)
    {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        DrawStatus(hwnd);
        return 0;
    case WM_COMMAND:
        /* Scintilla also reports focus changes here, with id 0: not a command, and
           taken as one it closed the diff as soon as the focus moved to it */
        if (lp && ((HWND)lp == g_edit || (HWND)lp == g_other))
            return 0;
        Command(LOWORD(wp));
        return 0;
    case WM_NOTIFY:
        if (((NMHDR *)lp)->code == SCN_STYLENEEDED)
        {
            Lang_Style(((NMHDR *)lp)->hwndFrom, ((SCNotification *)lp)->position);
            return 0;
        }
        {
            NMHDR *hdr = (NMHDR *)lp;
            if (Tree_Owns(hdr->hwndFrom))
                return Tree_Notify(hwnd, hdr);
            else if (hdr->code == SCN_SAVEPOINTLEFT || hdr->code == SCN_SAVEPOINTREACHED)
            {
                UpdateTitle();
                if (hdr->code == SCN_SAVEPOINTREACHED)
                    UpdateGit();
            }
            else if (hdr->code == SCN_MODIFIED && hdr->hwndFrom == g_edit)
            {
                if (((SCNotification *)lp)->modificationType & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT))
                {
                    Tabs_Changed();
                    if (g_previewShown)
                        Preview_Changed(g_edit);
                    SetTimer(hwnd, TIMER_CHANGES, CHANGES_MS, NULL);
                }
            }
            else if (hdr->code == SCN_CHARADDED)
                AutoEdit_CharAdded(g_edit, ((SCNotification *)lp)->ch);
            else if ((hdr->code == SCN_FOCUSIN || hdr->code == SCN_FOCUSOUT) && hdr->hwndFrom == g_edit)
            {
                MarkCaretLine(hdr->code == SCN_FOCUSIN);
                if (hdr->code == SCN_FOCUSIN && Tabs_Page() == PAGE_BROWSER)
                    Browser_Focus(Tabs_Get(Tabs_Current())->web); /* whoever gave the hidden editor the keyboard */
            }
            else if (hdr->code == SCN_UPDATEUI)
            {
                RECT r;
                /* another file may have come to the editor */
                if (WantsPreview() != g_previewShown)
                    Layout();
                else if (g_previewShown && hdr->hwndFrom == g_edit &&
                         (((SCNotification *)lp)->updated & SC_UPDATE_V_SCROLL))
                    Preview_Sync(g_edit);
                MarkCaretLine(GetFocus() == g_edit);
                HighlightBrace();
                Colors_Update((HWND)hdr->hwndFrom);
                Minimap_Update();
                GetClientRect(hwnd, &r);
                r.top = r.bottom - STATUS;
                InvalidateRect(hwnd, &r, FALSE);
            }
            return 0;
        }
    case WM_APP_GIT:
        Tree_Sync(hwnd); /* new files at once, e.g. README.md from "publish" */
        if (Git_Apply())
        {
            RECT r;
            GetClientRect(hwnd, &r);
            r.top = r.bottom - STATUS;
            InvalidateRect(hwnd, &r, FALSE);
            InvalidateRect(g_tree, NULL, FALSE);
            {
                int active = Tree_Use(!Tree_Active());
                InvalidateRect(Tree_Window(), NULL, FALSE);
                Tree_Use(active);
            }
            Tabs_Redraw();
            GitPanel_Refresh();
            DiffView_Refresh();
            UpdateChanges(0);
        }
        return 0;
    case WM_APP_KEYS:
    {
        int k;
        HACCEL made = CreateAcceleratorTableW(g_keyTable, g_keyTotal);
        if (g_accel)
            DestroyAcceleratorTable(g_accel);
        g_accel = made;
        for (k = 0; k < ARRAYSIZE(g_keyIds); k++) /* the menu's labels follow */
        {
            wchar_t label[128], key[64], *tab;
            MENUITEMINFOW item = {sizeof(item), MIIM_STRING};
            if (!GetMenuStringW(g_menu, g_keyIds[k], label, 60, MF_BYCOMMAND))
                continue;
            tab = wcschr(label, L'\t');
            if (tab)
                *tab = 0;
            Settings_KeyText(g_keyIds[k], key, ARRAYSIZE(key));
            wcscat_s(label, ARRAYSIZE(label), L"\t");
            wcscat_s(label, ARRAYSIZE(label), key);
            item.dwTypeData = label;
            SetMenuItemInfoW(g_menu, g_keyIds[k], FALSE, &item);
        }
        return 0;
    }
    case WM_APP_JUMP:
        if (lp)
        {
            OpenInTab((const wchar_t *)lp);
            if (wp && !Tabs_Page() && !_wcsicmp(g_path, (const wchar_t *)lp))
            {
                sptr_t top = Sci(SCI_VISIBLEFROMDOCLINE, wp - 1, 0) - Sci(SCI_LINESONSCREEN, 0, 0) / 2;
                Sci(SCI_GOTOLINE, wp - 1, 0);
                Sci(SCI_SETFIRSTVISIBLELINE, top < 0 ? 0 : top, 0);
            }
        }
        SetFocus(g_edit);
        return 0;
    case WM_APP_PREFS:
        if (Settings_Get()->theme != g_theme)
            ApplyTheme();
        ApplyPrefs(g_edit);
        ApplyPrefs(g_other);
        g_lang = Lang_Apply(g_edit, g_create, g_path); /* copies the size to every style */
        MarkCaretLine(0);
        CheckMenuItem(g_menu, ID_WRAP, Settings_Get()->wordWrap ? MF_CHECKED : MF_UNCHECKED);
        if (Settings_Get()->minimap != g_showMap)
            Command(ID_MINIMAP);
        return 0;
    case WM_APP_BROWSER:
        if (wp == BROWSER_KEY)
            return BrowserKey(LOWORD(lp), HIWORD(lp));
        if (wp == BROWSER_FOCUS)
        {
            if (g_split && (int)lp == g_otherWeb)
                SwapSides();
        }
        else if (wp == BROWSER_NEWTAB)
        {
            OpenBrowserTab((const wchar_t *)lp);
            free((void *)lp);
        }
        else if (Tabs_Page() == PAGE_BROWSER)
            UpdateTitle(); /* also repaints the tabs */
        else
            Tabs_Redraw();
        return 0;
    case WM_MOVE:
        Browser_Moved();
        break;
    case WM_APP_SPLIT:
        ToggleSplit();
        return 0;
    case WM_APP_PREVIEWCLOSE:
        g_showPreview = 0;
        CheckMenuItem(g_menu, ID_PREVIEW, MF_UNCHECKED);
        Layout();
        SetFocus(g_edit);
        return 0;
    case WM_APP_PANEL:
        if (wp == PANEL_SETTINGS)
            Command(ID_SETTINGS);
        else if (wp == 2)
            Command(ID_GITPANEL);
        else if (wp)
            ShowTerminal(!g_showTerm);
        else
            Command(ID_TOGGLE);
        return 0;
    case WM_APP_GROUP:
        if (g_split && (int)wp != g_side)
            SwapSides();
        return 0;
    case WM_APP_TAB:
        if (lp)
            CloseTab((int)wp);
        else
            SwitchTab((int)wp);
        SetFocus(g_edit);
        return 0;
    case WM_TIMER:
        if (wp == TIMER_RUN)
        {
            if (Run_Poll())
                Tabs_Redraw();
            if (!Run_Active())
                KillTimer(hwnd, TIMER_RUN);
        }
        else if (wp == TIMER_BACKUP)
            Backup_Sync();
        else if (wp == TIMER_DISK)
        {
            CheckDisk();
            Tree_Sync(hwnd);
            UpdateGit(); /* also sees commands run in a terminal */
            UpdateChanges(0);
            DiffView_Refresh();
        }
        else if (wp == TIMER_CHANGES)
        {
            KillTimer(hwnd, TIMER_CHANGES);
            UpdateChanges(1);
        }
        else if (wp == TIMER_OPEN)
            OpenQueued();
        return 0;
    case WM_COPYDATA:
    {
        const COPYDATASTRUCT *copy = (const COPYDATASTRUCT *)lp;
        const wchar_t *path = (const wchar_t *)copy->lpData;
        size_t n = copy->cbData / sizeof(wchar_t);
        if (copy->dwData != COPY_OPEN || g_quitting || !n || n > MAX_PATH || path[n - 1])
            return FALSE;
        QueueOpen(path);
        if (IsIconic(hwnd))
            ShowWindow(hwnd, SW_RESTORE);
        SetForegroundWindow(hwnd);
        return TRUE;
    }
    case WM_APP_IMPORT:
    {
        Import *im = (Import *)lp;
        g_importing++;
        Tree_Import(hwnd, im->pane, im->dir, im->paths, im->count);
        g_importing--;
        free(im);
        PostMessageW(hwnd, WM_APP_DISK, 0, 0); /* reload a replaced file */
        UpdateGit();
        return 0;
    }
    case WM_APP_DISK:
        Tree_Sync(hwnd);
        CheckDisk();
        UpdateGit();
        return 0;
    case WM_APP_RUN:
        if (Run_IsRunning(g_path))
            StopCurrent();
        else
            RunCurrent();
        SetFocus(g_edit);
        return 0;
    case WM_APP_IMAGE:
    {
        RECT r;
        GetClientRect(hwnd, &r);
        r.top = r.bottom - STATUS;
        InvalidateRect(hwnd, &r, FALSE);
        return 0;
    }
    case WM_APP_TREEMENU:
        Tree_ShowMenu(hwnd, lp);
        return 0;
    case WM_APP_OPENFOLDER:
        Command(ID_FOLDER);
        return 0;
    case WM_APP_CLOSEFOLDER:
        Command(ID_CLOSEFOLDER);
        return 0;
    case WM_APP_TREENAME:
    {
        int active = Tree_Use((int)wp); /* the pane the name was typed in */
        Tree_NameDone(hwnd);
        Tree_Use(active);
    }
        return 0;
    case WM_APP_TREEBUTTON:
        Tree_Button(hwnd, (int)wp);
        return 0;
    case WM_APP_TREEACTIVE:
        g_hasFolder = Tree_Folder()[0] != 0;
        EnableMenuItem(g_menu, ID_CLOSEFOLDER, g_hasFolder ? MF_ENABLED : MF_GRAYED);
        UpdateGit();
        InvalidateRect(hwnd, NULL, FALSE); /* the line moves */
        return 0;
    case WM_APP_FILEOP:
        return FileOp((int)wp, (const TreeFile *)lp);
    case WM_APP_TERM:
        if (wp == TERM_HIDE)
            ShowTerminal(0);
        else if (wp == TERM_NEW || wp == TERM_SPLIT)
            AddTerminal(wp == TERM_SPLIT);
        else
        {
            g_termHeight = (int)lp < 80 ? 80 : (int)lp;
            Layout();
        }
        return 0;
    case WM_APP_FINDBAR:
        if (Find_Height())
            DiffView_Close();
        Layout();
        return 0;
    case WM_APP_DIFF:
        OpenDiff((const wchar_t *)lp);
        free((void *)lp);
        return 0;
    case WM_APP_OPENREPO:
        if (lp)
        {
            QueueOpen((wchar_t *)lp);
            free((void *)lp);
            OpenQueued();
        }
        else
            Command(ID_FOLDER);
        return 0;
    case WM_APP_DIFFCLOSE:
        CloseDiff();
        return 0;
    case WM_APP_TREEBROWSE:
    {
        wchar_t *path = (wchar_t *)lp;
        wchar_t url[BROWSER_URL_MAX];
        DWORD len = BROWSER_URL_MAX;
        int i = Tabs_Find(path);
        /* the page is read from the disk: save unsaved changes first, as "run" does */
        if (i >= 0)
        {
            CloseDiff();
            SwitchTab(i);
        }
        if ((i < 0 || !Dirty() || Save(0)) && SUCCEEDED(UrlCreateFromPathW(path, url, &len, 0)))
            OpenBrowserTab(url);
        free(path);
        return 0;
    }
    case WM_APP_OPENFILE:
    {
        wchar_t *path = (wchar_t *)lp;
        OpenInTab(path);
        free(path);
        SetFocus(g_edit);
        return 0;
    }
    case WM_SETCURSOR:
    {
        POINT pt;
        GetCursorPos(&pt);
        ScreenToClient(hwnd, &pt);
        if ((HWND)wp == hwnd && LOWORD(lp) == HTCLIENT && pt.y >= CAPTION && OnSplitter(pt.x))
        {
            SetCursor(LoadCursorW(NULL, IDC_SIZEWE));
            return TRUE;
        }
        if ((HWND)wp == hwnd && OnTreeGap(pt.x, pt.y))
        {
            SetCursor(LoadCursorW(NULL, IDC_SIZENS));
            return TRUE;
        }
        if ((HWND)wp == hwnd && OnPreviewSplitter(pt.x, pt.y))
        {
            SetCursor(LoadCursorW(NULL, IDC_SIZEWE));
            return TRUE;
        }
        if ((HWND)wp == hwnd && g_split && PtInRect(&g_divider, pt))
        {
            SetCursor(LoadCursorW(NULL, IDC_SIZEWE));
            return TRUE;
        }
        break;
    }
    case WM_LBUTTONDOWN:
        if (OnSplitter((short)LOWORD(lp)))
        {
            g_drag = 1;
            SetCapture(hwnd);
        }
        else if (OnTreeGap((short)LOWORD(lp), (short)HIWORD(lp)))
        {
            g_dragTreeGap = 1;
            SetCapture(hwnd);
        }
        else if (OnPreviewSplitter((short)LOWORD(lp), (short)HIWORD(lp)))
        {
            g_dragPreview = 1;
            SetCapture(hwnd);
        }
        else
        {
            POINT pt = {(short)LOWORD(lp), (short)HIWORD(lp)};
            if (g_split && PtInRect(&g_divider, pt))
            {
                g_dragSplit = 1;
                SetCapture(hwnd);
            }
        }
        return 0;
    case WM_MOUSEMOVE:
        if (g_dragTreeGap)
        {
            RECT c;
            int room, ratio;
            GetClientRect(hwnd, &c);
            room = c.bottom - STATUS - PAD_Y - CAPTION - PAD_TOP - SPLIT;
            if (room > 0)
            {
                ratio = ((short)HIWORD(lp) - CAPTION - PAD_TOP - SPLIT / 2) * 1000 / room;
                g_treeRatio = ratio < 150 ? 150 : ratio > 850 ? 850
                                                              : ratio;
                Layout();
                InvalidateRect(hwnd, NULL, FALSE);
            }
        }
        else if (g_drag)
            DragTree((short)LOWORD(lp));
        else if (g_dragPreview)
        {
            RECT client;
            GetClientRect(hwnd, &client);
            g_previewWidth = client.right - TREE_PAD - (short)LOWORD(lp);
            if (g_previewWidth < PREVIEW_MIN)
                g_previewWidth = PREVIEW_MIN;
            Layout();
        }
        else if (g_dragSplit)
        {
            RECT panel = EditorPanel();
            int total = panel.right - panel.left - 2;
            if (total > 0)
                g_ratio = ((short)LOWORD(lp) - panel.left - GAP / 2) * 1000 / total;
            g_ratio = g_ratio < 250 ? 250 : g_ratio > 750 ? 750
                                                          : g_ratio;
            Layout();
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_drag || g_dragSplit || g_dragPreview || g_dragTreeGap)
            ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        g_drag = g_dragSplit = g_dragPreview = g_dragTreeGap = 0;
        return 0;
    case WM_CLOSE:
        if (Quit())
            DestroyWindow(hwnd);
        return 0;
    case WM_QUERYENDSESSION:
        Backup_Sync(); /* Windows may end us while a question is open */
        return Quit();
    case WM_ENDSESSION:
        if (wp)
            Backup_Shutdown(); /* every tab was answered; WM_DESTROY may not come */
        return 0;
    case WM_SIZE:
        if (g_edit)
            Layout();
        return 0;
    case WM_SETFOCUS:
        if (g_gitFocus && IsWindowVisible(g_gitFocus))
            SetFocus(g_gitFocus);
        else if (!g_termFocus && DiffView_Path()[0])
            DiffView_Focus();
        else
            SetFocus(g_termFocus && g_showTerm ? g_term : g_edit);
        g_termFocus = 0;
        g_gitFocus = NULL;
        return 0;
    case WM_DESTROY:
        RevokeDragDrop(hwnd);
        Browser_Shutdown();
        Backup_Shutdown();
        Terminal_Shutdown();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmd, int show)
{
    HMODULE sci, lex;
    HANDLE opening = NULL;
    wchar_t **argv;
    int argc = 0, i;
    WNDCLASSW wc = {0};
    HWND hwnd;
    MSG msg;
    int restore;
    static ACCEL keys[] = {
        {FCONTROL | FVIRTKEY, 'N', ID_NEW},
        {FCONTROL | FVIRTKEY, 'W', ID_CLOSETAB},
        {FCONTROL | FVIRTKEY, VK_TAB, ID_NEXTTAB},
        {FCONTROL | FSHIFT | FVIRTKEY, VK_TAB, ID_PREVTAB},
        {FCONTROL | FVIRTKEY, 'F', ID_FIND},
        {FCONTROL | FVIRTKEY, 'H', ID_REPLACE},
        {FCONTROL | FVIRTKEY, 'G', ID_GOTO},
        {FVIRTKEY, VK_F5, ID_RUN},
        {FSHIFT | FVIRTKEY, VK_F5, ID_STOP},
        {FVIRTKEY, VK_F3, ID_FINDNEXT},
        {FSHIFT | FVIRTKEY, VK_F3, ID_FINDPREV},
        {FCONTROL | FVIRTKEY, 'B', ID_TOGGLE},
        {FCONTROL | FSHIFT | FVIRTKEY, 'G', ID_GITPANEL},
        {FCONTROL | FVIRTKEY, VK_OEM_5, ID_SPLITEDIT}, /* the yen / backslash keys */
        {FCONTROL | FVIRTKEY, VK_OEM_102, ID_SPLITEDIT},
        {FCONTROL | FSHIFT | FVIRTKEY, 'V', ID_PREVIEW},
        {FCONTROL | FVIRTKEY, VK_OEM_3, ID_TERMINAL}, /* @ (JIS), ` (US) */
        {FCONTROL | FSHIFT | FVIRTKEY, VK_OEM_3, ID_NEWTERM},
        {FALT | FVIRTKEY, 'F', ID_MENU_FILE},
        {FALT | FVIRTKEY, 'V', ID_MENU_VIEW},
        {FCONTROL | FVIRTKEY, 'O', ID_OPEN},
        {FCONTROL | FVIRTKEY, 'S', ID_SAVE},
        {FCONTROL | FSHIFT | FVIRTKEY, 'S', ID_SAVEAS},
        {FCONTROL | FVIRTKEY, 'P', ID_QUICKOPEN},
        {FCONTROL | FSHIFT | FVIRTKEY, 'F', ID_SEARCH},
        {FCONTROL | FVIRTKEY, VK_OEM_2, ID_COMMENT}, /* the / key */
        {FALT | FVIRTKEY, 'Z', ID_WRAP},
        {FCONTROL | FSHIFT | FVIRTKEY, 'B', ID_BROWSER},
    };

    argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc > 1)
    {
        wchar_t dir[MAX_PATH], full[MAX_PATH], *slash;
        /* Explorer starts one process per file: let the first one set up */
        opening = CreateMutexW(NULL, FALSE, L"Local\\PromEditorOpen");
        if (opening)
            WaitForSingleObject(opening, 10000);
        if (SendToRunning(argv + 1, argc - 1))
        {
            if (opening)
                ReleaseMutex(opening);
            return 0;
        }
        for (i = 1; i < argc; i++)
            if (FullPath(argv[i], full))
                argv[i] = _wcsdup(full);
        /* do not keep the file's folder locked as the current directory */
        if (GetModuleFileNameW(NULL, dir, MAX_PATH) && (slash = wcsrchr(dir, L'\\')) != NULL)
        {
            *slash = L'\0';
            SetCurrentDirectoryW(dir);
        }
    }
    sci = LoadLibraryW(L"Scintilla.dll");
    lex = LoadLibraryW(L"Lexilla.dll");
    if (!sci || !lex)
    {
        Dialog_Box(NULL, L"Scintilla.dll / Lexilla.dll が読み込めません。", L"PromEditor", MB_ICONERROR);
        return 1;
    }
    Settings_Load();
    g_theme = Settings_Get()->theme;
    Theme_Set(g_theme);
    g_lexilla = lex;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1)); /* see src\app.rc */
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"PromEditorMain";
    wc.hbrBackground = CreateSolidBrush(RGB(45, 45, 48));
    Ui_InitDarkMode(Theme_Dark(0));
    RegisterClassW(&wc);

    hwnd = CreateWindowExW(0, wc.lpszClassName, L"PromEditor", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                           CW_USEDEFAULT, CW_USEDEFAULT, 900, 600, NULL, NULL, inst, NULL);
    if (!hwnd)
        return 1;
    g_main = hwnd;
    Ui_DarkTitleBar(hwnd);
    Caption_Init(hwnd, CreateMainMenu());
    g_edit = CreateWindowExW(0, L"Scintilla", L"", WS_CHILD | WS_VISIBLE,
                             0, 0, 0, 0, hwnd, NULL, inst, NULL);
    if (!g_edit)
        return 1;

    SetupEditor(lex);
    ApplyPrefs(g_edit);
    {
        /* the second view of a split, set up like the first one */
        HWND first = g_edit;
        g_other = CreateWindowExW(0, L"Scintilla", L"", WS_CHILD, 0, 0, 0, 0, hwnd, NULL, inst, NULL);
        if (!g_other)
            return 1;
        g_edit = g_other;
        SetupEditor(lex);
        ApplyPrefs(g_other);
        g_edit = first;
        SetWindowSubclass(g_other, OtherProc, 1, 0);
    }
    if (FAILED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED)))
        return 1;
    g_tree = Tree_Create(hwnd, inst);
    if (!g_tree)
        return 1;
    Tabs_Create(hwnd, g_edit, inst);
    Browser_Init(hwnd, inst);   /* WebView2 itself starts with the first browser tab */
    Sci(SCI_SETREADONLY, 1, 0); /* the first tab is the welcome page */
    Backup_Init(inst);
    Find_Create(hwnd, g_edit, inst);
    Goto_Create(hwnd, g_edit, inst);
    Minimap_Create(hwnd, g_edit, g_other, inst);
    Image_Create(hwnd, inst);
    Welcome_Create(hwnd, inst, ID_NEW, ID_OPEN, ID_FOLDER, ID_SETTINGS);
    Settings_Create(hwnd, inst);
    Palette_Create(hwnd, inst);
    g_gitPanel = GitPanel_Create(hwnd, inst);
    if (!g_gitPanel)
        return 1;
    Account_Create(hwnd, inst);
    g_diffView = DiffView_Create(hwnd, inst, g_create);
    if (!g_diffView)
        return 1;
    if (!Preview_Create(hwnd, inst))
        return 1;
    g_term = Terminal_Create(hwnd, inst);
    if (!g_term)
        return 1;
    restore = Session_Load(&g_session);
    if (restore)
        g_termHeight = g_session.termHeight;
    if (restore && !g_session.showMinimap)
    {
        g_showMap = 0;
        CheckMenuItem(g_menu, ID_MINIMAP, MF_UNCHECKED);
    }
    if (restore && Tree_OpenPath(g_session.folder))
    {
        g_hasFolder = 1;
        g_showTree = g_session.showTree != 0;
    }
    if (restore)
    {
        g_splitTree = g_session.splitTree != 0;
        if (g_session.treeRatio >= 150 && g_session.treeRatio <= 850)
            g_treeRatio = g_session.treeRatio;
        if (g_splitTree)
            g_showTree = g_session.showTree != 0;
        CheckMenuItem(g_menu, ID_TREESPLIT, g_splitTree ? MF_CHECKED : MF_UNCHECKED);
        Tree_Use(1);
        Tree_OpenPath(g_session.folder2);
        Tree_Use(0);
    }
    if (restore)
        g_treeWidth = g_session.treeWidth;
    Layout();
    Git_Init(hwnd);
    UpdateGit();
    UpdateTitle();
    {
        static const wchar_t *const names[] = {L"新規", L"開く", L"保存", L"名前を付けて保存", L"タブを閉じる", L"検索", L"置換",
                                               L"次を検索", L"前を検索", L"行へ移動", L"ファイルツリー", L"Git パネル", L"エディターを分割",
                                               L"Markdown プレビュー", L"ターミナル", L"新しいターミナル", L"実行", L"停止",
                                               L"ファイルをすぐ開く", L"フォルダー内を検索", L"行コメントの切り替え",
                                               L"行の折り返し",
                                               L"ブラウザー タブ"};
        g_keyTable = keys;
        g_keyTotal = ARRAYSIZE(keys);
        Settings_SetKeys(keys, g_keyTotal, g_keyIds, names, ARRAYSIZE(g_keyIds));
        SendMessageW(hwnd, WM_APP_KEYS, 0, 0);
    }
    Cloak(TRUE);
    /* ignore a saved position that is no longer on any monitor */
    if (restore && g_session.hasWindow && MonitorFromRect(&g_session.window, MONITOR_DEFAULTTONULL))
    {
        WINDOWPLACEMENT place = {sizeof(place)};
        place.showCmd = g_session.maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
        place.rcNormalPosition = g_session.window;
        SetWindowPlacement(hwnd, &place);
    }
    else
        ShowWindow(hwnd, show);
    if (restore)
        RestoreFiles(&g_session);
    DropWelcome();
    /* finish painting everything, then show the window */
    RedrawWindow(hwnd, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    DwmFlush();
    Cloak(FALSE);
    AcceptFiles();
    if (opening)
        ReleaseMutex(opening);
    RecoverBackups();
    SetTimer(hwnd, TIMER_BACKUP, BACKUP_MS, NULL);
    SetTimer(hwnd, TIMER_DISK, DISK_MS, NULL);
    SetFocus(g_edit);
    g_ready = 1;
    for (i = 1; i < argc; i++)
        if (argv[i])
            QueueOpen(argv[i]);
    OpenQueued();
    DropWelcome();

    while (GetMessageW(&msg, NULL, 0, 0) > 0)
    {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE && DiffView_Path()[0] &&
            IsChild(g_diffView, msg.hwnd))
            CloseDiff();
        else if (Settings_Recording(&msg))
            DispatchMessageW(&msg);
        else if (Terminal_Wants(&msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        else if (Tree_Editing(&msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        else if (!GitView_Message(&msg) && !Publish_Message(&msg) && !Repos_Message(&msg) && !GitPanel_Message(&msg) && !Palette_Message(&msg) && !Goto_Message(&msg) && !Find_Message(&msg) && !TranslateAcceleratorW(hwnd, g_accel, &msg))
        {
            if (msg.hwnd == g_edit && msg.message == WM_KEYDOWN && msg.wParam == VK_BACK &&
                GetKeyState(VK_CONTROL) >= 0)
                AutoEdit_Backspace(g_edit);
            /* Tab accepts a completion; Enter always starts a new line */
            if (msg.hwnd == g_edit && msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN &&
                Sci(SCI_AUTOCACTIVE, 0, 0))
                Sci(SCI_AUTOCCANCEL, 0, 0);
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return (int)msg.wParam;
}