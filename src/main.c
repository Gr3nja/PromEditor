#include <windows.h>
#include <commdlg.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "Scintilla.h"
#include "SciLexer.h"

typedef void *(__stdcall *CreateLexerFn)(const char *name);
static HWND g_edit;

static sptr_t Sci(UINT msg, uptr_t w, sptr_t l)
{
    return SendMessageW(g_edit, msg, w, l);
}

static void SetupEditor(HMODULE lexilla)
{
    CreateLexerFn create = (CreateLexerFn)GetProcAddress(lexilla, "CreateLexer");

    Sci(SCI_SETCODEPAGE, SC_CP_UTF8, 0);
    Sci(SCI_STYLESETFONT, STYLE_DEFAULT, (sptr_t) "Consolas");
    Sci(SCI_STYLESETSIZE, STYLE_DEFAULT, 11);
    Sci(SCI_STYLECLEARALL, 0, 0);
    Sci(SCI_SETMARGINTYPEN, 0, SC_MARGIN_NUMBER);
    Sci(SCI_SETMARGINWIDTHN, 0, 48);
    Sci(SCI_SETMARGINCURSORN, 0, SC_CURSORARROW);
    Sci(SCI_SETTABWIDTH, 4, 0);

    if (create)
    {
        Sci(SCI_SETILEXER, 0, (sptr_t)create("cpp"));
        Sci(SCI_SETKEYWORDS, 0, (sptr_t) "break case char const continue default do double else "
                                         "enum float for if int long return short sizeof static struct switch typedef "
                                         "unsigned void while");
        Sci(SCI_STYLESETFORE, SCE_C_WORD, RGB(0, 0, 200));
        Sci(SCI_STYLESETFORE, SCE_C_STRING, RGB(160, 30, 30));
        Sci(SCI_STYLESETFORE, SCE_C_COMMENT, RGB(0, 128, 0));
        Sci(SCI_STYLESETFORE, SCE_C_COMMENTLINE, RGB(0, 128, 0));
    }
}

enum
{
    ID_NEW = 100,
    ID_OPEN,
    ID_SAVE,
    ID_SAVEAS,
    ID_EXIT
};

static HWND g_main;
static wchar_t g_path[MAX_PATH]; /* empty = untitled */
static int g_bom;                /* keep the UTF-8 BOM if the file had one */

static void Error(const wchar_t *text)
{
    MessageBoxW(g_main, text, L"PromEditor", MB_ICONERROR);
}

static void UpdateTitle(void)
{
    wchar_t title[MAX_PATH + 32];
    swprintf_s(title, ARRAYSIZE(title), L"%s%s - PromEditor",
               Sci(SCI_GETMODIFY, 0, 0) ? L"*" : L"", g_path[0] ? g_path : L"無題");
    SetWindowTextW(g_main, title);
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

static int LoadDocument(const wchar_t *path)
{
    HANDLE f;
    LARGE_INTEGER size;
    DWORD read = 0;
    char *data, *text, *lf;
    size_t len;
    int bom;

    f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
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

    bom = read >= 3 && memcmp(data, "\xEF\xBB\xBF", 3) == 0;
    text = data + (bom ? 3 : 0);
    len = read - (bom ? 3 : 0);

    /* Refuse non UTF-8 so that saving never corrupts the file */
    if (len && (memchr(text, '\0', len) ||
                !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, (int)len, NULL, 0)))
    {
        free(data);
        Error(L"UTF-8以外のファイル(Shift_JISやバイナリなど)には、まだ対応していません。");
        return 0;
    }

    lf = strchr(text, '\n');
    Sci(SCI_SETEOLMODE, (lf && (lf == text || lf[-1] != '\r')) ? SC_EOL_LF : SC_EOL_CRLF, 0);
    SetDocument(text, len);
    free(data);
    g_bom = bom;
    wcscpy_s(g_path, MAX_PATH, path);
    UpdateTitle();
    return 1;
}

/* Write to a temporary file first, then swap it in */
static int WriteDocument(const wchar_t *path)
{
    wchar_t tmp[MAX_PATH + 16];
    DWORD len = (DWORD)Sci(SCI_GETLENGTH, 0, 0), written = 0;
    const char *text = (const char *)Sci(SCI_GETCHARACTERPOINTER, 0, 0);
    HANDLE f;
    int ok = 1;

    swprintf_s(tmp, ARRAYSIZE(tmp), L"%s.promtmp", path);
    f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    if (g_bom)
        ok = WriteFile(f, "\xEF\xBB\xBF", 3, &written, NULL) && written == 3;
    if (ok)
        ok = WriteFile(f, text, len, &written, NULL) && written == len;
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

    wcscpy_s(path, MAX_PATH, g_path);
    if ((saveAs || !path[0]) && !AskPath(path, 1))
        return 0;
    if (!WriteDocument(path))
    {
        Error(L"保存に失敗しました。");
        return 0;
    }
    wcscpy_s(g_path, MAX_PATH, path);
    Sci(SCI_SETSAVEPOINT, 0, 0);
    UpdateTitle();
    return 1;
}

/* Returns 1 when it is OK to throw away the current buffer */
static int ConfirmDiscard(void)
{
    int answer;
    if (!Sci(SCI_GETMODIFY, 0, 0))
        return 1;
    answer = MessageBoxW(g_main, L"変更を保存しますか?", L"PromEditor",
                         MB_YESNOCANCEL | MB_ICONWARNING);
    if (answer == IDYES)
        return Save(0);
    return answer == IDNO;
}

static void Command(int id)
{
    wchar_t path[MAX_PATH] = L"";

    switch (id)
    {
    case ID_NEW:
        if (!ConfirmDiscard())
            break;
        g_path[0] = L'\0';
        g_bom = 0;
        Sci(SCI_SETEOLMODE, SC_EOL_CRLF, 0);
        SetDocument("", 0);
        UpdateTitle();
        break;
    case ID_OPEN:
        if (ConfirmDiscard() && AskPath(path, 0))
            LoadDocument(path);
        break;
    case ID_SAVE:
        Save(0);
        break;
    case ID_SAVEAS:
        Save(1);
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
    AppendMenuW(file, MF_STRING, ID_SAVE, L"保存(&S)\tCtrl+S");
    AppendMenuW(file, MF_STRING, ID_SAVEAS, L"名前を付けて保存(&A)...\tCtrl+Shift+S");
    AppendMenuW(file, MF_SEPARATOR, 0, NULL);
    AppendMenuW(file, MF_STRING, ID_EXIT, L"終了(&X)");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)file, L"ファイル(&F)");
    return bar;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_COMMAND:
        Command(LOWORD(wp));
        return 0;
    case WM_NOTIFY:
    {
        UINT code = ((SCNotification *)lp)->nmhdr.code;
        if (code == SCN_SAVEPOINTLEFT || code == SCN_SAVEPOINTREACHED)
            UpdateTitle();
        return 0;
    }
    case WM_CLOSE:
        if (ConfirmDiscard())
            DestroyWindow(hwnd);
        return 0;
    case WM_QUERYENDSESSION:
        return ConfirmDiscard();
    case WM_SIZE:
        MoveWindow(g_edit, 0, 0, LOWORD(lp), HIWORD(lp), TRUE);
        return 0;
    case WM_SETFOCUS:
        SetFocus(g_edit);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmd, int show)
{
    HMODULE sci = LoadLibraryW(L"Scintilla.dll");
    HMODULE lex = LoadLibraryW(L"Lexilla.dll");
    WNDCLASSW wc = {0};
    HWND hwnd;
    MSG msg;
    HACCEL accel;
    ACCEL keys[] = {
        {FCONTROL | FVIRTKEY, 'N', ID_NEW},
        {FCONTROL | FVIRTKEY, 'O', ID_OPEN},
        {FCONTROL | FVIRTKEY, 'S', ID_SAVE},
        {FCONTROL | FSHIFT | FVIRTKEY, 'S', ID_SAVEAS},
    };

    if (!sci || !lex)
    {
        MessageBoxW(NULL, L"Scintilla.dll / Lexilla.dll が読み込めません。", L"PromEditor", MB_ICONERROR);
        return 1;
    }
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"PromEditorMain";
    RegisterClassW(&wc);

    hwnd = CreateWindowExW(0, wc.lpszClassName, L"PromEditor", WS_OVERLAPPEDWINDOW,
                           CW_USEDEFAULT, CW_USEDEFAULT, 900, 600, NULL, CreateMainMenu(), inst, NULL);
    if (!hwnd)
        return 1;
    g_main = hwnd;
    g_edit = CreateWindowExW(0, L"Scintilla", L"", WS_CHILD | WS_VISIBLE,
                             0, 0, 0, 0, hwnd, NULL, inst, NULL);
    if (!g_edit)
        return 1;

    SetupEditor(lex);
    UpdateTitle();
    accel = CreateAcceleratorTableW(keys, ARRAYSIZE(keys));
    ShowWindow(hwnd, show);
    SetFocus(g_edit);

    while (GetMessageW(&msg, NULL, 0, 0) > 0)
    {
        if (!TranslateAcceleratorW(hwnd, accel, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return (int)msg.wParam;
}