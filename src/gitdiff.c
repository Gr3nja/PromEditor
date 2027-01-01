#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <git2.h>
#include "gitdiff.h"

#define LINES_MAX 20000
#define BYTES_MAX (4 * 1024 * 1024)

/* the repository of a file that may no longer exist; name: its path inside, with '/' */
static git_repository *Open(const wchar_t *path, char *name, int size)
{
    wchar_t folder[MAX_PATH], root[MAX_PATH], *slash, *p;
    char utf8[MAX_PATH * 3];
    git_repository *repo = NULL;
    const char *workdir;
    size_t length, i;

    wcsncpy_s(folder, MAX_PATH, path, _TRUNCATE);
    for (;;)
    {
        slash = wcsrchr(folder, L'\\');
        if (!slash)
            return NULL;
        *slash = 0;
        if (!WideCharToMultiByte(CP_UTF8, 0, folder, -1, utf8, sizeof(utf8), NULL, NULL))
            continue;
        for (i = 0; utf8[i]; i++)
            if (utf8[i] == '\\')
                utf8[i] = '/';
        if (!git_repository_open_ext(&repo, utf8, 0, NULL))
            break;
    }
    workdir = git_repository_workdir(repo);
    if (workdir && MultiByteToWideChar(CP_UTF8, 0, workdir, -1, root, MAX_PATH))
    {
        for (p = root; *p; p++)
            if (*p == L'/')
                *p = L'\\';
        length = wcslen(root);
        if (!_wcsnicmp(path, root, length) &&
            WideCharToMultiByte(CP_UTF8, 0, path + length, -1, name, size, NULL, NULL))
        {
            for (; *name; name++)
                if (*name == '\\')
                    *name = '/';
            return repo;
        }
    }
    git_repository_free(repo);
    return NULL;
}

static int Add(Diff *d, char kind, int before, int after, const char *text, size_t length)
{
    DiffLine *line = &d->lines[d->count];

    while (length && (text[length - 1] == '\n' || text[length - 1] == '\r'))
        length--;
    if ((before == 1 || after == 1) && length >= 3 && !memcmp(text, "\xEF\xBB\xBF", 3))
        text += 3, length -= 3;
    if (d->count == LINES_MAX || d->length + length + 1 > BYTES_MAX)
        return 0;
    if (d->count)
        d->text[d->length++] = '\n';
    memcpy(d->text + d->length, text, length);
    d->length += length;
    d->text[d->length] = 0;
    line->kind = kind;
    line->before = before;
    line->after = after;
    d->count++;
    return 1;
}

/* a file that is not UTF-8 is taken to be Shift_JIS, as when it is opened */
static void ToUtf8(Diff *d)
{
    wchar_t *wide;
    char *utf8;
    int chars, bytes;

    if (!d->length || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, d->text, (int)d->length, NULL, 0))
        return;
    chars = MultiByteToWideChar(932, 0, d->text, (int)d->length, NULL, 0);
    wide = (wchar_t *)malloc((chars ? chars : 1) * sizeof(wchar_t));
    if (!wide)
        return;
    MultiByteToWideChar(932, 0, d->text, (int)d->length, wide, chars);
    bytes = WideCharToMultiByte(CP_UTF8, 0, wide, chars, NULL, 0, NULL, NULL);
    utf8 = (char *)malloc(bytes + 1);
    if (utf8)
    {
        WideCharToMultiByte(CP_UTF8, 0, wide, chars, utf8, bytes, NULL, NULL);
        utf8[bytes] = 0;
        free(d->text);
        d->text = utf8;
        d->length = bytes;
    }
    free(wide);
}

static void Collect(git_patch *patch, Diff *d)
{
    size_t h, l, hunks = git_patch_num_hunks(patch), lines, length;
    const git_diff_hunk *hunk;
    const git_diff_line *line;

    d->text = (char *)malloc(BYTES_MAX + 1);
    d->lines = (DiffLine *)malloc(LINES_MAX * sizeof(DiffLine));
    if (!d->text || !d->lines)
        return;
    d->text[0] = 0;
    d->status = DIFF_OK;
    for (h = 0; h < hunks; h++)
    {
        if (git_patch_get_hunk(&hunk, &lines, patch, h))
            continue;
        length = strnlen(hunk->header, sizeof(hunk->header));
        if (!Add(d, '@', -1, -1, hunk->header, length))
            goto big;
        for (l = 0; l < lines; l++)
        {
            if (git_patch_get_line_in_hunk(&line, patch, h, l))
                continue;
            /* the other origins only tell of a missing final newline */
            if (line->origin != ' ' && line->origin != '+' && line->origin != '-')
                continue;
            if (!Add(d, line->origin, line->old_lineno, line->new_lineno, line->content, line->content_len))
                goto big;
        }
    }
    if (!d->count)
        d->status = DIFF_SAME; /* only the mode or the line endings */
    ToUtf8(d);
    return;
big:
    d->status = DIFF_TOO_BIG;
}

/* the first file of the diff as lines */
static void FromDiff(git_diff *diff, Diff *d)
{
    git_patch *patch = NULL;
    if (!git_diff_num_deltas(diff))
        d->status = DIFF_SAME;
    else if (!git_patch_from_diff(&patch, diff, 0) && patch)
    {
        if (git_patch_get_delta(patch)->flags & GIT_DIFF_FLAG_BINARY)
            d->status = DIFF_BINARY;
        else
            Collect(patch, d);
    }
    git_patch_free(patch);
}

/* commit NULL: the working file against HEAD */
static void Read(const wchar_t *path, const char *commit, Diff *d)
{
    git_diff_options options = GIT_DIFF_OPTIONS_INIT;
    git_repository *repo;
    git_object *tree = NULL, *before = NULL;
    git_diff *diff = NULL;
    char name[MAX_PATH * 3], spec[80], *names[1];
    int failed;

    memset(d, 0, sizeof(*d));
    d->status = DIFF_ERROR;
    repo = Open(path, name, sizeof(name));
    if (!repo)
        return;
    names[0] = name;
    options.pathspec.strings = names;
    options.pathspec.count = 1;
    options.flags = GIT_DIFF_DISABLE_PATHSPEC_MATCH;
    if (commit)
    {
        _snprintf_s(spec, sizeof(spec), _TRUNCATE, "%s^{tree}", commit);
        failed = git_revparse_single(&tree, repo, spec);
        _snprintf_s(spec, sizeof(spec), _TRUNCATE, "%s^1^{tree}", commit);
        git_revparse_single(&before, repo, spec); /* NULL for the first commit */
        if (!failed)
            failed = git_diff_tree_to_tree(&diff, repo, (git_tree *)before, (git_tree *)tree, &options);
    }
    else
    {
        git_revparse_single(&tree, repo, "HEAD^{tree}"); /* stays NULL before the first commit */
        options.flags |= GIT_DIFF_INCLUDE_UNTRACKED | GIT_DIFF_SHOW_UNTRACKED_CONTENT | GIT_DIFF_RECURSE_UNTRACKED_DIRS;
        failed = git_diff_tree_to_workdir_with_index(&diff, repo, (git_tree *)tree, &options);
    }
    if (!failed)
        FromDiff(diff, d);
    git_diff_free(diff);
    git_object_free(before);
    git_object_free(tree);
    git_repository_free(repo);
}

void GitDiff_Read(const wchar_t *path, Diff *d)
{
    Read(path, NULL, d);
}

void GitDiff_ReadCommit(const wchar_t *path, const char *commit, Diff *d)
{
    Read(path, commit, d);
}

void GitDiff_Free(Diff *d)
{
    free(d->text);
    free(d->lines);
    d->text = NULL;
    d->lines = NULL;
}
