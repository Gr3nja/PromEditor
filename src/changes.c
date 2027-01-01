#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <git2.h>
#include "Scintilla.h"
#include "changes.h"
#define THEME_AREA 1
#include "theme.h"

#define MARK_ADDED 1 /* 0 is the current line, in main.c */
#define MARK_MODIFIED 2
#define MARK_DELETED 3
#define SIZE_MAX_COMPARED (4 * 1024 * 1024)

/* what was last compared */
static sptr_t g_doc;
static wchar_t g_path[MAX_PATH];
static int g_codepage;
static git_oid g_oid;
static char *g_base; /* the file in the index: UTF-8 without CR; NULL if not there */
static size_t g_baseLength;

static sptr_t Send(HWND edit, UINT msg, uptr_t w, sptr_t l)
{
    return SendMessageW(edit, msg, w, l);
}

void Changes_Setup(HWND edit)
{
    static const int symbol[] = {SC_MARK_LEFTRECT, SC_MARK_LEFTRECT, SC_MARK_ARROW};
    static const COLORREF color[] = {RAW_RGB(115, 201, 145), RAW_RGB(79, 160, 224), RAW_RGB(224, 90, 90)};
    int i;
    for (i = 0; i < 3; i++)
    {
        Send(edit, SCI_MARKERDEFINE, MARK_ADDED + i, symbol[i]);
        Send(edit, SCI_MARKERSETFORE, MARK_ADDED + i, Theme_Color(color[i], 1));
        Send(edit, SCI_MARKERSETBACK, MARK_ADDED + i, Theme_Color(color[i], 1));
    }
}

/* a copy without the CR of CRLF, so that line endings are never a change */
static char *WithoutCR(const char *text, size_t length, size_t *result)
{
    char *copy = (char *)malloc(length + 1);
    size_t i, n = 0;
    if (!copy)
        return NULL;
    for (i = 0; i < length; i++)
        if (text[i] != '\r')
            copy[n++] = text[i];
    copy[n] = 0;
    *result = n;
    return copy;
}

/* the stored bytes as the editor would show them */
static char *AsEditorText(const char *data, size_t length, int codepage, size_t *result)
{
    wchar_t *wide;
    char *utf8, *copy = NULL;
    int chars, bytes;

    if (!codepage)
    {
        if (length >= 3 && !memcmp(data, "\xEF\xBB\xBF", 3))
            data += 3, length -= 3;
        return WithoutCR(data, length, result);
    }
    if (!length)
        return WithoutCR(data, 0, result);
    if (codepage == 1200 || codepage == 1201)
    {
        int i;
        const unsigned char *u = (const unsigned char *)data;
        if (length >= 2 && (u[0] == 0xFF || u[0] == 0xFE))
            u += 2, length -= 2;
        chars = (int)(length / 2);
        wide = (wchar_t *)malloc((chars ? chars : 1) * sizeof(wchar_t));
        if (!wide)
            return NULL;
        for (i = 0; i < chars; i++)
            wide[i] = codepage == 1200 ? (wchar_t)(u[2 * i] | u[2 * i + 1] << 8) : (wchar_t)(u[2 * i] << 8 | u[2 * i + 1]);
    }
    else
    {
        chars = MultiByteToWideChar(codepage, 0, data, (int)length, NULL, 0);
        wide = (wchar_t *)malloc((chars ? chars : 1) * sizeof(wchar_t));
        if (!wide)
            return NULL;
        MultiByteToWideChar(codepage, 0, data, (int)length, wide, chars);
    }
    bytes = WideCharToMultiByte(CP_UTF8, 0, wide, chars, NULL, 0, NULL, NULL);
    utf8 = (char *)malloc(bytes ? bytes : 1);
    if (utf8)
    {
        WideCharToMultiByte(CP_UTF8, 0, wide, chars, utf8, bytes, NULL, NULL);
        copy = WithoutCR(utf8, bytes, result);
        free(utf8);
    }
    free(wide);
    return copy;
}

/* finds the file in the repository's index; 0 if it is not tracked */
static int FindStored(git_repository **repo, const wchar_t *path, git_oid *oid)
{
    char full[MAX_PATH * 3], folder[MAX_PATH * 3], *slash;
    wchar_t root[MAX_PATH];
    const char *workdir, *name;
    git_index *index = NULL;
    const git_index_entry *entry;
    size_t i, length;
    int found = 0;

    if (!path[0] || !WideCharToMultiByte(CP_UTF8, 0, path, -1, full, sizeof(full), NULL, NULL))
        return 0;
    for (i = 0; full[i]; i++)
        if (full[i] == '\\')
            full[i] = '/';
    strcpy_s(folder, sizeof(folder), full);
    slash = strrchr(folder, '/');
    if (!slash)
        return 0;
    slash[1] = 0;
    if (git_repository_open_ext(repo, folder, 0, NULL))
        return 0;
    workdir = git_repository_workdir(*repo);
    if (!workdir || !MultiByteToWideChar(CP_UTF8, 0, workdir, -1, root, MAX_PATH))
        return 0;
    length = wcslen(root);
    for (i = 0; root[i]; i++)
        if (root[i] == L'/')
            root[i] = L'\\';
    if (_wcsnicmp(path, root, length))
        return 0;
    name = full;
    for (i = 0; workdir[i] && *name; i++) /* the same text, so the same bytes */
        name++;
    if (!git_repository_index(&index, *repo))
    {
        entry = git_index_get_bypath(index, name, 0);
        if (entry)
        {
            git_oid_cpy(oid, &entry->id);
            found = 1;
        }
        git_index_free(index);
    }
    return found;
}

static void Mark(HWND edit, int marker, int first, int count)
{
    int last = (int)Send(edit, SCI_GETLINECOUNT, 0, 0) - 1, i;
    for (i = 0; i < count; i++)
        Send(edit, SCI_MARKERADD, first + i > last ? last : first + i, marker);
}

static int OnHunk(const git_diff_delta *delta, const git_diff_hunk *hunk, void *edit)
{
    (void)delta;
    if (!hunk->new_lines) /* new_start: the line before the gap, counted from 1 */
        Mark((HWND)edit, MARK_DELETED, hunk->new_start, 1);
    else
        Mark((HWND)edit, hunk->old_lines ? MARK_MODIFIED : MARK_ADDED, hunk->new_start - 1, hunk->new_lines);
    return 0;
}

static void Compare(HWND edit)
{
    git_diff_options options = GIT_DIFF_OPTIONS_INIT;
    size_t length = (size_t)Send(edit, SCI_GETLENGTH, 0, 0), n;
    char *text;
    int i;

    for (i = MARK_ADDED; i <= MARK_DELETED; i++)
        Send(edit, SCI_MARKERDELETEALL, i, 0);
    if (!g_base || length > SIZE_MAX_COMPARED)
        return;
    text = WithoutCR((const char *)Send(edit, SCI_GETCHARACTERPOINTER, 0, 0), length, &n);
    if (!text)
        return;
    options.context_lines = 0;
    options.interhunk_lines = 0;
    options.flags = GIT_DIFF_FORCE_TEXT;
    git_diff_buffers(g_base, g_baseLength, NULL, text, n, NULL, &options, NULL, NULL, OnHunk, NULL, edit);
    free(text);
}

void Changes_Update(HWND edit, const wchar_t *path, int codepage, int edited)
{
    sptr_t doc = Send(edit, SCI_GETDOCPOINTER, 0, 0);
    git_repository *repo = NULL;
    git_blob *blob = NULL;
    git_oid oid;
    int found = FindStored(&repo, path, &oid);
    int same = doc == g_doc && codepage == g_codepage && !wcscmp(path, g_path) &&
               (found ? g_base && git_oid_equal(&oid, &g_oid) : !g_base);

    if (!same)
    {
        free(g_base);
        g_base = NULL;
        g_doc = doc;
        g_codepage = codepage;
        wcsncpy_s(g_path, MAX_PATH, path, _TRUNCATE);
        if (found && !git_blob_lookup(&blob, repo, &oid))
        {
            if (git_blob_rawsize(blob) <= SIZE_MAX_COMPARED)
                g_base = AsEditorText((const char *)git_blob_rawcontent(blob), (size_t)git_blob_rawsize(blob),
                                      codepage, &g_baseLength);
            g_oid = oid;
            git_blob_free(blob);
        }
    }
    git_repository_free(repo); /* NULL is fine */
    if (edited || !same)
        Compare(edit);
}