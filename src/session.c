/* remember the last state in %APPDATA%\PromEditor\session.ini */
#include <windows.h>
#include <wchar.h>
#include <string.h>
#include "session.h"

static int IniPath(wchar_t *out)
{
    wchar_t base[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"APPDATA", base, MAX_PATH);
    if (!n || n > MAX_PATH - 40)
        return 0;
    swprintf_s(out, MAX_PATH, L"%s\\PromEditor", base);
    CreateDirectoryW(out, NULL);
    wcscat_s(out, MAX_PATH, L"\\session.ini");
    return 1;
}

static void Put(const wchar_t *file, const wchar_t *section, const wchar_t *key, const wchar_t *value)
{
    WritePrivateProfileStringW(section, key, value, file);
}

static void PutInt(const wchar_t *file, const wchar_t *section, const wchar_t *key, int value)
{
    wchar_t text[16];
    swprintf_s(text, ARRAYSIZE(text), L"%d", value);
    Put(file, section, key, text);
}

static int Int(const wchar_t *file, const wchar_t *section, const wchar_t *key, int fallback)
{
    return (int)GetPrivateProfileIntW(section, key, fallback, file);
}

void Session_Save(const Session *s)
{
    wchar_t file[MAX_PATH], tmp[MAX_PATH + 8], key[16];
    DWORD written;
    HANDLE f;
    int i;

    if (!IniPath(file))
        return;
    swprintf_s(tmp, ARRAYSIZE(tmp), L"%s.tmp", file);
    /* a UTF-16 BOM makes the profile functions keep Japanese paths */
    f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    WriteFile(f, "\xFF\xFE", 2, &written, NULL);
    CloseHandle(f);

    PutInt(tmp, L"window", L"left", s->window.left);
    PutInt(tmp, L"window", L"top", s->window.top);
    PutInt(tmp, L"window", L"right", s->window.right);
    PutInt(tmp, L"window", L"bottom", s->window.bottom);
    PutInt(tmp, L"window", L"maximized", s->maximized);
    Put(tmp, L"tree", L"folder", s->folder);
    Put(tmp, L"tree", L"folder2", s->folder2);
    PutInt(tmp, L"tree", L"split", s->splitTree);
    PutInt(tmp, L"tree", L"ratio", s->treeRatio);
    PutInt(tmp, L"tree", L"width", s->treeWidth);
    PutInt(tmp, L"tree", L"show", s->showTree);
    PutInt(tmp, L"view", L"minimap", s->showMinimap);
    PutInt(tmp, L"view", L"terminal", s->termHeight);
    PutInt(tmp, L"tabs", L"count", s->count);
    PutInt(tmp, L"tabs", L"active", s->active);
    for (i = 0; i < s->count; i++)
    {
        swprintf_s(key, ARRAYSIZE(key), L"path%d", i);
        Put(tmp, L"tabs", key, s->files[i].path);
        swprintf_s(key, ARRAYSIZE(key), L"caret%d", i);
        PutInt(tmp, L"tabs", key, s->files[i].caret);
        swprintf_s(key, ARRAYSIZE(key), L"top%d", i);
        PutInt(tmp, L"tabs", key, s->files[i].top);
        if (s->files[i].url[0])
        {
            swprintf_s(key, ARRAYSIZE(key), L"url%d", i);
            Put(tmp, L"tabs", key, s->files[i].url);
        }
    }
    WritePrivateProfileStringW(NULL, NULL, NULL, tmp); /* flush */
    if (!MoveFileExW(tmp, file, MOVEFILE_REPLACE_EXISTING))
        DeleteFileW(tmp);
}

int Session_Load(Session *s)
{
    wchar_t file[MAX_PATH], key[16];
    int i;

    memset(s, 0, sizeof(*s));
    if (!IniPath(file) || GetFileAttributesW(file) == INVALID_FILE_ATTRIBUTES)
        return 0;
    s->window.left = Int(file, L"window", L"left", 0);
    s->window.top = Int(file, L"window", L"top", 0);
    s->window.right = Int(file, L"window", L"right", 0);
    s->window.bottom = Int(file, L"window", L"bottom", 0);
    s->maximized = Int(file, L"window", L"maximized", 0);
    s->hasWindow = s->window.right > s->window.left && s->window.bottom > s->window.top;
    GetPrivateProfileStringW(L"tree", L"folder", L"", s->folder, MAX_PATH, file);
    GetPrivateProfileStringW(L"tree", L"folder2", L"", s->folder2, MAX_PATH, file);
    s->splitTree = Int(file, L"tree", L"split", 0);
    s->treeRatio = Int(file, L"tree", L"ratio", 500);
    s->treeWidth = Int(file, L"tree", L"width", 220);
    s->showTree = Int(file, L"tree", L"show", 1);
    s->showMinimap = Int(file, L"view", L"minimap", 1);
    s->termHeight = Int(file, L"view", L"terminal", 240);
    s->count = Int(file, L"tabs", L"count", 0);
    if (s->count < 0 || s->count > TABS_MAX)
        s->count = 0;
    s->active = Int(file, L"tabs", L"active", -1);
    for (i = 0; i < s->count; i++)
    {
        swprintf_s(key, ARRAYSIZE(key), L"path%d", i);
        GetPrivateProfileStringW(L"tabs", key, L"", s->files[i].path, MAX_PATH, file);
        swprintf_s(key, ARRAYSIZE(key), L"caret%d", i);
        s->files[i].caret = Int(file, L"tabs", key, 0);
        swprintf_s(key, ARRAYSIZE(key), L"top%d", i);
        s->files[i].top = Int(file, L"tabs", key, 0);
        swprintf_s(key, ARRAYSIZE(key), L"url%d", i);
        GetPrivateProfileStringW(L"tabs", key, L"", s->files[i].url, BROWSER_URL_MAX, file);
    }
    return 1;
}