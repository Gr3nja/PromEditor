#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <git2.h>
#include "git.h"

#define CHANGES_MAX 20000

typedef struct
{
    wchar_t *path;
    int state;
} Change;

typedef struct
{
    wchar_t branch[128];
    wchar_t root[MAX_PATH];
    Change *changes; /* sorted by path */
    int count;
} Snapshot;

static HWND g_main;
static HANDLE g_wake;
static CRITICAL_SECTION g_lock;
static wchar_t g_request[MAX_PATH]; /* locked: the folder to read */
static Snapshot *g_ready;           /* locked: read but not taken over */
static Snapshot g_now;              /* main thread only */

static void Free(Snapshot *s)
{
    int i;
    for (i = 0; i < s->count; i++)
        free(s->changes[i].path);
    free(s->changes);
}

static int Compare(const void *a, const void *b)
{
    return _wcsicmp(((const Change *)a)->path, ((const Change *)b)->path);
}

static int Same(const Snapshot *a, const Snapshot *b)
{
    int i;
    if (a->count != b->count || wcscmp(a->branch, b->branch) || wcscmp(a->root, b->root))
        return 0;
    for (i = 0; i < a->count; i++)
        if (a->changes[i].state != b->changes[i].state || wcscmp(a->changes[i].path, b->changes[i].path))
            return 0;
    return 1;
}

/* HEAD as text; name stays empty if it cannot be read */
static void ReadHead(git_repository *repo, wchar_t *branch, int size)
{
    git_reference *head = NULL;
    const char *text = NULL;
    char id[8];

    /* HEAD itself, not the commit: a new repository has a branch but no commit */
    if (git_reference_lookup(&head, repo, "HEAD"))
        return;
    if (git_reference_type(head) == GIT_REFERENCE_SYMBOLIC)
    {
        text = git_reference_symbolic_target(head);
        if (text && !strncmp(text, "refs/heads/", 11))
            text += 11;
    }
    else
        text = git_oid_tostr(id, sizeof(id), git_reference_target(head));
    if (text && !MultiByteToWideChar(CP_UTF8, 0, text, -1, branch, size))
        branch[0] = 0;
    git_reference_free(head);
}

/* "root/name" from libgit2 as a Windows path */
static wchar_t *FullPath(const char *root, const char *name)
{
    char text[4096];
    wchar_t wide[4096], *p;
    size_t a = strlen(root), b = strlen(name);

    if (a + b >= sizeof(text))
        return NULL;
    memcpy(text, root, a);
    memcpy(text + a, name, b + 1);
    if (b && name[b - 1] == '/') /* a repository inside this one */
        text[a + b - 1] = 0;
    if (!MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, ARRAYSIZE(wide)))
        return NULL;
    for (p = wide; *p; p++)
        if (*p == L'/')
            *p = L'\\';
    return _wcsdup(wide);
}

static void ReadChanges(git_repository *repo, Snapshot *s)
{
    git_status_options options = GIT_STATUS_OPTIONS_INIT;
    git_status_list *list = NULL;
    const char *root = git_repository_workdir(repo);
    size_t i, n;

    /* the index is not written, so that git in a terminal is never locked out */
    options.flags = GIT_STATUS_OPT_INCLUDE_UNTRACKED | GIT_STATUS_OPT_RECURSE_UNTRACKED_DIRS;
    if (!root || git_status_list_new(&list, repo, &options))
        return;
    n = git_status_list_entrycount(list);
    if (n > CHANGES_MAX)
        n = CHANGES_MAX;
    s->changes = (Change *)malloc((n ? n : 1) * sizeof(Change));
    for (i = 0; s->changes && i < n; i++)
    {
        const git_status_entry *e = git_status_byindex(list, i);
        const git_diff_delta *d = e->index_to_workdir ? e->index_to_workdir : e->head_to_index;
        Change *c = &s->changes[s->count];
        if (!d || !(c->path = FullPath(root, d->new_file.path)))
            continue;
        if (e->status & (GIT_STATUS_WT_NEW | GIT_STATUS_INDEX_NEW))
            c->state = GIT_UNTRACKED;
        else if (e->status & (GIT_STATUS_WT_DELETED | GIT_STATUS_INDEX_DELETED))
            c->state = GIT_DELETED;
        else
            c->state = GIT_MODIFIED;
        s->count++;
    }
    if (s->count)
        qsort(s->changes, s->count, sizeof(Change), Compare);
    git_status_list_free(list);
}

static void Scan(const wchar_t *folder, Snapshot *s)
{
    char path[MAX_PATH * 3];
    git_repository *repo = NULL;

    memset(s, 0, sizeof(*s));
    if (!folder[0] || !WideCharToMultiByte(CP_UTF8, 0, folder, -1, path, sizeof(path), NULL, NULL) ||
        git_repository_open_ext(&repo, path, 0, NULL))
        return;
    ReadHead(repo, s->branch, ARRAYSIZE(s->branch));
    {
        wchar_t *root = git_repository_workdir(repo) ? FullPath(git_repository_workdir(repo), "") : NULL;
        if (root)
            wcsncpy_s(s->root, MAX_PATH, root, _TRUNCATE);
        free(root);
    }
    ReadChanges(repo, s);
    git_repository_free(repo);
}

static DWORD WINAPI Worker(LPVOID unused)
{
    static Snapshot sent; /* a copy of nothing but what was last handed over */
    (void)unused;
    for (;;)
    {
        wchar_t folder[MAX_PATH];
        Snapshot *s, *copy;
        DWORD start, took;
        int i;

        WaitForSingleObject(g_wake, INFINITE);
        EnterCriticalSection(&g_lock);
        wcscpy_s(folder, MAX_PATH, g_request);
        LeaveCriticalSection(&g_lock);

        start = GetTickCount();
        s = (Snapshot *)malloc(sizeof(Snapshot));
        if (!s)
            continue;
        Scan(folder, s);
        took = GetTickCount() - start;

        if (Same(s, &sent))
        {
            Free(s);
            free(s);
        }
        else
        {
            /* remember it: the snapshot itself now belongs to the main thread */
            Free(&sent);
            sent = *s;
            sent.changes = (Change *)malloc((s->count ? s->count : 1) * sizeof(Change));
            sent.count = 0;
            for (i = 0; sent.changes && i < s->count; i++)
            {
                sent.changes[i].state = s->changes[i].state;
                if (!(sent.changes[i].path = _wcsdup(s->changes[i].path)))
                    break;
                sent.count++;
            }
            EnterCriticalSection(&g_lock);
            copy = g_ready;
            g_ready = s;
            LeaveCriticalSection(&g_lock);
            if (copy) /* never taken over */
            {
                Free(copy);
                free(copy);
            }
            PostMessageW(g_main, WM_APP_GIT, 0, 0);
        }
        /* a large repository must not keep a processor busy */
        if (took > 200)
            Sleep(took < 2500 ? took * 4 : 10000);
    }
}

void Git_Init(HWND main)
{
    HANDLE thread;
    g_main = main;
    git_libgit2_init();
    InitializeCriticalSection(&g_lock);
    g_wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    thread = CreateThread(NULL, 0, Worker, NULL, 0, NULL);
    if (thread)
        CloseHandle(thread);
}

void Git_Refresh(const wchar_t *folder)
{
    if (!g_wake)
        return;
    EnterCriticalSection(&g_lock);
    wcscpy_s(g_request, MAX_PATH, folder);
    LeaveCriticalSection(&g_lock);
    SetEvent(g_wake);
}

int Git_Apply(void)
{
    Snapshot *s;
    EnterCriticalSection(&g_lock);
    s = g_ready;
    g_ready = NULL;
    LeaveCriticalSection(&g_lock);
    if (!s)
        return 0;
    Free(&g_now);
    g_now = *s;
    free(s);
    return 1;
}

const wchar_t *Git_Branch(void)
{
    return g_now.branch;
}

int Git_Count(void)
{
    return g_now.count;
}

const wchar_t *Git_Change(int i, int *state)
{
    *state = g_now.changes[i].state;
    return g_now.changes[i].path;
}

const wchar_t *Git_Root(void)
{
    return g_now.root;
}

int Git_State(const wchar_t *path)
{
    Change key, *found;
    if (!g_now.count || !path[0])
        return GIT_CLEAN;
    key.path = (wchar_t *)path;
    found = (Change *)bsearch(&key, g_now.changes, g_now.count, sizeof(Change), Compare);
    return found ? found->state : GIT_CLEAN;
}

int Git_FolderState(const wchar_t *path)
{
    size_t length = wcslen(path);
    wchar_t prefix[MAX_PATH + 1];
    int low = 0, high = g_now.count, state = GIT_CLEAN;

    if (!length || length >= MAX_PATH)
        return GIT_CLEAN;
    wcscpy_s(prefix, MAX_PATH + 1, path);
    if (prefix[length - 1] != L'\\')
        wcscpy_s(prefix + length++, 2, L"\\");
    while (low < high) /* the first path at or after "folder\" */
    {
        int middle = (low + high) / 2;
        if (_wcsnicmp(g_now.changes[middle].path, prefix, length) < 0)
            low = middle + 1;
        else
            high = middle;
    }
    /* any modified file wins over new ones */
    for (; low < g_now.count && !_wcsnicmp(g_now.changes[low].path, prefix, length); low++)
    {
        if (g_now.changes[low].state != GIT_UNTRACKED)
            return GIT_MODIFIED;
        state = GIT_UNTRACKED;
    }
    return state;
}

/* puts the files as they are on disk into the index, in memory */
static int AddPaths(git_index *index, const wchar_t *const *paths, int count)
{
    size_t root = wcslen(g_now.root);
    int i;
    for (i = 0; i < count; i++)
    {
        char name[MAX_PATH * 3], *p;
        DWORD attributes = GetFileAttributesW(paths[i]);
        if (_wcsnicmp(paths[i], g_now.root, root) ||
            !WideCharToMultiByte(CP_UTF8, 0, paths[i] + root, -1, name, sizeof(name), NULL, NULL))
            return -1;
        for (p = name; *p; p++)
            if (*p == '\\')
                *p = '/';
        if (attributes == INVALID_FILE_ATTRIBUTES ||
            ((attributes & FILE_ATTRIBUTE_DIRECTORY) && Git_State(paths[i]) == GIT_DELETED))
        {
            if (git_index_remove_bypath(index, name))
                return -1;
        }
        else if (git_index_add_bypath(index, name))
            return -1;
    }
    return 0;
}

int Git_Commit(const wchar_t *const *paths, int count, const wchar_t *message, wchar_t *error, int size)
{
    char path[MAX_PATH * 3], lock[MAX_PATH * 3], *text = NULL;
    const wchar_t *reason = NULL;
    git_repository *repo = NULL;
    git_index *index = NULL;
    git_signature *who = NULL;
    git_commit *parent = NULL;
    git_tree *tree = NULL, *head = NULL;
    git_oid id, treeId;
    int length, found, ok = 0;

    error[0] = 0;
    if (!WideCharToMultiByte(CP_UTF8, 0, g_now.root, -1, path, sizeof(path), NULL, NULL) ||
        git_repository_open_ext(&repo, path, 0, NULL) || git_repository_index(&index, repo) ||
        git_index_read(index, 1))
        goto done;
    if (git_repository_state(repo) != GIT_REPOSITORY_STATE_NONE || git_index_has_conflicts(index))
    {
        reason = L"マージやリベースの途中、または競合があります。ターミナルで完了してください。";
        goto done;
    }
    /* checked first: a commit without its index update would look like a reversal */
    _snprintf_s(lock, sizeof(lock), _TRUNCATE, "%sindex.lock", git_repository_path(repo));
    {
        wchar_t wide[MAX_PATH * 2];
        if (MultiByteToWideChar(CP_UTF8, 0, lock, -1, wide, ARRAYSIZE(wide)) &&
            GetFileAttributesW(wide) != INVALID_FILE_ATTRIBUTES)
        {
            reason = L"別の git が実行中です（index.lock があります）。";
            goto done;
        }
    }
    if (git_signature_default(&who, repo))
    {
        reason = L"ユーザー名とメールアドレスが未設定です。\n\ngit config --global user.name \"名前\"\n"
                 L"git config --global user.email \"メール\"";
        goto done;
    }
    found = git_reference_name_to_id(&id, repo, "HEAD");
    if (found && found != GIT_ENOTFOUND && found != GIT_EUNBORNBRANCH)
        goto done;
    if (!found && (git_commit_lookup(&parent, repo, &id) || git_commit_tree(&head, parent)))
        goto done;

    /* the tree: the last commit plus the chosen files only */
    if ((head ? git_index_read_tree(index, head) : git_index_clear(index)) ||
        AddPaths(index, paths, count) || git_index_write_tree(&treeId, index))
        goto done;
    if (head ? git_oid_equal(&treeId, git_tree_id(head)) : !git_index_entrycount(index))
    {
        reason = L"コミットする変更がありません。";
        goto done;
    }
    length = WideCharToMultiByte(CP_UTF8, 0, message, -1, NULL, 0, NULL, NULL);
    text = (char *)malloc(length);
    if (!text || !WideCharToMultiByte(CP_UTF8, 0, message, -1, text, length, NULL, NULL) ||
        git_tree_lookup(&tree, repo, &treeId))
        goto done;
    {
        const git_commit *parents[1];
        parents[0] = parent;
        if (git_commit_create(&id, repo, "HEAD", who, who, "UTF-8", text, tree, parent ? 1 : 0, parents))
            goto done;
    }
    ok = 1;
    /* back to the real index, so that other staged changes survive */
    if (git_index_read(index, 1) || AddPaths(index, paths, count) || git_index_write(index))
        reason = L"コミットしましたが、インデックスを更新できませんでした。git status を確認してください。";

done:
    if (reason)
        wcsncpy_s(error, size, reason, _TRUNCATE);
    else if (!ok)
    {
        const git_error *e = git_error_last();
        if (!e || !e->message || !MultiByteToWideChar(CP_UTF8, 0, e->message, -1, error, size))
            wcsncpy_s(error, size, L"コミットできませんでした。", _TRUNCATE);
    }
    free(text);
    git_tree_free(tree);
    git_tree_free(head);
    git_commit_free(parent);
    git_signature_free(who);
    git_index_free(index);
    git_repository_free(repo);
    return ok && !reason;
}

