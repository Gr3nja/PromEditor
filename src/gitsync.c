/* pull and push with libgit2, on a thread of their own */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <git2.h>
#include "gitsync.h"
#include "github.h"

static HWND g_notify;
static wchar_t g_root[MAX_PATH];
static int g_push;
static volatile LONG g_busy, g_cancel;

typedef struct
{
    int tried, needLogin;
    char rejected[256]; /* why the server refused the push */
} Auth;

/* the token goes to https://github.com and nowhere else */
static int IsGitHub(const char *url)
{
    const char *host, *slash, *at;
    if (_strnicmp(url, "https://", 8))
        return 0;
    host = url + 8;
    slash = strchr(host, '/');
    at = strchr(host, '@');
    if (at && slash && at < slash)
        host = at + 1;
    return !_strnicmp(host, "github.com/", 11);
}

static int Credentials(git_credential **out, const char *url, const char *user, unsigned int types, void *data)
{
    Auth *auth = (Auth *)data;
    char token[256];
    (void)user;
    if (!IsGitHub(url) || !(types & GIT_CREDENTIAL_USERPASS_PLAINTEXT))
        return GIT_EAUTH;
    if (auth->tried++ || !GitHub_Token(token, sizeof(token)))
    {
        auth->needLogin = 1;
        return GIT_EAUTH;
    }
    return git_credential_userpass_plaintext_new(out, "x-access-token", token);
}

static void Progress(unsigned current, unsigned total)
{
    static int last;
    int percent = total ? (int)((unsigned long long)current * 100 / total) : 0;
    if (percent != last)
        PostMessageW(g_notify, WM_APP_SYNCPROG, (WPARAM)(last = percent), 0);
}

static int Fetched(const git_indexer_progress *stats, void *data)
{
    (void)data;
    Progress(stats->received_objects + stats->indexed_objects, stats->total_objects * 2);
    return 0;
}

static int Pushed(unsigned int current, unsigned int total, size_t bytes, void *data)
{
    (void)bytes;
    (void)data;
    Progress(current, total);
    return 0;
}

static int Rejected(const char *ref, const char *status, void *data)
{
    Auth *auth = (Auth *)data;
    if (status)
        _snprintf_s(auth->rejected, sizeof(auth->rejected), _TRUNCATE, "%s: %s", ref, status);
    return 0;
}

/* moves the files and the branch to what was fetched */
int Sync_Merge(git_repository *repo, git_reference *branch, const git_oid *theirs, const char *message,
               const wchar_t **reason)
{
    git_annotated_commit *their = NULL;
    git_commit *mine = NULL, *other = NULL;
    git_index *merged = NULL;
    git_tree *tree = NULL;
    git_signature *who = NULL;
    git_reference *moved = NULL;
    git_checkout_options checkout = GIT_CHECKOUT_OPTIONS_INIT;
    git_merge_analysis_t analysis;
    git_merge_preference_t preference;
    git_oid treeId, id;
    int result;

    checkout.checkout_strategy = GIT_CHECKOUT_SAFE; /* never overwrites local edits */
    if ((result = git_annotated_commit_lookup(&their, repo, theirs)) != 0 ||
        (result = git_merge_analysis(&analysis, &preference, repo, (const git_annotated_commit **)&their, 1)) != 0 ||
        (analysis & GIT_MERGE_ANALYSIS_UP_TO_DATE))
        goto done;
    if ((result = git_commit_lookup(&other, repo, theirs)) != 0)
        goto done;
    if (analysis & GIT_MERGE_ANALYSIS_FASTFORWARD)
    {
        if ((result = git_checkout_tree(repo, (const git_object *)other, &checkout)) == 0)
            result = git_reference_set_target(&moved, branch, theirs, "pull: fast-forward");
        goto done;
    }
    /* both sides have new commits: merged in memory first */
    if ((result = git_commit_lookup(&mine, repo, git_reference_target(branch))) != 0 ||
        (result = git_merge_commits(&merged, repo, mine, other, NULL)) != 0)
        goto done;
    if (git_index_has_conflicts(merged))
    {
        *reason = L"競合するためマージしませんでした。ファイルは変更していません。ターミナルで git pull して解決してください。";
        result = -1;
        goto done;
    }
    if ((result = git_index_write_tree_to(&treeId, merged, repo)) != 0 ||
        (result = git_tree_lookup(&tree, repo, &treeId)) != 0)
        goto done;
    if ((result = git_signature_default(&who, repo)) != 0)
    {
        *reason = L"git の user.name と user.email を設定してください。";
        goto done;
    }
    if ((result = git_checkout_tree(repo, (const git_object *)tree, &checkout)) == 0)
    {
        const git_commit *parents[2];
        parents[0] = mine;
        parents[1] = other;
        result = git_commit_create(&id, repo, "HEAD", who, who, "UTF-8", message,
                                   tree, 2, parents);
    }
done:
    if (result == GIT_ECONFLICT)
        *reason = L"未コミットの変更が上書きされるため、プルできません。先にコミットしてください。";
    git_reference_free(moved);
    git_signature_free(who);
    git_tree_free(tree);
    git_index_free(merged);
    git_commit_free(other);
    git_commit_free(mine);
    git_annotated_commit_free(their);
    return result;
}

static int Sync(git_repository *repo, Auth *auth, const wchar_t **reason)
{
    git_reference *branch = NULL, *upstream = NULL;
    git_remote *remote = NULL;
    git_buf name = {0}, merge = {0};
    const char *local, *shortName, *target;
    char spec[1024], tracking[512];
    git_oid theirs;
    int result = -1;

    if (git_repository_head_detached(repo) == 1 || git_repository_head(&branch, repo))
    {
        *reason = L"ブランチ上にいないか、まだコミットがありません。";
        goto done;
    }
    if (git_repository_state(repo) != GIT_REPOSITORY_STATE_NONE)
    {
        *reason = L"マージやリベースの途中です。ターミナルで完了してください。";
        goto done;
    }
    local = git_reference_name(branch); /* refs/heads/... */
    shortName = git_reference_shorthand(branch);
    if (git_branch_upstream_remote(&name, repo, local))
        name.ptr = NULL;
    if (git_remote_lookup(&remote, repo, name.ptr ? name.ptr : "origin"))
    {
        *reason = L"リモートがありません。git remote add origin <URL> で追加してください。";
        goto done;
    }
    if (git_remote_url(remote) && _strnicmp(git_remote_url(remote), "https://", 8) &&
        (strstr(git_remote_url(remote), "git@") || !_strnicmp(git_remote_url(remote), "ssh:", 4)))
    {
        *reason = L"SSH のリモートには対応していません。URL を https:// に変更してください。";
        goto done;
    }
    target = git_branch_upstream_merge(&merge, repo, local) ? local : merge.ptr;

    if (g_push)
    {
        git_push_options options = GIT_PUSH_OPTIONS_INIT;
        char *list[1];
        git_strarray specs;
        options.callbacks.credentials = Credentials;
        options.callbacks.push_update_reference = Rejected;
        options.callbacks.push_transfer_progress = Pushed;
        options.callbacks.payload = auth;
        _snprintf_s(spec, sizeof(spec), _TRUNCATE, "%s:%s", local, target);
        list[0] = spec;
        specs.strings = list;
        specs.count = 1;
        result = git_remote_push(remote, &specs, &options);
        if (result == GIT_ENONFASTFORWARD || strstr(auth->rejected, "fast-forward"))
        {
            *reason = L"リモートに新しいコミットがあります。先にプルしてください。";
            result = -1;
        }
        else if (!result && auth->rejected[0])
        {
            static wchar_t text[300];
            wcscpy_s(text, ARRAYSIZE(text), L"プッシュが拒否されました。\n");
            MultiByteToWideChar(CP_UTF8, 0, auth->rejected, -1, text + wcslen(text), 270);
            *reason = text;
            result = -1;
        }
        else if (!result && git_branch_upstream(&upstream, branch))
        {
            _snprintf_s(tracking, sizeof(tracking), _TRUNCATE, "%s/%s", git_remote_name(remote), shortName);
            git_branch_set_upstream(branch, tracking); /* the first push */
        }
    }
    else
    {
        git_fetch_options options = GIT_FETCH_OPTIONS_INIT;
        options.callbacks.credentials = Credentials;
        options.callbacks.transfer_progress = Fetched;
        options.callbacks.payload = auth;
        if ((result = git_remote_fetch(remote, NULL, &options, "pull")) != 0)
            goto done;
        _snprintf_s(tracking, sizeof(tracking), _TRUNCATE, "refs/remotes/%s/%s", git_remote_name(remote),
                    !strncmp(target, "refs/heads/", 11) ? target + 11 : shortName);
        if (git_reference_name_to_id(&theirs, repo, tracking))
        {
            *reason = L"リモートに同じブランチがありません。";
            result = -1;
        }
        else
            result = Sync_Merge(repo, branch, &theirs, "Merge remote changes\n", reason);
    }
done:
    git_buf_dispose(&merge);
    git_buf_dispose(&name);
    git_remote_free(remote);
    git_reference_free(upstream);
    git_reference_free(branch);
    return result;
}

static DWORD WINAPI Worker(LPVOID unused)
{
    static wchar_t message[1024];
    char path[MAX_PATH * 3];
    int attempt;
    (void)unused;

    message[0] = 0;
    for (attempt = 0; attempt < 2; attempt++)
    {
        git_repository *repo = NULL;
        Auth auth = {0};
        const wchar_t *reason = NULL;
        int result = -1;

        if (WideCharToMultiByte(CP_UTF8, 0, g_root, -1, path, sizeof(path), NULL, NULL) &&
            !git_repository_open_ext(&repo, path, 0, NULL))
            result = Sync(repo, &auth, &reason);
        if (result && !reason && auth.needLogin && !attempt)
        {
            git_repository_free(repo);
            GitHub_Forget(); /* none, or no longer accepted */
            reason = GitHub_Login(g_notify, &g_cancel);
            if (!reason)
            {
                PostMessageW(g_notify, WM_APP_SYNCPROG, (WPARAM)-1, 0);
                continue;
            }
            wcsncpy_s(message, ARRAYSIZE(message), reason, _TRUNCATE);
            break;
        }
        if (reason)
            wcsncpy_s(message, ARRAYSIZE(message), reason, _TRUNCATE);
        else if (result)
        {
            const git_error *e = git_error_last();
            if (!e || !e->message ||
                !MultiByteToWideChar(CP_UTF8, 0, e->message, -1, message, ARRAYSIZE(message)))
                wcscpy_s(message, ARRAYSIZE(message), L"失敗しました。");
        }
        git_repository_free(repo);
        break;
    }
    InterlockedExchange(&g_busy, 0);
    PostMessageW(g_notify, WM_APP_SYNCDONE, 0, (LPARAM)message);
    return 0;
}

int Sync_Start(HWND notify, const wchar_t *root, int push)
{
    HANDLE thread;
    if (!root[0] || InterlockedExchange(&g_busy, 1))
        return 0;
    g_notify = notify;
    g_push = push;
    g_cancel = 0;
    wcscpy_s(g_root, MAX_PATH, root);
    thread = CreateThread(NULL, 0, Worker, NULL, 0, NULL);
    if (!thread)
    {
        g_busy = 0;
        return 0;
    }
    CloseHandle(thread);
    return 1;
}

void Sync_Cancel(void)
{
    InterlockedExchange(&g_cancel, 1);
}
