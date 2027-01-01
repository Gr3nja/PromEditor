/* git init, the first commit, a new repository on GitHub and the first push */
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <git2.h>
#include "publish.h"
#include "gitpanel.h"
#include "gitsync.h"
#include "github.h"
#include "dialog.h"
#include "git.h"
#include "ui.h"
#include "theme.h"

#define BACK RGB(24, 26, 31)
#define FIELD RGB(35, 38, 46)
#define EDGE RGB(58, 64, 78)
#define ACCENT RGB(56, 139, 253)
#define CARD_Y 188
#define CARD_ROW 36
#define ID_NAME 1
#define ID_DESC 2
#define ID_ONLINE 3
#define ID_PRIVATE 4
#define ID_GO 5
#define ID_BACK 6
#define ID_README 7
#define ID_IGNORE 8
#define ID_LICENSE 9
#define WM_APP_CREATED (WM_APP + 20)

static HWND g_view, g_panel, g_name, g_desc, g_online, g_private, g_go, g_back;
static int g_shown, g_busy, g_existing, g_isOnline = 1, g_isPrivate = 1;
static wchar_t g_folder[MAX_PATH], g_status[600];
static char g_repoName[128], g_about[1100], g_url[512];
static volatile LONG g_cancel;
static HWND g_readme, g_gitignore, g_license;
static int g_addReadme, g_ignoreKind, g_licenseKind; /* 0: none */
static HWND g_hot;                                   /* the button under the mouse */
static int g_keys;                                   /* focus rings only for the keyboard */
static char g_title[512], g_summary[1100];           /* for README.md, not escaped */

static const wchar_t *const IGNORE_NAMES[] = {L"なし", L"C / C++", L"Visual Studio", L"Python", L"Node", L"Java"};
static const char *const IGNORE_TEXT[] = {
    "",
    "build/\n*.o\n*.obj\n*.exe\n*.dll\n*.lib\n*.pdb\n*.ilk\n*.res\n",
    ".vs/\nbin/\nobj/\nx64/\nDebug/\nRelease/\n*.user\n",
    "__pycache__/\n*.py[cod]\n.venv/\nvenv/\nbuild/\ndist/\n*.egg-info/\n",
    "node_modules/\ndist/\nnpm-debug.log*\n",
    "*.class\n*.jar\ntarget/\nbuild/\n.gradle/\n"};
static const wchar_t *const LICENSE_NAMES[] = {L"なし", L"MIT", L"0BSD"};

typedef struct
{
    int count, skipped;
    wchar_t names[600];
    char ignore[4096];
} Files;

static void Say(const wchar_t *text)
{
    wcsncpy_s(g_status, ARRAYSIZE(g_status), text, _TRUNCATE);
    InvalidateRect(g_view, NULL, TRUE);
}

static void SayGit(void)
{
    const git_error *e = git_error_last();
    wchar_t text[600] = L"Git の操作に失敗しました。";
    if (e && e->message)
        MultiByteToWideChar(CP_UTF8, 0, e->message, -1, text, ARRAYSIZE(text) - 1);
    Say(text);
}

static void Busy(int busy)
{
    g_busy = busy;
    EnableWindow(g_go, !busy);
    InvalidateRect(g_view, NULL, TRUE);
}

/* keys, passwords and files GitHub refuses are left out and listed in .gitignore */
static int Filter(const char *path, const char *spec, void *data)
{
    Files *f = (Files *)data;
    const char *name = strrchr(path, '/'), *dot;
    wchar_t wide[MAX_PATH], full[MAX_PATH * 2];
    WIN32_FILE_ATTRIBUTE_DATA info;
    int skip;
    (void)spec;
    name = name ? name + 1 : path;
    if (!*name) /* a repository inside this one */
        return 1;
    dot = strrchr(name, '.');
    skip = !_stricmp(name, ".env") || (!_strnicmp(name, ".env.", 5) && _stricmp(name, ".env.example")) ||
           !_stricmp(name, "id_rsa") || !_stricmp(name, "id_ed25519") ||
           (dot && (!_stricmp(dot, ".pem") || !_stricmp(dot, ".key") || !_stricmp(dot, ".pfx")));
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, MAX_PATH))
        return 1;
    _snwprintf_s(full, ARRAYSIZE(full), _TRUNCATE, L"%s\\%s", g_folder, wide);
    if (GetFileAttributesExW(full, GetFileExInfoStandard, &info) &&
        (info.nFileSizeHigh || info.nFileSizeLow > 100u * 1024 * 1024))
        skip = 1;
    if (!skip)
    {
        f->count++;
        return 0;
    }
    if (strlen(f->ignore) + strlen(path) + 4 < sizeof(f->ignore))
    {
        strcat_s(f->ignore, sizeof(f->ignore), "/");
        strcat_s(f->ignore, sizeof(f->ignore), path);
        strcat_s(f->ignore, sizeof(f->ignore), "\n");
    }
    if (++f->skipped <= 5)
    {
        wcsncat_s(f->names, ARRAYSIZE(f->names), L"\n・", _TRUNCATE);
        wcsncat_s(f->names, ARRAYSIZE(f->names), wide, _TRUNCATE);
    }
    return 1;
}

static void Append(const wchar_t *file, const char *text)
{
    wchar_t path[MAX_PATH * 2];
    HANDLE h;
    DWORD done;
    _snwprintf_s(path, ARRAYSIZE(path), _TRUNCATE, L"%s\\%s", g_folder, file);
    h = CreateFileW(path, FILE_APPEND_DATA, 0, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return;
    WriteFile(h, text, (DWORD)strlen(text), &done, NULL);
    CloseHandle(h);
}

/* writes a new file; an existing one is never overwritten. 1 if created */
static int Create(const wchar_t *file, const char *text)
{
    wchar_t path[MAX_PATH * 2];
    HANDLE h;
    DWORD done;
    _snwprintf_s(path, ARRAYSIZE(path), _TRUNCATE, L"%s\\%s", g_folder, file);
    h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    WriteFile(h, text, (DWORD)strlen(text), &done, NULL);
    CloseHandle(h);
    return 1;
}

static void Remove(const wchar_t *file)
{
    wchar_t path[MAX_PATH * 2];
    _snwprintf_s(path, ARRAYSIZE(path), _TRUNCATE, L"%s\\%s", g_folder, file);
    DeleteFileW(path);
}

static int Exists(const wchar_t *file)
{
    wchar_t path[MAX_PATH * 2];
    _snwprintf_s(path, ARRAYSIZE(path), _TRUNCATE, L"%s\\%s", g_folder, file);
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

static void LicenseText(const char *holder, char *out, size_t size)
{
    SYSTEMTIME now;
    GetLocalTime(&now);
    if (g_licenseKind == 1)
        _snprintf_s(out, size, _TRUNCATE,
                    "MIT License\n\nCopyright (c) %d %s\n\n"
                    "Permission is hereby granted, free of charge, to any person obtaining a copy\n"
                    "of this software and associated documentation files (the \"Software\"), to deal\n"
                    "in the Software without restriction, including without limitation the rights\n"
                    "to use, copy, modify, merge, publish, distribute, sublicense, and/or sell\n"
                    "copies of the Software, and to permit persons to whom the Software is\n"
                    "furnished to do so, subject to the following conditions:\n\n"
                    "The above copyright notice and this permission notice shall be included in all\n"
                    "copies or substantial portions of the Software.\n\n"
                    "THE SOFTWARE IS PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR\n"
                    "IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,\n"
                    "FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE\n"
                    "AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER\n"
                    "LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,\n"
                    "OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE\n"
                    "SOFTWARE.\n",
                    now.wYear, holder);
    else
        _snprintf_s(out, size, _TRUNCATE,
                    "Copyright (C) %d by %s\n\n"
                    "Permission to use, copy, modify, and/or distribute this software for any\n"
                    "purpose with or without fee is hereby granted.\n\n"
                    "THE SOFTWARE IS PROVIDED \"AS IS\" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH\n"
                    "REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY\n"
                    "AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT,\n"
                    "INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM\n"
                    "LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR\n"
                    "OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR\n"
                    "PERFORMANCE OF THIS SOFTWARE.\n",
                    now.wYear, holder);
}

static int HasIdentity(void)
{
    git_config *config = NULL, *snapshot = NULL;
    const char *name = NULL, *email = NULL;
    int ok = !git_config_open_default(&config) && !git_config_snapshot(&snapshot, config) &&
             !git_config_get_string(&name, snapshot, "user.name") &&
             !git_config_get_string(&email, snapshot, "user.email");
    git_config_free(snapshot);
    git_config_free(config);
    return ok;
}

/* init on "main" and commit everything; 1 on success. Asks before committing */
static int Prepare(void)
{
    static Files files;
    char path[MAX_PATH * 3];
    wchar_t text[1200], profile[MAX_PATH] = L"", dotGit[MAX_PATH + 8] = L"";
    git_repository_init_options options = GIT_REPOSITORY_INIT_OPTIONS_INIT;
    git_repository *repo = NULL;
    git_index *index = NULL;
    git_signature *who = NULL;
    git_tree *tree = NULL;
    git_oid treeId, id;
    int ok = 0, cancelled = 0;
    int madeReadme = 0, madeIgnore = 0, madeLicense = 0;
    char extra[2048];

    memset(&files, 0, sizeof(files));
    GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH);
    if (wcslen(g_folder) <= 3 || !_wcsicmp(g_folder, profile))
    {
        Say(L"ドライブ全体やユーザーフォルダーはリポジトリにできません。");
        return 0;
    }
    /* checked before anything is created */
    if (!HasIdentity())
    {
        Say(L"ターミナルで git config --global user.name と user.email を設定してください。");
        return 0;
    }
    options.flags = GIT_REPOSITORY_INIT_NO_REINIT;
    options.initial_head = "main";
    if (!WideCharToMultiByte(CP_UTF8, 0, g_folder, -1, path, sizeof(path), NULL, NULL) ||
        git_repository_init_ext(&repo, path, &options))
    {
        SayGit();
        return 0;
    }
    if (git_signature_default(&who, repo) || git_repository_index(&index, repo))
        goto done;
    /* written before add_all, so the .gitignore already applies */
    if (g_ignoreKind)
        madeIgnore = Create(L".gitignore", IGNORE_TEXT[g_ignoreKind]);
    if (g_addReadme && !Exists(L"README") && !Exists(L"README.txt"))
    {
        _snprintf_s(extra, sizeof(extra), _TRUNCATE, "# %s\n%s%s%s", g_title, g_summary[0] ? "\n" : "", g_summary,
                    g_summary[0] ? "\n" : "");
        madeReadme = Create(L"README.md", extra);
    }
    if (g_licenseKind && !Exists(L"LICENSE.txt") && !Exists(L"LICENSE.md"))
    {
        LicenseText(who->name, extra, sizeof(extra));
        madeLicense = Create(L"LICENSE", extra);
    }
    if (git_index_add_all(index, NULL, GIT_INDEX_ADD_DEFAULT, Filter, &files))
        goto done;
    swprintf_s(text, ARRAYSIZE(text), L"%d件のファイルを最初のコミットにします。%s%s%s", files.count,
               g_isOnline ? g_isPrivate ? L"\nGitHubには非公開で作成します。" : L"\nGitHubで誰でも見られる状態になります。" : L"",
               files.skipped ? L"\n\n次のファイルは除外します（.gitignore に追加）：" : L"", files.names);
    if (Dialog_Box(GetAncestor(g_panel, GA_ROOT), text, L"リポジトリを作成", MB_OKCANCEL | MB_ICONINFORMATION) != IDOK)
    {
        cancelled = 1;
        goto done;
    }
    if (files.skipped)
    {
        Append(L".gitignore", "\n");
        Append(L".gitignore", files.ignore);
        if (git_index_add_bypath(index, ".gitignore"))
            goto done;
    }
    if (!git_index_entrycount(index)) /* a branch needs a commit */
    {
        Append(L"README.md", "# project\n");
        if (git_index_add_bypath(index, "README.md"))
            goto done;
    }
    if (git_index_write_tree(&treeId, index) || git_index_write(index) || git_tree_lookup(&tree, repo, &treeId) ||
        git_commit_create(&id, repo, "HEAD", who, who, "UTF-8", "Initial commit\n", tree, 0, NULL))
        goto done;
    ok = 1;
done:
    if (!ok && !cancelled)
        SayGit();
    git_tree_free(tree);
    git_index_free(index);
    git_signature_free(who);
    git_repository_free(repo);
    if (!ok) /* NO_REINIT: this .git is ours, so it can be removed again */
    {
        SHFILEOPSTRUCTW op = {0};
        _snwprintf_s(dotGit, MAX_PATH + 6, _TRUNCATE, L"%s\\.git", g_folder);
        dotGit[wcslen(dotGit) + 1] = 0;
        op.wFunc = FO_DELETE;
        op.pFrom = dotGit;
        op.fFlags = FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
        SHFileOperationW(&op);
        /* take back only the files made just now */
        if (madeReadme)
            Remove(L"README.md");
        if (madeIgnore)
            Remove(L".gitignore");
        if (madeLicense)
            Remove(L"LICENSE");
    }
    return ok;
}

static DWORD WINAPI Worker(LPVOID unused)
{
    static wchar_t error[600];
    const wchar_t *reason = GitHub_CreateRepo(g_view, &g_cancel, g_repoName, g_about, g_isPrivate, g_url, sizeof(g_url));
    (void)unused;
    error[0] = 0;
    if (reason)
        wcsncpy_s(error, ARRAYSIZE(error), reason, _TRUNCATE);
    PostMessageW(g_view, WM_APP_CREATED, 0, (LPARAM)error);
    return 0;
}

/* quotes and control characters, for a JSON string */
static void JsonEscape(const char *in, char *out, int size)
{
    int n = 0;
    for (; *in && n < size - 3; in++)
    {
        if (*in == '"' || *in == '\\')
            out[n++] = '\\';
        out[n++] = (unsigned char)*in < 32 ? ' ' : *in;
    }
    out[n] = 0;
}

static void Go(void)
{
    wchar_t name[101], desc[351];
    char utf8[1100];
    HANDLE thread;
    int i;
    if (g_busy)
        return;
    g_status[0] = 0;
    GetWindowTextW(g_name, name, ARRAYSIZE(name));
    GetWindowTextW(g_desc, desc, ARRAYSIZE(desc));
    if (g_isOnline)
    {
        for (i = 0; name[i]; i++)
            if (!(name[i] < 128 && (iswalnum(name[i]) || wcschr(L"-_.", name[i]))))
                break;
        if (!name[0] || name[i] || !wcscmp(name, L".") || !wcscmp(name, L".."))
        {
            Say(L"名前には半角の英数字と - _ . だけが使えます。");
            return;
        }
    }
    WideCharToMultiByte(CP_UTF8, 0, name, -1, g_repoName, sizeof(g_repoName), NULL, NULL);
    utf8[0] = 0;
    WideCharToMultiByte(CP_UTF8, 0, desc, -1, utf8, sizeof(utf8), NULL, NULL);
    JsonEscape(utf8, g_about, sizeof(g_about));
    strcpy_s(g_summary, sizeof(g_summary), utf8);
    g_title[0] = 0;
    WideCharToMultiByte(CP_UTF8, 0, name, -1, g_title, sizeof(g_title), NULL, NULL);
    if (!g_existing)
    {
        if (!Prepare())
            return;
        g_existing = 1; /* a failed publish can be tried again from here */
        EnableWindow(g_readme, FALSE);
        EnableWindow(g_gitignore, FALSE);
        EnableWindow(g_license, FALSE);
        Git_Refresh(g_folder);
        if (!g_isOnline)
        {
            g_shown = 0;
            ShowWindow(g_view, SW_HIDE);
            GitPanel_Refresh();
            return;
        }
    }
    g_cancel = 0;
    Busy(1);
    Say(L"GitHub にリポジトリを作成しています…");
    thread = CreateThread(NULL, 0, Worker, NULL, 0, NULL);
    if (thread)
        CloseHandle(thread);
    else
        Busy(0);
}

/* the repository exists on GitHub now: make it origin and push */
static void Push(void)
{
    char path[MAX_PATH * 3];
    wchar_t root[MAX_PATH];
    git_repository *repo = NULL;
    git_remote *remote = NULL;
    int ok = WideCharToMultiByte(CP_UTF8, 0, g_folder, -1, path, sizeof(path), NULL, NULL) &&
             !git_repository_open_ext(&repo, path, 0, NULL) && !git_remote_create(&remote, repo, "origin", g_url);
    if (!ok)
        SayGit();
    git_remote_free(remote);
    git_repository_free(repo);
    wcscpy_s(root, MAX_PATH, g_folder);
    if (ok && Sync_Start(g_view, root, 1))
    {
        Say(L"プッシュしています…");
        return;
    }
    if (ok)
        Say(L"作成しました。別の処理が終わってから「プッシュ」を押してください。");
    Busy(0);
}

static void Hide(void)
{
    g_shown = 0;
    ShowWindow(g_view, SW_HIDE);
    SetFocus(GetAncestor(g_panel, GA_ROOT));
    GitPanel_Refresh();
}

static void Back(void)
{
    if (!g_busy)
        Hide();
    else
    {
        InterlockedExchange(&g_cancel, 1); /* gives up a login */
        Sync_Cancel();
    }
}

/* an edit control lower than its font cuts the text off, so measure it */
static int LineHeight(void)
{
    TEXTMETRICW tm;
    HDC dc = GetDC(g_view);
    HGDIOBJ old = SelectObject(dc, Ui_Font());
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    ReleaseDC(g_view, dc);
    return tm.tmHeight + 2;
}

void Publish_Layout(void)
{
    RECT r;
    int w, h;
    if (!g_view)
        return;
    GetClientRect(g_panel, &r);
    w = r.right;
    h = LineHeight();
    SetWindowPos(g_view, HWND_TOP, 0, 0, w, r.bottom, SWP_NOACTIVATE);
    MoveWindow(g_back, w - 66, 4, 58, 24, TRUE);
    MoveWindow(g_name, 16, 71 - h / 2, w - 32, h, TRUE); /* centred in 56..86 */
    MoveWindow(g_desc, 16, 131 - h / 2, w - 32, h, TRUE);
    MoveWindow(g_online, 8, 153, w - 16, 28, TRUE);
    MoveWindow(g_private, 12, CARD_Y + 2, w - 24, CARD_ROW - 4, TRUE);
    MoveWindow(g_readme, 12, CARD_Y + CARD_ROW + 2, w - 24, CARD_ROW - 4, TRUE);
    MoveWindow(g_gitignore, 12, CARD_Y + CARD_ROW * 2 + 2, w - 24, CARD_ROW - 4, TRUE);
    MoveWindow(g_license, 12, CARD_Y + CARD_ROW * 3 + 2, w - 24, CARD_ROW - 4, TRUE);
    MoveWindow(g_go, 8, CARD_Y + CARD_ROW * 4 + 12, w - 16, 32, TRUE);
}

static void Text(HDC dc, const wchar_t *s, int left, int top, int right, int bottom, COLORREF color, UINT flags)
{
    RECT r = {left, top, right, bottom};
    SetTextColor(dc, color);
    DrawTextW(dc, s, -1, &r, flags | DT_NOPREFIX);
}

static void Box(HDC dc, int left, int top, int right, int bottom, int radius, COLORREF fill, COLORREF border)
{
    RECT r = {left, top, right, bottom};
    Ui_Smooth(dc, &r, radius, fill, border, NULL, 0, 0);
}

/* a label on the left; on the right a switch or a drop-down */
static void DrawRow(HDC dc, const DRAWITEMSTRUCT *d, RECT r, const wchar_t *label)
{
    int off = d->itemState & ODS_DISABLED, mid = (r.top + r.bottom) / 2, right = r.right - 4;
    int isSwitch = d->CtlID == ID_PRIVATE || d->CtlID == ID_README;
    int on = d->CtlID == ID_PRIVATE ? !g_isPrivate : g_addReadme;
    int hot = !off && d->hwndItem == g_hot;
    COLORREF text = off ? RGB(110, 115, 128) : RGB(214, 217, 224);
    wchar_t value[64];

    if (hot)
        Box(dc, r.left, r.top, r.right, r.bottom, 6, RGB(31, 34, 41), RGB(31, 34, 41));
    Text(dc, label, 5, r.top, r.right, r.bottom, text, DT_VCENTER | DT_SINGLELINE);
    if (isSwitch)
    {
        int left = right - 36, knob = on ? right - 17 : left + 3;
        COLORREF track = off ? FIELD : on ? RGB(31, 111, 235)
                                          : RGB(70, 76, 92);
        COLORREF dot = off ? RGB(96, 102, 116) : RGB(245, 246, 248);
        Box(dc, left, mid - 10, right, mid + 10, 10, track, off ? EDGE : track);
        Box(dc, knob, mid - 7, knob + 14, mid + 7, 7, dot, dot);
        wcscpy_s(value, ARRAYSIZE(value),
                 d->CtlID == ID_PRIVATE ? on ? L"公開" : L"非公開" : on ? L"オン"
                                                                        : L"オフ");
        Text(dc, value, r.left, r.top, left - 8, r.bottom, text, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }
    else
    {
        SIZE size;
        RECT b;
        POINT arrow[3];
        int width;
        wcscpy_s(value, ARRAYSIZE(value),
                 d->CtlID == ID_IGNORE ? IGNORE_NAMES[g_ignoreKind] : LICENSE_NAMES[g_licenseKind]);
        GetTextExtentPoint32W(dc, value, (int)wcslen(value), &size);
        width = size.cx + 36;
        SetRect(&b, right - width, mid - 13, right, mid + 13);
        arrow[0].x = width - 19, arrow[0].y = 11;
        arrow[1].x = width - 15, arrow[1].y = 15;
        arrow[2].x = width - 11, arrow[2].y = 11;
        Ui_Smooth(dc, &b, 6, hot ? RGB(46, 50, 62) : FIELD, EDGE, arrow, 3, text);
        Text(dc, value, b.left + 10, b.top, b.right, b.bottom, text, DT_VCENTER | DT_SINGLELINE);
    }
}

/* drawn off screen and copied once, so nothing blinks */
static void DrawItem(const DRAWITEMSTRUCT *d)
{
    int w = d->rcItem.right - d->rcItem.left, h = d->rcItem.bottom - d->rcItem.top;
    RECT r = {0, 0, w, h};
    HDC dc = CreateCompatibleDC(d->hDC);
    HBITMAP bmp = CreateCompatibleBitmap(d->hDC, w, h);
    HGDIOBJ oldBmp = SelectObject(dc, bmp), oldFont = SelectObject(dc, Ui_Font());
    wchar_t label[64];
    int go = d->CtlID == ID_GO, off = d->itemState & ODS_DISABLED;
    int hot = !off && d->hwndItem == g_hot, down = d->itemState & ODS_SELECTED;
    int ring = g_keys && (d->itemState & ODS_FOCUS);

    GetWindowTextW(d->hwndItem, label, ARRAYSIZE(label));
    SetDCBrushColor(dc, BACK);
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    SetBkMode(dc, TRANSPARENT);
    if (d->CtlID == ID_PRIVATE || d->CtlID == ID_README || d->CtlID == ID_IGNORE || d->CtlID == ID_LICENSE)
        DrawRow(dc, d, r, label);
    else if (d->CtlID == ID_ONLINE)
    {
        POINT tick[3] = {{4, 8}, {7, 11}, {12, 5}};
        RECT b = {8, h / 2 - 8, 24, h / 2 + 8};
        COLORREF fill = g_isOnline ? RGB(31, 111, 235) : FIELD;
        Ui_Smooth(dc, &b, 4, fill, g_isOnline ? fill : hot ? ACCENT
                                                           : RGB(100, 108, 126),
                  tick,
                  g_isOnline ? 3 : 0, RAW_RGB(255, 255, 255));
        Text(dc, label, 32, 0, w, h, RGB(214, 217, 224), DT_VCENTER | DT_SINGLELINE);
    }
    else
    {
        COLORREF fill = go            ? off    ? RGB(30, 66, 112)
                                        : down ? RGB(2, 82, 172)
                                        : hot  ? RGB(31, 125, 238)
                                               : RGB(3, 102, 214)
                        : down || hot ? RGB(46, 50, 62)
                                      : FIELD;
        Box(dc, 0, 0, w, h, 6, fill, go ? fill : EDGE);
        Text(dc, label, 0, 0, w, h, off ? RGB(148, 166, 190) : RGB(240, 240, 240),
             DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    if (ring) /* a frame only, over what is drawn */
    {
        HPEN pen = CreatePen(PS_SOLID, 1, go ? RGB(160, 200, 255) : ACCENT);
        HGDIOBJ oldPen = SelectObject(dc, pen), oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
        RoundRect(dc, 0, 0, w, h, 12, 12);
        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
        DeleteObject(pen);
    }
    BitBlt(d->hDC, d->rcItem.left, d->rcItem.top, w, h, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
}

static LRESULT CALLBACK ButtonProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR unused)
{
    (void)id;
    (void)unused;
    if (msg == WM_ERASEBKGND) /* would flash a light color before it is drawn */
        return 1;
    if (msg == WM_LBUTTONDBLCLK) /* two quick clicks on a switch are two clicks */
        msg = WM_LBUTTONDOWN;
    if (msg == WM_LBUTTONDOWN)
        g_keys = 0;
    if (msg == WM_MOUSEMOVE && g_hot != hwnd)
    {
        TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&track);
        g_hot = hwnd;
        InvalidateRect(hwnd, NULL, FALSE);
    }
    if (msg == WM_MOUSELEAVE && g_hot == hwnd)
    {
        g_hot = NULL;
        InvalidateRect(hwnd, NULL, FALSE);
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

/* everything behind the controls, off screen for the same reason */
static void Paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC screen = BeginPaint(hwnd, &ps), dc;
    HBITMAP bmp;
    HGDIOBJ oldBmp, oldFont;
    RECT c;
    COLORREF grey = RGB(145, 149, 160);
    int i;
    GetClientRect(hwnd, &c);
    dc = CreateCompatibleDC(screen);
    bmp = CreateCompatibleBitmap(screen, c.right, c.bottom);
    oldBmp = SelectObject(dc, bmp);
    oldFont = SelectObject(dc, Ui_Font());
    SetDCBrushColor(dc, BACK);
    FillRect(dc, &c, (HBRUSH)GetStockObject(DC_BRUSH));
    SetBkMode(dc, TRANSPARENT);
    Text(dc, L"リポジトリを作成", 16, 0, c.right - 70, 32, RGB(230, 230, 230), DT_VCENTER | DT_SINGLELINE);
    Text(dc, L"リポジトリ名", 16, 34, c.right, 56, grey, DT_SINGLELINE);
    Text(dc, L"説明（任意）", 16, 94, c.right, 116, grey, DT_SINGLELINE);
    Box(dc, 8, 56, c.right - 8, 86, 6, FIELD, GetFocus() == g_name ? ACCENT : EDGE);
    Box(dc, 8, 116, c.right - 8, 146, 6, FIELD, GetFocus() == g_desc ? ACCENT : EDGE);
    Box(dc, 8, CARD_Y, c.right - 8, CARD_Y + CARD_ROW * 4, 8, BACK, EDGE);
    SetDCBrushColor(dc, RGB(46, 50, 62));
    for (i = 1; i < 4; i++)
    {
        RECT line = {9, CARD_Y + CARD_ROW * i, c.right - 9, CARD_Y + CARD_ROW * i + 1};
        FillRect(dc, &line, (HBRUSH)GetStockObject(DC_BRUSH));
    }
    Text(dc, g_status, 16, CARD_Y + CARD_ROW * 4 + 54, c.right - 10, c.bottom - 8, RGB(226, 192, 141),
         DT_WORDBREAK | DT_EDITCONTROL);
    BitBlt(screen, 0, 0, c.right, c.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
    EndPaint(hwnd, &ps);
}

/* the drop-down of a row; returns the chosen index */
static int Choose(HWND button, const wchar_t *const *names, int count, int current)
{
    HMENU menu = CreatePopupMenu();
    RECT r;
    int i, picked;
    for (i = 0; i < count; i++)
        AppendMenuW(menu, MF_STRING | (i == current ? MF_CHECKED : 0), i + 1, names[i]);
    GetWindowRect(button, &r);
    picked = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTALIGN | TPM_NONOTIFY, r.right, r.bottom, 0, g_view, NULL);
    DestroyMenu(menu);
    InvalidateRect(button, NULL, FALSE);
    return picked ? picked - 1 : current;
}

static LRESULT CALLBACK ViewProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_CTLCOLORBTN:
        SetDCBrushColor((HDC)wp, BACK);
        return (LRESULT)GetStockObject(DC_BRUSH);
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, RGB(230, 230, 230));
        SetBkColor((HDC)wp, FIELD);
        SetDCBrushColor((HDC)wp, FIELD);
        return (LRESULT)GetStockObject(DC_BRUSH);
    case WM_DRAWITEM:
        DrawItem((const DRAWITEMSTRUCT *)lp);
        return TRUE;
    case WM_COMMAND:
        if ((LOWORD(wp) == ID_NAME || LOWORD(wp) == ID_DESC) &&
            (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS))
        {
            InvalidateRect(hwnd, NULL, FALSE); /* the border */
            return 0;
        }
        if (HIWORD(wp) != BN_CLICKED)
            return 0;
        if (LOWORD(wp) == ID_BACK)
            Back();
        else if (LOWORD(wp) == ID_GO)
            Go();
        else if (!g_busy && !g_existing && LOWORD(wp) == ID_ONLINE)
        {
            g_isOnline = !g_isOnline;
            EnableWindow(g_private, g_isOnline);
            SetWindowTextW(g_go, g_isOnline ? L"作成してアップロード" : L"作成");
            InvalidateRect(g_private, NULL, FALSE);
            InvalidateRect(g_online, NULL, FALSE);
        }
        else if (!g_busy && LOWORD(wp) == ID_PRIVATE)
        {
            g_isPrivate = !g_isPrivate;
            InvalidateRect(g_private, NULL, FALSE);
        }
        else if (!g_busy && LOWORD(wp) == ID_README)
        {
            g_addReadme = !g_addReadme;
            InvalidateRect(g_readme, NULL, FALSE);
        }
        else if (!g_busy && LOWORD(wp) == ID_IGNORE)
            g_ignoreKind = Choose(g_gitignore, IGNORE_NAMES, ARRAYSIZE(IGNORE_NAMES), g_ignoreKind);
        else if (!g_busy && LOWORD(wp) == ID_LICENSE)
            g_licenseKind = Choose(g_license, LICENSE_NAMES, ARRAYSIZE(LICENSE_NAMES), g_licenseKind);
        return 0;
    case WM_APP_SYNCCODE:
        return GitHub_ShowCode(GetAncestor(hwnd, GA_ROOT), (const wchar_t *)lp);
    case WM_APP_CREATED:
        if (*(const wchar_t *)lp)
        {
            Say((const wchar_t *)lp);
            Busy(0);
        }
        else
            Push();
        return 0;
    case WM_APP_SYNCDONE:
        Busy(0);
        Git_Refresh(g_folder);
        if (*(const wchar_t *)lp) /* origin is set: "push" in the panel retries */
        {
            wchar_t text[600];
            _snwprintf_s(text, ARRAYSIZE(text), _TRUNCATE, L"%s\n\n「戻る」のあと「プッシュ」で再試行できます。",
                         (const wchar_t *)lp);
            Say(text);
            EnableWindow(g_go, FALSE);
        }
        else
            Hide();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static HWND Child(const wchar_t *type, const wchar_t *text, DWORD style, int id)
{
    HWND hwnd = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, g_view,
                                (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(hwnd, WM_SETFONT, (WPARAM)Ui_Font(), FALSE);
    if (!wcscmp(type, L"BUTTON"))
        SetWindowSubclass(hwnd, ButtonProc, 1, 0);
    return hwnd;
}

void Publish_Show(HWND panel, const wchar_t *folder, const wchar_t *root)
{
    wchar_t name[MAX_PATH], *slash, *p;
    g_panel = panel;
    if (!g_view)
    {
        WNDCLASSW wc = {0};
        wc.lpfnWndProc = ViewProc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.hbrBackground = CreateSolidBrush(BACK);
        wc.lpszClassName = L"PromPublish";
        RegisterClassW(&wc);
        g_view = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0,
                                 panel, NULL, wc.hInstance, NULL);
        g_back = Child(L"BUTTON", L"戻る", BS_OWNERDRAW, ID_BACK);
        g_name = Child(L"EDIT", L"", ES_AUTOHSCROLL, ID_NAME);
        g_desc = Child(L"EDIT", L"", ES_AUTOHSCROLL, ID_DESC);
        g_online = Child(L"BUTTON", L"GitHub にアップロードする", BS_OWNERDRAW, ID_ONLINE);
        g_private = Child(L"BUTTON", L"公開範囲", BS_OWNERDRAW, ID_PRIVATE);
        g_readme = Child(L"BUTTON", L"README を追加", BS_OWNERDRAW, ID_README);
        g_gitignore = Child(L"BUTTON", L".gitignore", BS_OWNERDRAW, ID_IGNORE);
        g_license = Child(L"BUTTON", L"ライセンス", BS_OWNERDRAW, ID_LICENSE);
        g_go = Child(L"BUTTON", L"", BS_OWNERDRAW, ID_GO);
        SendMessageW(g_name, EM_SETLIMITTEXT, 100, 0);
        SendMessageW(g_desc, EM_SETLIMITTEXT, 350, 0);
    }
    if (!g_busy)
    {
        wcsncpy_s(g_folder, MAX_PATH, root[0] ? root : folder, _TRUNCATE);
        if (wcslen(g_folder) > 3 && g_folder[wcslen(g_folder) - 1] == L'\\')
            g_folder[wcslen(g_folder) - 1] = 0;
        g_existing = root[0] != 0;
        g_isOnline = g_isPrivate = 1;
        g_addReadme = g_ignoreKind = g_licenseKind = 0;
        g_status[0] = 0;
        slash = wcsrchr(g_folder, L'\\');
        wcsncpy_s(name, MAX_PATH, slash ? slash + 1 : g_folder, _TRUNCATE);
        for (p = name; *p; p++)
            if (!(*p < 128 && (iswalnum(*p) || wcschr(L"-_.", *p))))
                *p = L'-';
        SetWindowTextW(g_name, name);
        SetWindowTextW(g_desc, L"");
        SetWindowTextW(g_go, g_existing ? L"GitHub にアップロード" : L"作成してアップロード");
        EnableWindow(g_private, TRUE);
        /* these go into the first commit; an existing repository has one */
        EnableWindow(g_readme, !g_existing);
        EnableWindow(g_gitignore, !g_existing);
        EnableWindow(g_license, !g_existing);
    }
    g_shown = 1;
    Publish_Layout();
    ShowWindow(g_view, SW_SHOW);
    InvalidateRect(g_view, NULL, TRUE);
    GitPanel_Refresh();
    SetFocus(g_name);
}

int Publish_Shown(void)
{
    return g_shown;
}

int Publish_Message(const MSG *msg)
{
    HWND order[8];
    int i, step;
    if (!g_shown || msg->message != WM_KEYDOWN || !IsChild(g_view, msg->hwnd))
        return 0;
    order[0] = g_name, order[1] = g_desc, order[2] = g_online, order[3] = g_private;
    order[4] = g_readme, order[5] = g_gitignore, order[6] = g_license, order[7] = g_go;
    if (msg->wParam == VK_ESCAPE)
        Back();
    else if (msg->wParam == VK_RETURN)
    {
        if (msg->hwnd == g_name || msg->hwnd == g_desc)
            Go();
        else
            SendMessageW(msg->hwnd, BM_CLICK, 0, 0);
    }
    else if (msg->wParam == VK_TAB)
    {
        g_keys = 1;
        step = GetKeyState(VK_SHIFT) < 0 ? 7 : 1;
        for (i = 0; i < 7 && order[i] != msg->hwnd; i++)
            ;
        do
            i = (i + step) % 8;
        while (!IsWindowEnabled(order[i]) && order[i] != msg->hwnd);
        SetFocus(order[i]);
        InvalidateRect(order[i], NULL, FALSE);
    }
    else if (msg->wParam == 'A' && GetKeyState(VK_CONTROL) < 0 && (msg->hwnd == g_name || msg->hwnd == g_desc))
        SendMessageW(msg->hwnd, EM_SETSEL, 0, -1);
    else
        return 0;
    return 1;
}