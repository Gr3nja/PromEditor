/* copies of unsaved tabs in %LOCALAPPDATA%\PromEditor\backup, for crashes and power loss.
   Each running editor has its own folder and keeps "lock" in it open; a folder whose
   lock can be opened was left behind. */
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "Scintilla.h"
#include "tabs.h"
#include "image.h"
#include "backup.h"

#define MAGIC 0x314B4250u /* "PBK1" */
#define BIG (8 * 1024 * 1024)
#define BIG_MS 30000 /* large files are copied less often */

typedef struct
{
    DWORD magic;
    int bom, eol, caret;
    FILETIME time; /* of the file on disk, zero if there was none */
    ULONGLONG size, len;
    wchar_t path[MAX_PATH];
} Header;

static HWND g_view; /* hidden editor that reads the documents of other tabs */
static wchar_t g_root[MAX_PATH], g_dir[MAX_PATH];
static HANDLE g_lock = INVALID_HANDLE_VALUE;
static unsigned g_nextId;

static HANDLE Lock(const wchar_t *dir)
{
    wchar_t file[MAX_PATH];
    swprintf_s(file, MAX_PATH, L"%s\\lock", dir);
    return CreateFileW(file, GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}

/* create our folder on first use */
static int Ready(void)
{
    if (g_lock != INVALID_HANDLE_VALUE)
        return 1;
    if (!g_dir[0])
        return 0;
    CreateDirectoryW(g_dir, NULL);
    g_lock = Lock(g_dir);
    return g_lock != INVALID_HANDLE_VALUE;
}

void Backup_Init(HINSTANCE inst)
{
    wchar_t base[MAX_PATH];
    FILETIME now;
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);

    g_view = CreateWindowExW(0, L"Scintilla", L"", WS_CHILD, 0, 0, 0, 0, HWND_MESSAGE, NULL, inst, NULL);
    if (!n || n > MAX_PATH - 100)
        return;
    swprintf_s(g_root, MAX_PATH, L"%s\\PromEditor", base);
    CreateDirectoryW(g_root, NULL);
    wcscat_s(g_root, MAX_PATH, L"\\backup");
    CreateDirectoryW(g_root, NULL);
    GetSystemTimeAsFileTime(&now);
    /* the time keeps a reused process id from matching an old folder */
    swprintf_s(g_dir, MAX_PATH, L"%s\\%08lx%08lx-%lu", g_root,
               now.dwHighDateTime, now.dwLowDateTime, GetCurrentProcessId());
}

static void DiskState(const wchar_t *path, FILETIME *time, ULONGLONG *size)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    memset(time, 0, sizeof(*time));
    *size = 0;
    if (path[0] && GetFileAttributesExW(path, GetFileExInfoStandard, &d))
    {
        *time = d.ftLastWriteTime;
        *size = ((ULONGLONG)d.nFileSizeHigh << 32) | d.nFileSizeLow;
    }
}

static void CopyName(wchar_t *out, unsigned id, const wchar_t *ext)
{
    swprintf_s(out, MAX_PATH, L"%s\\%u.%s", g_dir, id, ext);
}

/* write a temporary file first, so a crash here keeps the previous copy */
static int Write(unsigned id, const Header *h, const char *text)
{
    wchar_t file[MAX_PATH], tmp[MAX_PATH];
    DWORD written;
    HANDLE f;
    int ok;

    CopyName(file, id, L"bak");
    CopyName(tmp, id, L"tmp");
    f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    ok = WriteFile(f, h, sizeof(*h), &written, NULL) && written == sizeof(*h) &&
         WriteFile(f, text, (DWORD)h->len, &written, NULL) && written == h->len &&
         FlushFileBuffers(f);
    CloseHandle(f);
    ok = ok && MoveFileExW(tmp, file, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok)
        DeleteFileW(tmp);
    return ok;
}

/* delete our copies whose id is not in keep */
static void Prune(const unsigned *keep, int count)
{
    wchar_t pattern[MAX_PATH], file[MAX_PATH];
    WIN32_FIND_DATAW d;
    HANDLE find;
    int i;

    swprintf_s(pattern, MAX_PATH, L"%s\\*.bak", g_dir);
    find = FindFirstFileW(pattern, &d);
    if (find == INVALID_HANDLE_VALUE)
        return;
    do
    {
        unsigned id = wcstoul(d.cFileName, NULL, 10);
        for (i = 0; i < count && keep[i] != id; i++)
            ;
        if (i == count)
        {
            CopyName(file, id, L"bak");
            DeleteFileW(file);
        }
    } while (FindNextFileW(find, &d));
    FindClose(find);
}

int Backup_Sync(void)
{
    unsigned keep[TABS_MAX];
    int i, kept = 0, ok = 1;

    for (i = 0; i < Tabs_Count(); i++)
    {
        Tab *t = Tabs_Edit(i);
        Header h = {0};
        ULONGLONG now = GetTickCount64();

        if (!t->modified || Image_IsImage(t->path))
        {
            t->backupId = 0;
            continue;
        }
        SendMessageW(g_view, SCI_SETDOCPOINTER, 0, t->doc);
        h.len = (ULONGLONG)SendMessageW(g_view, SCI_GETLENGTH, 0, 0);
        if (!t->path[0] && !h.len)
        {
            t->backupId = 0; /* an empty untitled tab holds nothing */
            continue;
        }
        if (!Ready())
        {
            ok = 0;
            break;
        }
        if (t->backupId && (t->backupRev == t->rev || (h.len > BIG && now - t->backupTick < BIG_MS)))
        {
            keep[kept++] = t->backupId;
            continue;
        }
        h.magic = MAGIC;
        h.bom = t->bom;
        h.eol = (int)SendMessageW(g_view, SCI_GETEOLMODE, 0, 0);
        h.caret = (int)t->caret;
        if (i == Tabs_Current())
        {
            Tabs_SaveView();
            h.caret = (int)t->caret;
        }
        wcscpy_s(h.path, MAX_PATH, t->path);
        h.time = t->disk.time; /* from when it was read, not from now */
        h.size = t->disk.size;
        if (!t->backupId)
            t->backupId = ++g_nextId;
        keep[kept++] = t->backupId;
        if (Write(t->backupId, &h, (const char *)SendMessageW(g_view, SCI_GETCHARACTERPOINTER, 0, 0)))
        {
            t->backupRev = t->rev;
            t->backupTick = now;
        }
        else
        {
            t->backupRev = t->rev - 1; /* try again next time */
            ok = 0;
        }
    }
    SendMessageW(g_view, SCI_SETDOCPOINTER, 0, 0); /* release the tab's document */
    if (g_lock != INVALID_HANDLE_VALUE)
        Prune(keep, kept);
    return ok;
}

/* NULL if the copy cannot be read; free() the result */
static char *Read(const wchar_t *file, Header *h)
{
    HANDLE f = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    LARGE_INTEGER size;
    DWORD read;
    char *text = NULL;

    if (f == INVALID_HANDLE_VALUE)
        return NULL;
    if (GetFileSizeEx(f, &size) && ReadFile(f, h, sizeof(*h), &read, NULL) && read == sizeof(*h) &&
        h->magic == MAGIC && h->len < 0x40000000 && (ULONGLONG)size.QuadPart == sizeof(*h) + h->len)
    {
        h->path[MAX_PATH - 1] = L'\0';
        text = (char *)malloc((size_t)h->len + 1);
        if (text && (!ReadFile(f, text, (DWORD)h->len, &read, NULL) || read != h->len))
        {
            free(text);
            text = NULL;
        }
    }
    CloseHandle(f);
    return text;
}

static void RecoverFolder(const wchar_t *dir, BackupRestore restore)
{
    wchar_t pattern[MAX_PATH], file[MAX_PATH];
    WIN32_FIND_DATAW d;
    HANDLE find, lock = Lock(dir);

    if (lock == INVALID_HANDLE_VALUE)
        return; /* that editor is still running */
    swprintf_s(pattern, MAX_PATH, L"%s\\*.bak", dir);
    find = FindFirstFileW(pattern, &d);
    if (find != INVALID_HANDLE_VALUE)
    {
        do
        {
            Header h;
            Backup b;
            FILETIME time;
            ULONGLONG size;
            char *text;

            swprintf_s(file, MAX_PATH, L"%s\\%s", dir, d.cFileName);
            text = Read(file, &h);
            if (!text)
                continue; /* leave it for a person to look at */
            wcscpy_s(b.path, MAX_PATH, h.path);
            b.bom = h.bom;
            b.eol = h.eol;
            b.caret = h.caret;
            b.text = text;
            b.len = (size_t)h.len;
            DiskState(h.path, &time, &size);
            b.changed = h.path[0] && (size != h.size || CompareFileTime(&time, &h.time));
            /* delete the old copy only after the new one is on disk */
            if (restore(&b) && Backup_Sync())
                DeleteFileW(file);
            free(text);
        } while (FindNextFileW(find, &d));
        FindClose(find);
    }
    swprintf_s(file, MAX_PATH, L"%s\\*.tmp", dir);
    find = FindFirstFileW(file, &d);
    if (find != INVALID_HANDLE_VALUE)
    {
        do
        {
            swprintf_s(file, MAX_PATH, L"%s\\%s", dir, d.cFileName);
            DeleteFileW(file);
        } while (FindNextFileW(find, &d));
        FindClose(find);
    }
    CloseHandle(lock);
    swprintf_s(file, MAX_PATH, L"%s\\lock", dir);
    DeleteFileW(file);
    RemoveDirectoryW(dir); /* fails, as wanted, while copies remain */
}

void Backup_Recover(BackupRestore restore)
{
    wchar_t pattern[MAX_PATH], dir[MAX_PATH];
    WIN32_FIND_DATAW d;
    HANDLE find;

    if (!g_root[0])
        return;
    swprintf_s(pattern, MAX_PATH, L"%s\\*", g_root);
    find = FindFirstFileW(pattern, &d);
    if (find == INVALID_HANDLE_VALUE)
        return;
    do
    {
        if (!(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || d.cFileName[0] == L'.')
            continue;
        swprintf_s(dir, MAX_PATH, L"%s\\%s", g_root, d.cFileName);
        if (_wcsicmp(dir, g_dir))
            RecoverFolder(dir, restore);
    } while (FindNextFileW(find, &d));
    FindClose(find);
}

void Backup_Shutdown(void)
{
    wchar_t file[MAX_PATH];
    if (g_lock == INVALID_HANDLE_VALUE)
        return;
    Prune(NULL, 0);
    CloseHandle(g_lock);
    g_lock = INVALID_HANDLE_VALUE;
    swprintf_s(file, MAX_PATH, L"%s\\lock", g_dir);
    DeleteFileW(file);
    RemoveDirectoryW(g_dir);
}
