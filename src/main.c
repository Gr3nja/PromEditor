#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <ole2.h>
#include <stdlib.h>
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
#include "gotoline.h"
#include "terminal.h"
#include "minimap.h"
#include "backup.h"
#include <uxtheme.h>
#include <dwmapi.h>

static HWND g_edit;
static CreateLexerFn g_create;
static void Layout(void);
static const wchar_t *g_lang;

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
    if (focused && (Sci(SCI_MARKERGET, line, 0) & (1 << MARK_CARETLINE)))
        return;
    Sci(SCI_MARKERDELETEALL, MARK_CARETLINE, 0);
    if (focused)
        Sci(SCI_MARKERADD, line, MARK_CARETLINE);
}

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
    Sci(SCI_STYLESETBACK, STYLE_DEFAULT, RGB(35, 38, 46));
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
    Sci(SCI_MARKERSETBACKTRANSLUCENT, MARK_CARETLINE, RGB(184, 208, 237) | (12u << 24));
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

enum
{
    ID_NEW = 100,
    ID_OPEN,
    ID_SAVE,
    ID_SAVEAS,
    ID_EXIT,
    ID_FOLDER,
    ID_TOGGLE,
    ID_MENU_FILE,
    ID_MENU_VIEW,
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
    ID_ENC_UTF8,
    ID_ENC_SJIS
};

#define SPLIT 4
#define TIMER_RUN 1 /* watches for the end of running programs */
#define TIMER_BACKUP 2
#define TIMER_DISK 3 /* looks for changes made by other programs */
#define DISK_MS 2000
#define TIMER_OPEN 4       /* retries files that arrived while a dialog was open */
#define COPY_OPEN 0x50454F /* WM_COPYDATA: a path from another instance */
#define QUEUE_MAX 128
#define WM_APP_DISK (WM_APP + 80)          /* check the current file now */
#define TREE_MIN 165                       /* dragging below half of this folds the tree */
#define TREE_MAX 400                       /* and never more than half the window */
#define STATUS GetSystemMetrics(SM_CYMENU) /* same height as the menu bar */
static HWND g_tree;
static int g_treeWidth = 220, g_hasFolder, g_showTree = 1, g_drag;

static HWND g_main;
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
    ENC_SJIS      /* code page 932 */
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
    MessageBoxW(g_main, text, L"PromEditor", MB_ICONERROR);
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

/* file bytes to UTF-8. Returns 0 if neither UTF-8 nor Shift_JIS; *out is free()d by the caller.
 *inexact: saving as Shift_JIS would not give back the same bytes */
static int Decode(const char *data, size_t size, char **out, size_t *len, int *enc, int *inexact)
{
    int bom = size >= 3 && !memcmp(data, "\xEF\xBB\xBF", 3);
    const char *src = data + (bom ? 3 : 0);
    int n = (int)(size - (bom ? 3 : 0)), wn, i, backn;
    wchar_t *wide;
    char *back;

    *inexact = 0;
    if (memchr(src, '\0', n))
        return 0;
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
    if (bom || (wn = MultiByteToWideChar(932, MB_ERR_INVALID_CHARS, src, n, NULL, 0)) <= 0 ||
        (wide = (wchar_t *)malloc(wn * sizeof(wchar_t))) == NULL)
        return 0;
    MultiByteToWideChar(932, MB_ERR_INVALID_CHARS, src, n, wide, wn);
    /* Windows turns some unused bytes into these instead of failing */
    for (i = 0; i < wn; i++)
        if (wide[i] == 0x80 || (wide[i] >= 0xF8F0 && wide[i] <= 0xF8F3))
        {
            free(wide);
            return 0;
        }
    backn = WideCharToMultiByte(932, 0, wide, wn, NULL, 0, NULL, NULL);
    back = (char *)malloc((size_t)backn + 1);
    if (back)
        WideCharToMultiByte(932, 0, wide, wn, back, backn, NULL, NULL);
    *inexact = !back || backn != n || memcmp(back, src, n);
    free(back);
    *len = WideCharToMultiByte(CP_UTF8, 0, wide, wn, NULL, 0, NULL, NULL);
    if ((*out = (char *)malloc(*len + 1)) != NULL)
    {
        WideCharToMultiByte(CP_UTF8, 0, wide, wn, *out, (int)*len, NULL, NULL);
        (*out)[*len] = '\0';
        *enc = ENC_SJIS;
    }
    free(wide);
    return *out != NULL;
}

/* UTF-8 to file bytes: 1 = done, 0 = a character is not in Shift_JIS, -1 = no memory */
static int Encode(const char *text, size_t len, int enc, char **out, size_t *size)
{
    int wn, n = 0, bom = enc == ENC_UTF8_BOM ? 3 : 0;
    BOOL missing = FALSE;
    wchar_t *wide;

    if (enc != ENC_SJIS || !len)
    {
        *size = len + bom;
        if ((*out = (char *)malloc(*size + 1)) == NULL)
            return -1;
        memcpy(*out, "\xEF\xBB\xBF", bom);
        memcpy(*out + bom, text, len);
        return 1;
    }
    wn = MultiByteToWideChar(CP_UTF8, 0, text, (int)len, NULL, 0);
    if ((wide = (wchar_t *)malloc(wn * sizeof(wchar_t))) == NULL)
        return -1;
    MultiByteToWideChar(CP_UTF8, 0, text, (int)len, wide, wn);
    n = WideCharToMultiByte(932, WC_NO_BEST_FIT_CHARS, wide, wn, NULL, 0, NULL, &missing);
    *out = missing ? NULL : (char *)malloc((size_t)n + 1);
    if (*out)
        WideCharToMultiByte(932, WC_NO_BEST_FIT_CHARS, wide, wn, *out, n, NULL, NULL);
    *size = n;
    free(wide);
    return missing ? 0 : *out ? 1
                              : -1;
}

static void UpdateTitle(void)
{
    wchar_t title[MAX_PATH + 32];
    wchar_t dir[MAX_PATH];
    const wchar_t *name = L"無題", *folder = L"";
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
    swprintf_s(title, ARRAYSIZE(title), L"%s%s%s%s", Dirty() ? L"*" : L"",
               name, folder[0] ? L" - " : L"", folder);
    SetWindowTextW(g_main, title);
    Tabs_Update(g_path, g_enc, Dirty() != 0);
    Minimap_Update(); /* the colors may have changed */
    CheckMenuRadioItem(g_menu, ID_ENC_UTF8, ID_ENC_SJIS, g_enc == ENC_SJIS ? ID_ENC_SJIS : ID_ENC_UTF8, MF_BYCOMMAND);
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

    if (!Decode(data, read, &text, &len, &enc, &inexact))
    {
        free(data);
        Error(L"UTF-8とShift_JIS以外のファイル(UTF-16やバイナリなど)には、まだ対応していません。");
        return 0;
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
        MessageBoxW(g_main, L"このファイルには、保存すると内部の番号が変わる文字があります(見た目は同じです)。", L"PromEditor", MB_ICONINFORMATION);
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

    if (Image_IsImage(g_path))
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
        if (changed && MessageBoxW(g_main, L"このファイルは他のプログラムで変更されています。上書きしますか?",
                                   L"PromEditor", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
            return 0;
    }
    old = g_enc;
    if (g_enc == ENC_SJIS)
    {
        char *data = NULL;
        size_t size;
        int fits = Encode((const char *)Sci(SCI_GETCHARACTERPOINTER, 0, 0), (size_t)Sci(SCI_GETLENGTH, 0, 0), g_enc, &data, &size);
        free(data);
        if (!fits)
        {
            if (MessageBoxW(g_main, L"Shift_JISで表せない文字(絵文字など)があります。\n\nOK: UTF-8で保存する\nキャンセル: 保存を中止する",
                            L"PromEditor", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK)
                return 0;
            g_enc = ENC_UTF8;
        }
    }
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
    return 1;
}

/* save if needed, then run the current file */
static void RunCurrent(void)
{
    if (!Run_Can(g_path) || Run_IsRunning(g_path))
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
    answer = MessageBoxW(g_main, L"変更を保存しますか?", L"PromEditor",
                         MB_YESNOCANCEL | MB_ICONWARNING);
    if (answer == IDYES)
        return Save(0);
    return answer == IDNO;
}

/* replace the text with the new file content; Ctrl+Z brings the old text back */
static void Reload(const char *data, DWORD size)
{
    Tab *t = Tabs_Edit(Tabs_Current());
    char *text, *lf;
    size_t len;
    int enc, inexact;
    sptr_t pos = Sci(SCI_GETCURRENTPOS, 0, 0), top = Sci(SCI_GETFIRSTVISIBLELINE, 0, 0);
    sptr_t line = Sci(SCI_LINEFROMPOSITION, pos, 0), column = Sci(SCI_GETCOLUMN, pos, 0);

    if (!Decode(data, size, &text, &len, &enc, &inexact))
    {
        t->unsynced = UNSYNCED_KEPT;
        UpdateTitle();
        Error(L"ファイルがUTF-8でもShift_JISでもない内容に変わったため、読み直しませんでした。");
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
    if (busy || !g_path[0] || !IsWindowEnabled(g_main) || GetCapture() ||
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
        Reload(data, len);
    }
    else if (GetForegroundWindow() == g_main) /* never ask from the background */
    {
        t->disk = now; /* ask once per change */
        if (MessageBoxW(g_main,
                        L"このファイルは他のプログラムで変更されました。\n\n"
                        L"はい: ディスクの内容を読み込む(Ctrl+Zで戻せます)\nいいえ: 編集中の内容を残す",
                        L"PromEditor", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES)
            Reload(data, len);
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
static void SwitchTab(int index)
{
    const Tab *t;
    Goto_Close(); /* it belongs to the old document */
    Tabs_Select(index);
    t = Tabs_Get(Tabs_Current());
    wcscpy_s(g_path, MAX_PATH, t->path);
    g_enc = t->bom;
    /* these belong to the document, so set them again */
    Sci(SCI_SETCODEPAGE, SC_CP_UTF8, 0);
    Sci(SCI_SETTABWIDTH, 4, 0);
    AutoEdit_Init(g_edit);
    g_lang = Lang_Apply(g_edit, g_create, g_path);
    UpdateTitle();
    if (Image_IsImage(g_path))
        Image_Load(g_path); /* the view shows a message if this fails */
    Layout();
    MarkCaretLine(GetFocus() == g_edit);
    HighlightBrace();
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

static void OpenInTab(const wchar_t *path)
{
    int i = Tabs_Find(path), previous = Tabs_Current(), reuse;
    if (i >= 0)
    {
        SwitchTab(i);
        return;
    }
    /* an untouched empty tab is reused */
    reuse = !g_path[0] && !Dirty() && !Sci(SCI_GETLENGTH, 0, 0);
    if (!reuse && !NewTab())
        return;
    if (!LoadDocument(path) && !reuse)
    {
        int failed = Tabs_Current();
        SwitchTab(previous);
        Tabs_Remove(failed);
    }
}

static void CloseTab(int index)
{
    if (Tabs_Get(index)->modified)
    {
        SwitchTab(index);
        if (!ConfirmDiscard())
            return;
    }
    if (index == Tabs_Current())
    {
        if (Tabs_Count() == 1)
        {
            if (!NewTab())
                return;
        }
        else
            SwitchTab(index + 1 < Tabs_Count() ? index + 1 : index - 1);
    }
    Tabs_Remove(index);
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
                CloseTab(i);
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
    SetDCBrushColor(screen, RGB(24, 26, 31));
    FillRect(screen, &above, (HBRUSH)GetStockObject(DC_BRUSH));

    SetRect(&r, 0, 0, client.right, STATUS);
    dc = CreateCompatibleDC(screen);
    bmp = CreateCompatibleBitmap(screen, r.right, r.bottom);
    oldBmp = SelectObject(dc, bmp);
    SetDCBrushColor(dc, RGB(24, 26, 31));
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    {
        RECT accent = {0, 0, 10, r.bottom};
        SetDCBrushColor(dc, RGB(0x82, 0xaf, 0x3c));
        FillRect(dc, &accent, (HBRUSH)GetStockObject(DC_BRUSH));
    }
    swprintf_s(text, ARRAYSIZE(text), L"行 %d、列 %d      %s      %s      %s",
               (int)Sci(SCI_LINEFROMPOSITION, pos, 0) + 1, (int)Sci(SCI_GETCOLUMN, pos, 0) + 1,
               g_enc == ENC_SJIS ? L"Shift_JIS" : g_enc ? L"UTF-8 (BOM)"
                                                        : L"UTF-8",
               Sci(SCI_GETEOLMODE, 0, 0) == SC_EOL_LF ? L"LF" : L"CRLF", g_lang);
    oldFont = SelectObject(dc, Ui_Font());
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(170, 175, 186));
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

static void Layout(void)
{
    RECT r;
    int left = 0, top, width;
    GetClientRect(g_main, &r);
    r.bottom -= STATUS;
    if (g_showTree)
    {
        int max = r.right / 2 < TREE_MAX ? r.right / 2 : TREE_MAX;
        if (g_treeWidth > max)
            g_treeWidth = max;
        if (g_treeWidth < TREE_MIN)
            g_treeWidth = TREE_MIN;
        MoveWindow(g_tree, 0, CAPTION + TABS_H, g_treeWidth + GetSystemMetrics(SM_CXVSCROLL), r.bottom - CAPTION - TABS_H, TRUE);
        SetWindowRgn(g_tree, CreateRectRgn(0, 0, g_treeWidth, r.bottom - CAPTION - TABS_H), FALSE);
        InvalidateRect(g_tree, NULL, FALSE);
        left = g_treeWidth + SPLIT;
    }
    else
    {
        left = SPLIT; /* keep an edge to drag the tree back out */
    }
    EnableMenuItem(g_menu, ID_CLOSEFOLDER, g_hasFolder ? MF_ENABLED : MF_GRAYED);
    Tree_MoveHeader(g_showTree, CAPTION, g_treeWidth);
    ShowWindow(g_tree, g_showTree && !Tree_Closed() ? SW_SHOW : SW_HIDE);
    Tabs_Move(left, CAPTION, r.right - left);
    Find_Move(left, CAPTION + TABS_H, r.right - left);
    top = CAPTION + TABS_H + Find_Height();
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
    /* the minimap needs a text file and enough room */
    if (g_showMap && !Image_IsImage(g_path) && width >= 400)
    {
        width -= MINIMAP_W;
        Minimap_Show(left + width, top, r.bottom - top);
    }
    else
        Minimap_Hide();
    MoveWindow(g_edit, left, top, width, r.bottom - top, TRUE);
    if (Image_IsImage(g_path))
    {
        ShowWindow(g_edit, SW_HIDE);
        Image_Show(left, top, r.right - left, r.bottom - top);
    }
    else
    {
        Image_Hide();
        ShowWindow(g_edit, SW_SHOW);
    }
    /* erase and repaint now, or parts of the old layout stay on screen */
    RedrawWindow(g_main, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

static int OnSplitter(int x)
{
    int edge = g_showTree ? g_treeWidth : 0;
    return x >= edge && x < edge + SPLIT;
}

static void DragTree(int x)
{
    int show = x >= TREE_MIN / 2;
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

/* the encoding to save with from now on */
static void SetEncoding(int sjis)
{
    Tab *t = Tabs_Edit(Tabs_Current());
    if (Image_IsImage(g_path) || sjis == (g_enc == ENC_SJIS))
        return;
    g_enc = sjis ? ENC_SJIS : ENC_UTF8;
    if (g_path[0] || Sci(SCI_GETLENGTH, 0, 0))
        t->unsynced = UNSYNCED_ENCODING;
    t->rev++; /* the backup stores it */
    UpdateTitle();
    InvalidateRect(g_main, NULL, FALSE);
}

static void Command(int id)
{
    wchar_t path[MAX_PATH] = L"";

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
    case ID_GOTO:
        if (!Image_IsImage(g_path))
            Goto_Show();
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
        SwitchTab((Tabs_Current() + (id == ID_NEXTTAB ? 1 : Tabs_Count() - 1)) % Tabs_Count());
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
        }
        break;
    case ID_CLOSEFOLDER:
        if (!g_hasFolder)
            break;
        Tree_Close();
        g_hasFolder = 0;
        Layout();
        SetFocus(g_edit);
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
    case ID_ENC_UTF8:
    case ID_ENC_SJIS:
        SetEncoding(id == ID_ENC_SJIS);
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
    AppendMenuW(file, MF_STRING, ID_OPEN, L"開く(&O)...\tCtrl+O");
    AppendMenuW(file, MF_STRING, ID_FOLDER, L"フォルダーを開く(&F)...");
    AppendMenuW(file, MF_STRING, ID_CLOSEFOLDER, L"フォルダーを閉じる(&L)");
    AppendMenuW(file, MF_STRING, ID_SAVE, L"保存(&S)\tCtrl+S");
    AppendMenuW(file, MF_STRING, ID_SAVEAS, L"名前を付けて保存(&A)...\tCtrl+Shift+S");
    {
        HMENU enc = CreatePopupMenu();
        AppendMenuW(enc, MF_STRING, ID_ENC_UTF8, L"UTF-8");
        AppendMenuW(enc, MF_STRING, ID_ENC_SJIS, L"Shift_JIS");
        AppendMenuW(file, MF_POPUP, (UINT_PTR)enc, L"文字コード(&E)");
    }
    AppendMenuW(file, MF_SEPARATOR, 0, NULL);
    AppendMenuW(file, MF_STRING, ID_CLOSETAB, L"タブを閉じる(&C)\tCtrl+W");
    AppendMenuW(file, MF_STRING, ID_EXIT, L"終了(&X)");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)file, L"ファイル(&F)");
    file = CreatePopupMenu();
    AppendMenuW(file, MF_STRING, ID_TOGGLE, L"ファイルツリー(&T)\tCtrl+B");
    AppendMenuW(file, MF_STRING, ID_FIND, L"検索(&S)\tCtrl+F");
    AppendMenuW(file, MF_STRING, ID_REPLACE, L"置換(&R)\tCtrl+H");
    AppendMenuW(file, MF_STRING, ID_GOTO, L"行へ移動(&G)...\tCtrl+G");
    AppendMenuW(file, MF_STRING | MF_CHECKED, ID_MINIMAP, L"ミニマップ(&M)");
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
    if (g_hasFolder)
        wcscpy_s(s->folder, MAX_PATH, Tree_Folder());
    s->treeWidth = g_treeWidth;
    s->showTree = g_showTree;
    s->showMinimap = g_showMap;
    s->termHeight = g_termHeight;
    s->active = -1;
    Tabs_SaveView();
    for (i = 0; i < Tabs_Count(); i++)
    {
        const Tab *t = Tabs_Get(i);
        if (!t->path[0])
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
    int i, active;
    for (i = 0; i < s->count; i++)
    {
        const wchar_t *path = s->files[i].path;
        DWORD attr = GetFileAttributesW(path);
        if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY))
            continue; /* moved or deleted */
        OpenInTab(path);
        if (_wcsicmp(g_path, path))
            continue;
        Sci(SCI_GOTOPOS, s->files[i].caret, 0);
        Sci(SCI_SETFIRSTVISIBLELINE, s->files[i].top, 0);
    }
    if (s->active >= 0 && s->active < s->count)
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
        if ((g_path[0] || Sci(SCI_GETMODIFY, 0, 0) || Sci(SCI_GETLENGTH, 0, 0)) && !NewTab())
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
    MessageBoxW(g_main, text, L"PromEditor", g_conflicts ? MB_ICONWARNING : MB_ICONINFORMATION);
}

/* files and folders from Explorer: opened when nothing else is in the way */
static wchar_t *g_queue[QUEUE_MAX];
static int g_queued, g_ready, g_quitting;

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

/* over the tree for folders, otherwise over the editor */
static void ShowDropHint(int folder)
{
    RECT r, term;
    POINT origin = {0, 0};
    int width = folder ? 240 : 160, x, y;

    GetClientRect(g_main, &r);
    r.bottom -= STATUS;
    r.top = CAPTION + TABS_H;
    if (folder && g_showTree)
    {
        r.top = CAPTION;
        r.right = g_treeWidth;
    }
    else
    {
        r.left = g_showTree ? g_treeWidth + SPLIT : SPLIT;
        if (g_showTerm && GetWindowRect(g_term, &term))
        {
            ScreenToClient(g_main, (POINT *)&term);
            r.bottom = term.top;
        }
    }
    ClientToScreen(g_main, &origin);
    OffsetRect(&r, origin.x, origin.y);
    g_hintText = folder ? L"ドロップしてフォルダーを開く" : L"ドロップして開く";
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
    ShowDropHint(OnlyFolders(data));
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE DropOver(IDropTarget *self, DWORD keys, POINTL pt, DWORD *effect)
{
    if (!g_dragFiles && self == &g_editDrop)
        return g_sciDrop->lpVtbl->DragOver(g_sciDrop, keys, pt, effect);
    *effect &= g_dragFiles > 0 ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE DropLeave(IDropTarget *self)
{
    if (!g_dragFiles && self == &g_editDrop)
        return g_sciDrop->lpVtbl->DragLeave(g_sciDrop);
    HideDropHint();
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
        QueueDrop((HDROP)medium.hGlobal);
        ReleaseStgMedium(&medium);
    }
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

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    LRESULT result;
    /* remember where the keyboard was when leaving the window */
    if (msg == WM_ACTIVATE && LOWORD(wp) == WA_INACTIVE)
        g_termFocus = g_term && Terminal_HasFocus();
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
        Command(LOWORD(wp));
        return 0;
    case WM_NOTIFY:
    {
        NMHDR *hdr = (NMHDR *)lp;
        if (g_tree && hdr->hwndFrom == g_tree)
            return Tree_Notify(hwnd, hdr);
        else if (hdr->code == SCN_SAVEPOINTLEFT || hdr->code == SCN_SAVEPOINTREACHED)
            UpdateTitle();
        else if (hdr->code == SCN_MODIFIED && hdr->hwndFrom == g_edit)
        {
            if (((SCNotification *)lp)->modificationType & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT))
                Tabs_Changed();
        }
        else if (hdr->code == SCN_CHARADDED)
            AutoEdit_CharAdded(g_edit, ((SCNotification *)lp)->ch);
        else if ((hdr->code == SCN_FOCUSIN || hdr->code == SCN_FOCUSOUT) && hdr->hwndFrom == g_edit)
            MarkCaretLine(hdr->code == SCN_FOCUSIN);
        else if (hdr->code == SCN_UPDATEUI)
        {
            RECT r;
            MarkCaretLine(GetFocus() == g_edit);
            HighlightBrace();
            Colors_Update(g_edit);
            Minimap_Update();
            GetClientRect(hwnd, &r);
            r.top = r.bottom - STATUS;
            InvalidateRect(hwnd, &r, FALSE);
        }
        return 0;
    }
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
            CheckDisk();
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
    case WM_APP_DISK:
        CheckDisk();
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
        Tree_NameDone(hwnd);
        return 0;
    case WM_APP_TREEBUTTON:
        Tree_Button(hwnd, (int)wp);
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
        Layout();
        return 0;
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
        break;
    }
    case WM_LBUTTONDOWN:
        if (OnSplitter((short)LOWORD(lp)))
        {
            g_drag = 1;
            SetCapture(hwnd);
        }
        return 0;
    case WM_MOUSEMOVE:
        if (g_drag)
            DragTree((short)LOWORD(lp));
        return 0;
    case WM_LBUTTONUP:
        if (g_drag)
            ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        g_drag = 0;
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
        SetFocus(g_termFocus && g_showTerm ? g_term : g_edit);
        g_termFocus = 0;
        return 0;
    case WM_DESTROY:
        RevokeDragDrop(hwnd);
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
    HACCEL accel;
    int restore;
    ACCEL keys[] = {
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
        {FCONTROL | FVIRTKEY, VK_OEM_3, ID_TERMINAL}, /* @ (JIS), ` (US) */
        {FCONTROL | FSHIFT | FVIRTKEY, VK_OEM_3, ID_NEWTERM},
        {FALT | FVIRTKEY, 'F', ID_MENU_FILE},
        {FALT | FVIRTKEY, 'V', ID_MENU_VIEW},
        {FCONTROL | FVIRTKEY, 'O', ID_OPEN},
        {FCONTROL | FVIRTKEY, 'S', ID_SAVE},
        {FCONTROL | FSHIFT | FVIRTKEY, 'S', ID_SAVEAS},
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
        MessageBoxW(NULL, L"Scintilla.dll / Lexilla.dll が読み込めません。", L"PromEditor", MB_ICONERROR);
        return 1;
    }
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1)); /* see src\app.rc */
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"PromEditorMain";
    wc.hbrBackground = CreateSolidBrush(RGB(45, 45, 48));
    Ui_InitDarkMode();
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
    if (FAILED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED)))
        return 1;
    g_tree = Tree_Create(hwnd, inst);
    if (!g_tree)
        return 1;
    Tabs_Create(hwnd, g_edit, inst);
    Backup_Init(inst);
    Find_Create(hwnd, g_edit, inst);
    Goto_Create(hwnd, g_edit, inst);
    Minimap_Create(hwnd, g_edit, inst);
    Image_Create(hwnd, inst);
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
        g_treeWidth = g_session.treeWidth;
    Layout();
    UpdateTitle();
    accel = CreateAcceleratorTableW(keys, ARRAYSIZE(keys));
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

    while (GetMessageW(&msg, NULL, 0, 0) > 0)
    {
        if (Terminal_Wants(&msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        else if (Tree_Editing(&msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        else if (!Goto_Message(&msg) && !Find_Message(&msg) && !TranslateAcceleratorW(hwnd, accel, &msg))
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