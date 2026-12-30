#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "Scintilla.h"
#include "SciLexer.h"
#include "tree.h"
#include "lang.h"
#include "ui.h"
#include <uxtheme.h>

static HWND g_edit;
static CreateLexerFn g_create;
static const wchar_t *g_lang;

static sptr_t Sci(UINT msg, uptr_t w, sptr_t l)
{
    return SendMessageW(g_edit, msg, w, l);
}

/* Scintilla scrolls by whole lines, so spread each wheel turn over several frames */
#define SCROLL_TIMER 0x5000
static LRESULT CALLBACK SmoothScrollProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                         UINT_PTR id, DWORD_PTR data)
{
    static int pending, rest;

    if (msg == WM_MOUSEWHEEL && !(GET_KEYSTATE_WPARAM(wp) & (MK_CONTROL | MK_SHIFT)))
    {
        UINT per = 3;
        int lines;
        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &per, 0);
        if (per > 100)
            per = 20; /* "one screen at a time" setting */
        rest += GET_WHEEL_DELTA_WPARAM(wp) * (int)per;
        lines = -(rest / WHEEL_DELTA);
        rest %= WHEEL_DELTA;
        if ((lines > 0 && pending < 0) || (lines < 0 && pending > 0))
            pending = 0;
        pending += lines;
        if (pending)
            SetTimer(hwnd, SCROLL_TIMER, 15, NULL);
        return 0;
    }
    if (msg == WM_TIMER && wp == SCROLL_TIMER)
    {
        int step = pending / 4;
        if (!step)
            step = pending > 0 ? 1 : pending < 0 ? -1
                                                 : 0;
        if (step)
            SendMessageW(hwnd, SCI_LINESCROLL, 0, step);
        pending -= step;
        if (!pending)
            KillTimer(hwnd, SCROLL_TIMER);
        return 0;
    }
    if (msg == WM_KEYDOWN || msg == WM_LBUTTONDOWN)
        pending = 0;
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static void SetupEditor(HMODULE lexilla)
{
    CreateLexerFn create = (CreateLexerFn)GetProcAddress(lexilla, "CreateLexer");
    if (!create)
        ExitProcess(1);

    Sci(SCI_SETTECHNOLOGY, SC_TECHNOLOGY_DIRECTWRITE, 0);
    Sci(SCI_SETCODEPAGE, SC_CP_UTF8, 0);
    Sci(SCI_SETLAYOUTCACHE, SC_CACHE_PAGE, 0);
    SetWindowSubclass(g_edit, SmoothScrollProc, 1, 0);
    Sci(SCI_STYLESETFONT, STYLE_DEFAULT, (sptr_t) "Consolas");
    Sci(SCI_STYLESETSIZE, STYLE_DEFAULT, 11);
    Sci(SCI_STYLESETBACK, STYLE_DEFAULT, RGB(30, 30, 30));
    Sci(SCI_STYLESETFORE, STYLE_DEFAULT, RGB(212, 212, 212));
    Sci(SCI_SETCARETFORE, RGB(220, 220, 220), 0);
    Sci(SCI_SETSELBACK, 1, RGB(38, 79, 120));
    Sci(SCI_SETMARGINTYPEN, 0, SC_MARGIN_NUMBER);
    Sci(SCI_SETMARGINWIDTHN, 0, 48);
    Sci(SCI_SETMARGINCURSORN, 0, SC_CURSORARROW);
    Sci(SCI_SETTABWIDTH, 4, 0);
    Sci(SCI_SETMARGINLEFT, 0, 8);
    Sci(SCI_SETEXTRAASCENT, 1, 0);
    Sci(SCI_SETEXTRADESCENT, 1, 0);
    Sci(SCI_SETCARETLINEBACK, RGB(42, 42, 42), 0);
    Sci(SCI_SETCARETLINEVISIBLE, 1, 0);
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
    ID_TOGGLE
};

#define SPLIT 4
#define TREE_MIN 165                       /* dragging below half of this folds the tree */
#define STATUS GetSystemMetrics(SM_CYMENU) /* same height as the menu bar */
static HWND g_tree;
static int g_treeWidth = 220, g_hasFolder, g_showTree, g_drag;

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
    g_lang = Lang_Apply(g_edit, g_create, g_path);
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
    g_lang = Lang_Apply(g_edit, g_create, g_path);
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
    above = client;
    above.bottom -= STATUS;
    SetDCBrushColor(screen, RGB(45, 45, 48));
    FillRect(screen, &above, (HBRUSH)GetStockObject(DC_BRUSH));

    SetRect(&r, 0, 0, client.right, STATUS);
    dc = CreateCompatibleDC(screen);
    bmp = CreateCompatibleBitmap(screen, r.right, r.bottom);
    oldBmp = SelectObject(dc, bmp);
    SetDCBrushColor(dc, RGB(0x82, 0xaf, 0x3c));
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    swprintf_s(text, ARRAYSIZE(text), L"行 %d、列 %d      %s      %s      %s",
               (int)Sci(SCI_LINEFROMPOSITION, pos, 0) + 1, (int)Sci(SCI_GETCOLUMN, pos, 0) + 1,
               g_bom ? L"UTF-8 (BOM)" : L"UTF-8",
               Sci(SCI_GETEOLMODE, 0, 0) == SC_EOL_LF ? L"LF" : L"CRLF", g_lang);
    oldFont = SelectObject(dc, Ui_Font());
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(20, 20, 20));
    r.right -= 14;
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
    int left = 0;
    GetClientRect(g_main, &r);
    r.bottom -= STATUS;
    if (g_showTree)
    {
        int max = r.right - 100;
        if (g_treeWidth > max)
            g_treeWidth = max;
        if (g_treeWidth < TREE_MIN)
            g_treeWidth = TREE_MIN;
        MoveWindow(g_tree, 0, 0, g_treeWidth + GetSystemMetrics(SM_CXVSCROLL), r.bottom, TRUE);
        SetWindowRgn(g_tree, CreateRectRgn(0, 0, g_treeWidth, r.bottom), FALSE);
        InvalidateRect(g_tree, NULL, FALSE);
        left = g_treeWidth + SPLIT;
    }
    else if (g_hasFolder)
    {
        left = SPLIT; /* keep an edge to drag the tree back out */
    }
    ShowWindow(g_tree, g_showTree ? SW_SHOW : SW_HIDE);
    MoveWindow(g_edit, left, 0, r.right - left, r.bottom, TRUE);
    InvalidateRect(g_main, NULL, FALSE);
}

static int OnSplitter(int x)
{
    int edge = g_showTree ? g_treeWidth : 0;
    return g_hasFolder && x >= edge && x < edge + SPLIT;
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
        g_lang = Lang_Apply(g_edit, g_create, g_path);
        UpdateTitle();
        break;
    case ID_OPEN:
        if (ConfirmDiscard() && AskPath(path, 0))
            LoadDocument(path);
        break;
    case ID_FOLDER:
        if (Tree_OpenFolder(g_main))
        {
            g_hasFolder = g_showTree = 1;
            Layout();
        }
        break;
    case ID_TOGGLE:
        if (!g_hasFolder)
            break;
        g_showTree = !g_showTree;
        Layout();
        if (!g_showTree)
            SetFocus(g_edit);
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
    AppendMenuW(file, MF_STRING, ID_FOLDER, L"フォルダーを開く(&F)...");
    AppendMenuW(file, MF_STRING, ID_SAVE, L"保存(&S)\tCtrl+S");
    AppendMenuW(file, MF_STRING, ID_SAVEAS, L"名前を付けて保存(&A)...\tCtrl+Shift+S");
    AppendMenuW(file, MF_SEPARATOR, 0, NULL);
    AppendMenuW(file, MF_STRING, ID_EXIT, L"終了(&X)");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)file, L"ファイル(&F)");
    file = CreatePopupMenu();
    AppendMenuW(file, MF_STRING, ID_TOGGLE, L"ファイルツリー(&T)\tCtrl+B");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)file, L"表示(&V)");
    return bar;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    LRESULT result;
    if (Ui_MenuMessage(hwnd, msg, wp, lp, &result))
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
            Tree_Notify(hwnd, hdr);
        else if (hdr->code == SCN_SAVEPOINTLEFT || hdr->code == SCN_SAVEPOINTREACHED)
            UpdateTitle();
        else if (hdr->code == SCN_UPDATEUI)
        {
            RECT r;
            GetClientRect(hwnd, &r);
            r.top = r.bottom - STATUS;
            InvalidateRect(hwnd, &r, FALSE);
        }
        return 0;
    }
    case WM_APP_OPENFILE:
    {
        wchar_t *path = (wchar_t *)lp;
        if (_wcsicmp(path, g_path) && ConfirmDiscard())
            LoadDocument(path);
        free(path);
        SetFocus(g_edit);
        return 0;
    }
    case WM_SETCURSOR:
    {
        POINT pt;
        GetCursorPos(&pt);
        ScreenToClient(hwnd, &pt);
        if ((HWND)wp == hwnd && LOWORD(lp) == HTCLIENT && OnSplitter(pt.x))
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
        if (ConfirmDiscard())
            DestroyWindow(hwnd);
        return 0;
    case WM_QUERYENDSESSION:
        return ConfirmDiscard();
    case WM_SIZE:
        if (g_edit)
            Layout();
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
        {FCONTROL | FVIRTKEY, 'B', ID_TOGGLE},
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
    wc.hbrBackground = CreateSolidBrush(RGB(45, 45, 48));
    Ui_InitDarkMode();
    RegisterClassW(&wc);

    hwnd = CreateWindowExW(0, wc.lpszClassName, L"PromEditor", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                           CW_USEDEFAULT, CW_USEDEFAULT, 900, 600, NULL, CreateMainMenu(), inst, NULL);
    if (!hwnd)
        return 1;
    g_main = hwnd;
    Ui_DarkTitleBar(hwnd);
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
    Layout();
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