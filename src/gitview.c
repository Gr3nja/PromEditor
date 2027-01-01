/* drop-downs, branches, history and discarding, all inside the Git panel */
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <git2.h>
#include "gitview.h"
#include "gitsync.h"
#include "gitpanel.h"
#include "repos.h"
#include "publish.h"
#include "diffview.h"
#include "dialog.h"
#include "git.h"
#include "ui.h"
#define THEME_AREA 1
#include "theme.h"

#define BACK RGB(18, 20, 24)
#define HEAD 30
#define ROWS 1000
#define WM_APP_DROP (WM_APP + 1)
#define PANEL RGB(24, 26, 31) /* the Git panel's background */

enum { REPOS, BRANCHES, BRANCH, NEWBRANCH, HISTORY, COMMIT, CHANGE };
enum { A_NONE, A_RECENT, A_OPEN, A_CLONE, A_NEW, A_PICK, A_SWITCH, A_MERGE, A_DELETE, A_COMMIT, A_FILE, A_DIFF, A_DISCARD, A_ALL, A_PUBLISH };

typedef struct
{
    wchar_t text[300], sub[200];
    int action, checked, state; /* state: a recent index, a remote flag or a file state */
    char ref[512];              /* a branch, commit id or file in a commit */
    COLORREF color;
} Row;

static HWND g_view, g_list, g_edit, g_panel;
static Row *g_rows;
static int g_count, g_mode, g_top, g_state, g_histTop;
static wchar_t g_root[MAX_PATH], g_path[MAX_PATH], g_title[128];
static char g_branch[512], g_commit[64];
static int g_remote;

static int Full(void) { return g_mode == HISTORY || g_mode == COMMIT; }
static void Wide(const char *s, wchar_t *out, int size)
{
    out[0] = 0;
    if (s && !MultiByteToWideChar(CP_UTF8, 0, s, -1, out, size))
        out[size - 1] = 0;
}

static Row *Add(const wchar_t *text, int action)
{
    Row *r;
    if (g_count >= ROWS)
        return &g_rows[ROWS - 1];
    r = &g_rows[g_count++];
    memset(r, 0, sizeof(*r));
    wcsncpy_s(r->text, ARRAYSIZE(r->text), text, _TRUNCATE);
    r->action = action;
    r->color = RGB(230, 230, 230);
    return r;
}

int GitView_Close(void)
{
    if (!g_view || !(GetWindowLongW(g_view, GWL_STYLE) & WS_VISIBLE))
        return 0;
    if (IsChild(g_view, GetFocus()))
        SetFocus(GetParent(g_panel));
    ShowWindow(g_view, SW_HIDE);
    InvalidateRect(g_panel, NULL, FALSE);
    return 1;
}

void GitView_Layout(void)
{
    RECT c;
    int h, row = g_mode == HISTORY ? 42 : 28, head, edge;
    if (!g_view)
        return;
    GetClientRect(g_panel, &c);
    head = Full() ? HEAD : g_mode == NEWBRANCH ? 26 : 0;
    h = g_mode == NEWBRANCH ? 60 : g_count * row + 2;
    if (Full() || h > c.bottom - g_top - 8)
        h = Full() ? c.bottom : c.bottom - g_top - 8;
    SetWindowPos(g_view, HWND_TOP, Full() ? 0 : 8, Full() ? 0 : g_top, Full() ? c.right : c.right - 16, h, SWP_NOACTIVATE);
    GetClientRect(g_view, &c);
    edge = !Full(); /* only a drop-down has a border */
    MoveWindow(g_list, edge, head + edge, c.right - 2 * edge, c.bottom - head - 2 * edge, TRUE);
    MoveWindow(g_edit, 10, 32, c.right - 20, 20, TRUE);
    InvalidateRect(g_view, NULL, TRUE);
}

static void Show(int mode)
{
    int i;
    g_mode = mode;
    SendMessageW(g_list, LB_SETITEMHEIGHT, 0, mode == HISTORY ? 42 : 28);
    SendMessageW(g_list, LB_RESETCONTENT, 0, 0);
    for (i = 0; i < g_count; i++)
        SendMessageW(g_list, LB_ADDSTRING, 0, i);
    ShowWindow(g_list, mode == NEWBRANCH ? SW_HIDE : SW_SHOW);
    ShowWindow(g_edit, mode == NEWBRANCH ? SW_SHOW : SW_HIDE);
    GitView_Layout();
    ShowWindow(g_view, SW_SHOW);
    SetFocus(mode == NEWBRANCH ? g_edit : g_list);
}

/* ---- git ---- */

static git_repository *Open(void)
{
    char path[MAX_PATH * 3];
    git_repository *repo = NULL;
    if (!WideCharToMultiByte(CP_UTF8, 0, g_root, -1, path, sizeof(path), NULL, NULL) ||
        git_repository_open_ext(&repo, path, 0, NULL))
        return NULL;
    return repo;
}

static void Report(const wchar_t *reason)
{
    wchar_t text[512];
    const git_error *e = git_error_last();
    if (!reason)
    {
        Wide(e && e->message ? e->message : "Git の操作に失敗しました。", text, ARRAYSIZE(text));
        reason = text;
    }
    Dialog_Box(GetAncestor(g_panel, GA_ROOT), reason, L"Git", MB_OK | MB_ICONERROR);
}

static int Ask(const wchar_t *text)
{
    return Dialog_Box(GetAncestor(g_panel, GA_ROOT), text, L"Git", MB_OKCANCEL | MB_DEFBUTTON2 | MB_ICONWARNING) == IDOK;
}

/* files changed on disk: the main window rereads them as when it is activated */
static void Changed(void)
{
    SendMessageW(GetAncestor(g_panel, GA_ROOT), WM_ACTIVATE, WA_ACTIVE, 0);
    Git_Refresh(g_root);
}

/* never overwrites local edits */
static int Switch(git_repository *repo, const char *name)
{
    git_reference *ref = NULL;
    git_object *target = NULL;
    git_checkout_options options = GIT_CHECKOUT_OPTIONS_INIT;
    int result;
    options.checkout_strategy = GIT_CHECKOUT_SAFE;
    if (!(result = git_branch_lookup(&ref, repo, name, GIT_BRANCH_LOCAL)) &&
        !(result = git_reference_peel(&target, ref, GIT_OBJECT_COMMIT)) &&
        !(result = git_checkout_tree(repo, target, &options)))
        result = git_repository_set_head(repo, git_reference_name(ref));
    git_object_free(target);
    git_reference_free(ref);
    return result;
}

static void BranchAction(int action)
{
    git_repository *repo = Open();
    git_reference *ref = NULL, *head = NULL, *local = NULL;
    git_object *tip = NULL;
    const wchar_t *reason = NULL;
    wchar_t name[256], text[512];
    int result = -1;

    GitView_Close();
    Wide(g_branch, name, ARRAYSIZE(name));
    if (!repo || git_branch_lookup(&ref, repo, g_branch, g_remote ? GIT_BRANCH_REMOTE : GIT_BRANCH_LOCAL) ||
        git_reference_peel(&tip, ref, GIT_OBJECT_COMMIT))
        goto done;
    if (git_repository_state(repo) != GIT_REPOSITORY_STATE_NONE)
    {
        reason = L"マージやリベースの途中です。先にターミナルで完了してください。";
        goto done;
    }
    if (action == A_SWITCH && g_remote)
    {
        const char *shortName = strchr(g_branch, '/');
        shortName = shortName ? shortName + 1 : g_branch;
        if (git_branch_lookup(&local, repo, shortName, GIT_BRANCH_LOCAL))
        {
            if (git_branch_create(&local, repo, shortName, (git_commit *)tip, 0))
                goto done;
            git_branch_set_upstream(local, g_branch);
        }
        result = Switch(repo, shortName);
    }
    else if (action == A_SWITCH)
        result = Switch(repo, g_branch);
    else if (action == A_MERGE)
    {
        swprintf_s(text, ARRAYSIZE(text), L"「%s」を現在のブランチにマージしますか？", name);
        result = 0;
        if (Ask(text) && !(result = git_repository_head(&head, repo)))
            result = Sync_Merge(repo, head, git_object_id(tip), "Merge branch\n", &reason);
    }
    else
    {
        git_oid id;
        int merged = !git_reference_name_to_id(&id, repo, "HEAD") &&
                     (git_oid_equal(&id, git_object_id(tip)) || git_graph_descendant_of(repo, &id, git_object_id(tip)) == 1);
        swprintf_s(text, ARRAYSIZE(text), L"ブランチ「%s」を削除しますか？%s", name,
                   merged ? L"" : L"\n\nマージされていないコミットは失われる可能性があります。");
        result = Ask(text) ? git_branch_delete(ref) : 0;
    }
done:
    if (result)
        Report(result == GIT_ECONFLICT ? L"未コミットの変更が上書きされるため、実行できません。先にコミットするか破棄してください。" : reason);
    git_object_free(tip);
    git_reference_free(local);
    git_reference_free(head);
    git_reference_free(ref);
    git_repository_free(repo);
    Changed();
}

static void CreateBranch(void)
{
    wchar_t wide[200];
    char name[600];
    git_repository *repo;
    git_reference *ref = NULL;
    git_object *head = NULL;
    GetWindowTextW(g_edit, wide, ARRAYSIZE(wide));
    if (!wide[0] || !WideCharToMultiByte(CP_UTF8, 0, wide, -1, name, sizeof(name), NULL, NULL))
        return;
    GitView_Close();
    repo = Open();
    /* the new branch starts at HEAD, so the files stay as they are */
    if (!repo || git_revparse_single(&head, repo, "HEAD") || git_branch_create(&ref, repo, name, (git_commit *)head, 0) ||
        git_repository_set_head(repo, git_reference_name(ref)))
        Report(NULL);
    git_object_free(head);
    git_reference_free(ref);
    git_repository_free(repo);
    Changed();
}

/* a new file goes to the recycle bin; others return to the last commit */
static int DiscardOne(git_repository *repo, git_object *head, const wchar_t *path, int state)
{
    char name[MAX_PATH * 3], *p, *list[1];
    git_strarray paths;
    git_checkout_options options = GIT_CHECKOUT_OPTIONS_INIT;
    size_t root = wcslen(g_root);
    if (_wcsnicmp(path, g_root, root) || !WideCharToMultiByte(CP_UTF8, 0, path + root, -1, name, sizeof(name), NULL, NULL))
        return -1;
    for (p = name; *p; p++)
        if (*p == '\\')
            *p = '/';
    list[0] = name;
    paths.strings = list;
    paths.count = 1;
    if (git_reset_default(repo, head, &paths))
        return -1;
    if (state == GIT_UNTRACKED)
    {
        wchar_t from[MAX_PATH + 1] = {0};
        SHFILEOPSTRUCTW op = {0};
        DWORD a = GetFileAttributesW(path);
        if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_DIRECTORY))
            return -1;
        wcsncpy_s(from, MAX_PATH, path, _TRUNCATE);
        op.wFunc = FO_DELETE;
        op.pFrom = from;
        op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT;
        return SHFileOperationW(&op) ? -1 : 0;
    }
    options.checkout_strategy = GIT_CHECKOUT_FORCE | GIT_CHECKOUT_DISABLE_PATHSPEC_MATCH;
    options.paths = paths;
    return git_checkout_head(repo, &options);
}

/* path NULL: every change */
void GitView_Discard(HWND panel, const wchar_t *root, const wchar_t *path, int state)
{
    git_repository *repo;
    git_object *head = NULL;
    wchar_t text[700], (*files)[MAX_PATH] = NULL;
    int *states = NULL, i, n = path ? 1 : Git_Count(), failed = 0;

    g_panel = panel;
    if (root != g_root)
        wcsncpy_s(g_root, MAX_PATH, root, _TRUNCATE);
    if (path)
        swprintf_s(text, ARRAYSIZE(text), L"%s\n\nこのファイルの変更を破棄しますか？\n%s", path + wcslen(root),
                   state == GIT_UNTRACKED ? L"新しいファイルはごみ箱へ移動します。" : L"この操作は元に戻せません。");
    else
        swprintf_s(text, ARRAYSIZE(text), L"%d件すべての変更を破棄しますか？\n\nこの操作は元に戻せません。新しいファイルはごみ箱へ移動します。", n);
    if (n <= 0 || !Ask(text))
        return;
    if (!path) /* copied: the list can change under a dialog */
    {
        n = Git_Count();
        files = malloc(n * sizeof(*files));
        states = malloc(n * sizeof(*states));
        for (i = 0; files && states && i < n; i++)
            wcsncpy_s(files[i], MAX_PATH, Git_Change(i, &states[i]), _TRUNCATE);
    }
    repo = Open();
    if (!repo || git_revparse_single(&head, repo, "HEAD") || git_repository_state(repo) != GIT_REPOSITORY_STATE_NONE ||
        (!path && (!files || !states)))
        failed = 1;
    else
        for (i = 0; i < n; i++)
            failed |= DiscardOne(repo, head, path ? path : files[i], path ? state : states[i]) != 0;
    git_object_free(head);
    git_repository_free(repo);
    free(files);
    free(states);
    if (failed)
        Report(L"破棄できなかったファイルがあります。");
    Changed();
}

/* ---- the lists ---- */

static void Ready(HWND panel, const wchar_t *root);

void GitView_Repos(HWND panel, int top, const wchar_t *root)
{
    int i, n;
    Ready(panel, root);
    g_top = top;
    n = Repos_Count();
    for (i = 0; i < n; i++)
    {
        Row *r = Add(Repos_Recent(i), A_RECENT);
        r->checked = !_wcsicmp(r->text, root);
        r->state = i;
    }
    Add(L"フォルダーを開く…", A_OPEN);
    Add(L"クローン…", A_CLONE);
    if (root[0]) /* offered while there is no origin yet */
    {
        git_repository *repo = Open();
        git_remote *remote = NULL;
        if (repo && git_remote_lookup(&remote, repo, "origin") == GIT_ENOTFOUND)
            Add(L"GitHub に公開…", A_PUBLISH);
        git_remote_free(remote);
        git_repository_free(repo);
    }
    Show(REPOS);
}

void GitView_Branches(HWND panel, int top, const wchar_t *root)
{
    git_repository *repo;
    git_branch_iterator *it = NULL;
    git_reference *ref;
    git_branch_t type;
    Ready(panel, root);
    g_top = top;
    Add(L"＋ 新しいブランチ…", A_NEW);
    repo = Open();
    if (repo && !git_branch_iterator_new(&it, repo, GIT_BRANCH_ALL))
        while (!git_branch_next(&ref, &type, it))
        {
            const char *name = NULL;
            /* origin/HEAD is only an alias */
            if (git_reference_type(ref) == GIT_REFERENCE_DIRECT && !git_branch_name(&name, ref))
            {
                wchar_t wide[300];
                Row *r;
                Wide(name, wide, ARRAYSIZE(wide));
                r = Add(wide, A_PICK);
                strncpy_s(r->ref, sizeof(r->ref), name, _TRUNCATE);
                r->state = type == GIT_BRANCH_REMOTE;
                r->checked = git_branch_is_head(ref) == 1;
                if (r->state)
                    r->color = RGB(145, 149, 160);
            }
            git_reference_free(ref);
        }
    git_branch_iterator_free(it);
    git_repository_free(repo);
    Show(BRANCHES);
}

void GitView_History(HWND panel, const wchar_t *root)
{
    git_repository *repo;
    git_revwalk *walk = NULL;
    git_oid id;
    Ready(panel, root);
    wcscpy_s(g_title, ARRAYSIZE(g_title), L"履歴");
    repo = Open();
    if (repo && !git_revwalk_new(&walk, repo) && !git_revwalk_push_head(walk))
    {
        git_revwalk_sorting(walk, GIT_SORT_TIME);
        while (g_count < 300 && !git_revwalk_next(&id, walk))
        {
            git_commit *c;
            wchar_t summary[300], who[100];
            struct tm tm;
            time_t when;
            Row *r;
            if (git_commit_lookup(&c, repo, &id))
                break;
            Wide(git_commit_summary(c), summary, ARRAYSIZE(summary));
            Wide(git_commit_author(c)->name, who, ARRAYSIZE(who));
            when = (time_t)git_commit_time(c);
            r = Add(summary, A_COMMIT);
            git_oid_tostr(r->ref, 41, &id);
            if (!localtime_s(&tm, &when))
                swprintf_s(r->sub, ARRAYSIZE(r->sub), L"%.7hs  %04d/%02d/%02d %02d:%02d  %s", r->ref, tm.tm_year + 1900,
                           tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, who);
            git_commit_free(c);
        }
    }
    git_revwalk_free(walk);
    git_repository_free(repo);
    if (!g_count)
        Add(L"コミットはまだありません", A_NONE);
    Show(HISTORY);
}

/* the changes of g_commit against its first parent */
static git_diff *CommitDiff(git_repository *repo)
{
    git_oid id;
    git_commit *c = NULL, *parent = NULL;
    git_tree *a = NULL, *b = NULL;
    git_diff *diff = NULL;
    if (!git_oid_fromstr(&id, g_commit) && !git_commit_lookup(&c, repo, &id) && !git_commit_tree(&b, c))
    {
        if (git_commit_parentcount(c) && !git_commit_parent(&parent, c, 0))
            git_commit_tree(&a, parent);
        git_diff_tree_to_tree(&diff, repo, a, b, NULL);
    }
    git_tree_free(a);
    git_tree_free(b);
    git_commit_free(parent);
    git_commit_free(c);
    return diff;
}

static void ShowCommit(void)
{
    git_repository *repo = Open();
    git_diff *diff = repo ? CommitDiff(repo) : NULL;
    size_t i, n = diff ? git_diff_num_deltas(diff) : 0;
    g_count = 0;
    swprintf_s(g_title, ARRAYSIZE(g_title), L"コミット %.7hs", g_commit);
    for (i = 0; i < n; i++)
    {
        const git_diff_delta *d = git_diff_get_delta(diff, i);
        wchar_t name[300];
        Row *r;
        Wide(d->new_file.path, name, ARRAYSIZE(name));
        r = Add(name, A_FILE);
        strncpy_s(r->ref, sizeof(r->ref), d->new_file.path, _TRUNCATE);
        r->color = Git_Color(d->status == GIT_DELTA_ADDED     ? GIT_UNTRACKED
                             : d->status == GIT_DELTA_DELETED ? GIT_DELETED
                                                              : GIT_MODIFIED);
    }
    git_diff_free(diff);
    git_repository_free(repo);
    Show(COMMIT);
}

/* over the editor, like the diff of a changed file */
static void OpenPatch(const char *file)
{
    wchar_t name[MAX_PATH], full[MAX_PATH], *p, *copy;
    Wide(file, name, MAX_PATH);
    for (p = name; *p; p++)
        if (*p == L'/')
            *p = L'\\';
    _snwprintf_s(full, MAX_PATH, _TRUNCATE, L"%s%s", g_root, name);
    copy = _wcsdup(full);
    DiffView_NextCommit(g_commit);
    if (copy && !PostMessageW(GetParent(g_panel), WM_APP_DIFF, 0, (LPARAM)copy))
        free(copy);
}

void GitView_File(HWND panel, int top, const wchar_t *root, const wchar_t *path, int state)
{
    Ready(panel, root);
    g_top = top;
    g_state = state;
    wcsncpy_s(g_path, MAX_PATH, path, _TRUNCATE);
    Add(L"差分を表示", A_DIFF);
    Add(L"この変更を破棄…", A_DISCARD);
    Add(L"すべての変更を破棄…", A_ALL);
    Show(CHANGE);
}

static void Choose(void)
{
    int i = (int)SendMessageW(g_list, LB_GETCURSEL, 0, 0), top = g_top;
    Row row;
    if (i < 0 || i >= g_count)
        return;
    row = g_rows[i];
    switch (row.action)
    {
    case A_RECENT:
    case A_OPEN:
    case A_CLONE:
        GitView_Close();
        Repos_Choose(g_panel, row.action == A_RECENT ? 100 + row.state : row.action == A_OPEN ? 1 : 2, g_root);
        break;
    case A_PUBLISH:
        GitView_Close();
        Publish_Show(g_panel, g_root, g_root);
        break;
    case A_NEW:
        SetWindowTextW(g_edit, L"");
        g_count = 0;
        Show(NEWBRANCH);
        break;
    case A_PICK:
        if (row.checked)
        {
            GitView_Close();
            break;
        }
        strcpy_s(g_branch, sizeof(g_branch), row.ref);
        g_remote = row.state;
        g_count = 0;
        Add(L"このブランチに切り替え", A_SWITCH);
        Add(L"現在のブランチにマージ", A_MERGE);
        if (!g_remote)
            Add(L"削除…", A_DELETE);
        g_top = top;
        Show(BRANCH);
        break;
    case A_SWITCH:
    case A_MERGE:
    case A_DELETE:
        BranchAction(row.action);
        break;
    case A_COMMIT:
        strncpy_s(g_commit, sizeof(g_commit), row.ref, _TRUNCATE);
        g_histTop = (int)SendMessageW(g_list, LB_GETTOPINDEX, 0, 0);
        ShowCommit();
        break;
    case A_FILE:
        OpenPatch(row.ref);
        break;
    case A_DIFF:
    {
        wchar_t *copy = _wcsdup(g_path);
        GitView_Close();
        if (copy && !PostMessageW(GetParent(g_panel), WM_APP_DIFF, 0, (LPARAM)copy))
            free(copy);
        break;
    }
    case A_DISCARD:
    case A_ALL:
        GitView_Close();
        GitView_Discard(g_panel, g_root, row.action == A_ALL ? NULL : g_path, g_state);
        break;
    }
}

static void Back(void)
{
    if (g_mode == COMMIT)
    {
        GitView_History(g_panel, g_root);
        SendMessageW(g_list, LB_SETTOPINDEX, g_histTop, 0);
    }
    else
        GitView_Close();
}

int GitView_Message(const MSG *msg)
{
    if (!g_view || msg->message != WM_KEYDOWN || !IsChild(g_view, msg->hwnd))
        return 0;
    if (msg->wParam == VK_ESCAPE)
        Back();
    else if (msg->wParam != VK_RETURN)
        return 0;
    else if (g_mode == NEWBRANCH)
        CreateBranch();
    else
        Choose();
    return 1;
}

static LRESULT CALLBACK ChildProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR unused)
{
    (void)id;
    (void)unused;
    if (hwnd == g_list && msg == WM_MOUSEMOVE)
    {
        DWORD at = (DWORD)SendMessageW(hwnd, LB_ITEMFROMPOINT, 0, lp);
        if (!HIWORD(at) && SendMessageW(hwnd, LB_GETCURSEL, 0, 0) != LOWORD(at))
            SendMessageW(hwnd, LB_SETCURSEL, LOWORD(at), 0);
    }
    if (hwnd == g_list && msg == WM_LBUTTONUP)
    {
        DWORD at = (DWORD)SendMessageW(hwnd, LB_ITEMFROMPOINT, 0, lp);
        DefSubclassProc(hwnd, msg, wp, lp);
        if (!HIWORD(at))
            Choose();
        return 0;
    }
    /* a drop-down closes when the keyboard goes elsewhere */
    if (msg == WM_KILLFOCUS && !Full() && (HWND)wp != g_list && (HWND)wp != g_edit)
        PostMessageW(g_view, WM_APP_DROP, 0, 0);
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static void Draw(const DRAWITEMSTRUCT *d)
{
    Row *r;
    RECT a = d->rcItem, t = d->rcItem;
    int two = g_mode == HISTORY;
    if (d->itemID >= (UINT)g_count)
        return;
    r = &g_rows[d->itemID];
    SetDCBrushColor(d->hDC, Full() ? PANEL : BACK);
    FillRect(d->hDC, &a, (HBRUSH)GetStockObject(DC_BRUSH));
    if (d->itemState & ODS_SELECTED) /* as the panel's rows */
    {
        SetDCBrushColor(d->hDC, Full() ? RGB(42, 46, 55) : RGB(56, 62, 76));
        SetDCPenColor(d->hDC, Full() ? RGB(42, 46, 55) : RGB(56, 62, 76));
        SelectObject(d->hDC, GetStockObject(DC_BRUSH));
        SelectObject(d->hDC, GetStockObject(DC_PEN));
        RoundRect(d->hDC, a.left + 4, a.top, a.right - 8, a.bottom, 8, 8);
    }
    SetBkMode(d->hDC, TRANSPARENT);
    SelectObject(d->hDC, Ui_Font());
    SetTextColor(d->hDC, r->color);
    t.left += Full() ? 14 : 26;
    t.right -= 10;
    if (two)
        t.bottom = t.top + 22;
    DrawTextW(d->hDC, r->text, -1, &t,
              DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX |
                  (g_mode == REPOS || g_mode == COMMIT ? DT_PATH_ELLIPSIS : DT_END_ELLIPSIS));
    if (two)
    {
        t.top = t.bottom - 2;
        t.bottom = a.bottom;
        SetTextColor(d->hDC, RGB(125, 130, 144));
        DrawTextW(d->hDC, r->sub, -1, &t, DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    if (r->checked)
    {
        a.left += 8;
        SetTextColor(d->hDC, RGB(56, 139, 253));
        DrawTextW(d->hDC, L"✓", -1, &a, DT_VCENTER | DT_SINGLELINE);
    }
}

static LRESULT CALLBACK ViewProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT c, t;
        GetClientRect(hwnd, &c);
        SetDCBrushColor(dc, Full() ? PANEL : BACK);
        FillRect(dc, &c, (HBRUSH)GetStockObject(DC_BRUSH));
        if (!Full())
        {
            SetDCBrushColor(dc, RGB(82, 90, 106));
            FrameRect(dc, &c, (HBRUSH)GetStockObject(DC_BRUSH));
        }
        SelectObject(dc, Ui_Font());
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(204, 204, 204));
        SetRect(&t, 14, 0, c.right - 72, HEAD);
        if (Full())
        {
            DrawTextW(dc, g_title, -1, &t, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_PATH_ELLIPSIS);
            /* the same button as pull and push */
            SelectObject(dc, GetStockObject(DC_BRUSH));
            SelectObject(dc, GetStockObject(DC_PEN));
            SetDCBrushColor(dc, BACK);
            SetDCPenColor(dc, RGB(82, 90, 106));
            RoundRect(dc, c.right - 66, 4, c.right - 8, HEAD - 3, 8, 8);
            SetRect(&t, c.right - 66, 4, c.right - 8, HEAD - 3);
            DrawTextW(dc, L"戻る", -1, &t, DT_VCENTER | DT_SINGLELINE | DT_CENTER);
        }
        else if (g_mode == NEWBRANCH)
            DrawTextW(dc, L"新しいブランチ名（Enterで作成）", -1, &t, DT_VCENTER | DT_SINGLELINE);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_LBUTTONUP:
        if (Full() && GET_Y_LPARAM(lp) < HEAD)
        {
            RECT c;
            GetClientRect(hwnd, &c);
            if (GET_X_LPARAM(lp) > c.right - 70)
                Back();
        }
        return 0;
    case WM_MEASUREITEM:
        ((MEASUREITEMSTRUCT *)lp)->itemHeight = 28;
        return TRUE;
    case WM_DRAWITEM:
        Draw((const DRAWITEMSTRUCT *)lp);
        return TRUE;
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, RGB(230, 230, 230));
        SetBkColor((HDC)wp, Full() ? PANEL : BACK);
        SetDCBrushColor((HDC)wp, Full() ? PANEL : BACK);
        return (LRESULT)GetStockObject(DC_BRUSH);
    case WM_APP_DROP:
        if (!Full() && !IsChild(hwnd, GetFocus()))
            GitView_Close();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* creates the view on first use and empties the list */
static void Ready(HWND panel, const wchar_t *root)
{
    g_panel = panel;
    if (root != g_root)
        wcsncpy_s(g_root, MAX_PATH, root, _TRUNCATE);
    g_count = 0;
    if (g_view)
        return;
    {
        WNDCLASSW wc = {0};
        HINSTANCE inst = GetModuleHandleW(NULL);
        wc.lpfnWndProc = ViewProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.lpszClassName = L"PromGitView";
        RegisterClassW(&wc);
        g_rows = (Row *)calloc(ROWS, sizeof(Row));
        g_view = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0,
                                 panel, NULL, inst, NULL);
        g_list = CreateWindowExW(0, L"LISTBOX", L"", WS_CHILD | LBS_OWNERDRAWFIXED |
                                 LBS_NOINTEGRALHEIGHT, 0, 0, 0, 0, g_view, NULL, inst, NULL);
        g_edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_BORDER | ES_AUTOHSCROLL, 0, 0, 0, 0, g_view, NULL,
                                 inst, NULL);
        SendMessageW(g_edit, WM_SETFONT, (WPARAM)Ui_Font(), FALSE);
        SetWindowSubclass(g_list, ChildProc, 1, 0);
        SetWindowSubclass(g_edit, ChildProc, 1, 0);
        Ui_ThinList(g_list);
    }
}
