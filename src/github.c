/* GitHub login by OAuth device flow; the token is kept in the Credential Manager */
#include <windows.h>
#include <winhttp.h>
#include <wincred.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "github.h"
#include "gitsync.h"
#include <shellapi.h>
#include "dialog.h"

#define TARGET L"PromEditor:github.com"

int GitHub_Token(char *token, int size)
{
    CREDENTIALW *c;
    int ok = 0;
    if (!CredReadW(TARGET, CRED_TYPE_GENERIC, 0, &c))
        return 0;
    if (c->CredentialBlobSize && c->CredentialBlobSize < (DWORD)size)
    {
        memcpy(token, c->CredentialBlob, c->CredentialBlobSize);
        token[c->CredentialBlobSize] = 0;
        ok = 1;
    }
    CredFree(c);
    return ok;
}

static void Store(const char *token)
{
    CREDENTIALW c = {0};
    c.Type = CRED_TYPE_GENERIC;
    c.TargetName = TARGET;
    c.UserName = L"x-access-token";
    c.CredentialBlob = (LPBYTE)token;
    c.CredentialBlobSize = (DWORD)strlen(token);
    c.Persist = CRED_PERSIST_LOCAL_MACHINE;
    CredWriteW(&c, 0);
}

void GitHub_Forget(void)
{
    CredDeleteW(TARGET, CRED_TYPE_GENERIC, 0);
}

/* posts a form to github.com; the JSON answer goes to out */
static int Post(const wchar_t *path, const char *body, char *out, int size)
{
    HINTERNET session, connect = NULL, request = NULL;
    DWORD got = 0, total = 0, length = (DWORD)strlen(body);
    int ok = 0;

    session = WinHttpOpen(L"PromEditor", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, 0);
    if (session)
        connect = WinHttpConnect(session, L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (connect)
        request = WinHttpOpenRequest(connect, L"POST", path, NULL, NULL, NULL, WINHTTP_FLAG_SECURE);
    if (request &&
        WinHttpSendRequest(request, L"Accept: application/json\r\nContent-Type: application/x-www-form-urlencoded",
                           (DWORD)-1, (LPVOID)body, length, length, 0) &&
        WinHttpReceiveResponse(request, NULL))
    {
        while (total < (DWORD)size - 1 && WinHttpReadData(request, out + total, size - 1 - total, &got) && got)
            total += got;
        ok = total > 0;
    }
    out[total] = 0;
    if (request)
        WinHttpCloseHandle(request);
    if (connect)
        WinHttpCloseHandle(connect);
    if (session)
        WinHttpCloseHandle(session);
    return ok;
}

/* the value of a key in a flat JSON object: enough for these two answers */
static int Value(const char *json, const char *key, char *out, int size)
{
    char quoted[64];
    const char *p;
    int n = 0;
    _snprintf_s(quoted, sizeof(quoted), _TRUNCATE, "\"%s\"", key);
    p = strstr(json, quoted);
    if (!p)
        return 0;
    p += strlen(quoted);
    while (*p == ':' || *p == ' ' || *p == '"')
        p++;
    while (*p && *p != '"' && *p != ',' && *p != '}' && n < size - 1)
        out[n++] = *p++;
    out[n] = 0;
    return n > 0;
}

const wchar_t *GitHub_Login(HWND notify, volatile LONG *cancel)
{
    char body[512], reply[2048], device[128], code[32], number[16], token[256], error[64];
    wchar_t wide[32];
    int interval = 5, i;
    ULONGLONG end;

    if (!GITHUB_CLIENT_ID[0])
        return L"src\\gitsync.h の GITHUB_CLIENT_ID が空です。";
    _snprintf_s(body, sizeof(body), _TRUNCATE, "client_id=%s&scope=repo", GITHUB_CLIENT_ID);
    if (!Post(L"/login/device/code", body, reply, sizeof(reply)))
        return L"GitHub に接続できません。";
    if (!Value(reply, "device_code", device, sizeof(device)) || !Value(reply, "user_code", code, sizeof(code)))
        return L"ログインを開始できません。Client ID と、OAuth App の「Enable Device Flow」を確認してください。";
    if (Value(reply, "interval", number, sizeof(number)))
        interval = atoi(number);
    end = GetTickCount64() + 900000; /* the code lasts 15 minutes */
    MultiByteToWideChar(CP_UTF8, 0, code, -1, wide, ARRAYSIZE(wide));
    if (!SendMessageW(notify, WM_APP_SYNCCODE, 0, (LPARAM)wide))
        return L"ログインを中止しました。";
    _snprintf_s(body, sizeof(body), _TRUNCATE,
                "client_id=%s&device_code=%s&grant_type=urn:ietf:params:oauth:grant-type:device_code",
                GITHUB_CLIENT_ID, device);
    while (GetTickCount64() < end)
    {
        for (i = 0; i < interval * 10 && !*cancel; i++)
            Sleep(100);
        if (*cancel)
            return L"ログインを中止しました。";
        if (!Post(L"/login/oauth/access_token", body, reply, sizeof(reply)))
            continue;
        if (Value(reply, "access_token", token, sizeof(token)))
        {
            Store(token);
            return NULL;
        }
        if (!Value(reply, "error", error, sizeof(error)))
            break;
        if (!strcmp(error, "slow_down"))
            interval += 5;
        else if (strcmp(error, "authorization_pending"))
            break;
    }
    return L"ログインできませんでした（拒否されたか、コードの期限切れです）。";
}

void GitHub_Error(HWND owner, const wchar_t *text)
{
    Dialog_Box(owner, text, L"GitHub", MB_OK | MB_ICONERROR);
}

/* puts the code on the clipboard and opens GitHub's page for it; 0 to give up */
int GitHub_ShowCode(HWND main, const wchar_t *code)
{
    wchar_t text[256];
    HGLOBAL memory;
    swprintf_s(text, ARRAYSIZE(text), L"コード %s をコピーしました\n\nOKで開くGitHubのページに貼り付けてください。", code);
    if (OpenClipboard(main))
    {
        size_t size = (wcslen(code) + 1) * sizeof(wchar_t);
        EmptyClipboard();
        memory = GlobalAlloc(GMEM_MOVEABLE, size);
        if (memory)
        {
            memcpy(GlobalLock(memory), code, size);
            GlobalUnlock(memory);
            if (!SetClipboardData(CF_UNICODETEXT, memory))
                GlobalFree(memory);
        }
        CloseClipboard();
    }
    if (Dialog_Box(main, text, L"GitHub ログイン", MB_OKCANCEL | MB_ICONINFORMATION) != IDOK)
        return 0;
    ShellExecuteW(main, L"open", L"https://github.com/login/device", NULL, NULL, SW_SHOWNORMAL);
    return 1;
}

/* GET over https; returns the status, 0 if nothing was reached */
static DWORD Get(const wchar_t *url, const char *token, BYTE *out, DWORD size, DWORD *total)
{
    wchar_t host[128], path[512], header[400] = L"";
    URL_COMPONENTS parts = {sizeof(parts)};
    HINTERNET session, connect = NULL, request = NULL;
    DWORD got = 0, status = 0, length = sizeof(status);

    *total = 0;
    parts.lpszHostName = host;
    parts.dwHostNameLength = ARRAYSIZE(host);
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = ARRAYSIZE(path);
    parts.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(url, 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS)
        return 0;
    if (parts.lpszExtraInfo)
        wcsncat_s(path, ARRAYSIZE(path), parts.lpszExtraInfo, _TRUNCATE);
    if (token)
        swprintf_s(header, ARRAYSIZE(header), L"Authorization: Bearer %hs", token);
    session = WinHttpOpen(L"PromEditor", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, 0);
    if (session)
        connect = WinHttpConnect(session, host, parts.nPort, 0);
    if (connect)
        request = WinHttpOpenRequest(connect, L"GET", path, NULL, NULL, NULL, WINHTTP_FLAG_SECURE);
    if (request &&
        WinHttpSendRequest(request, header[0] ? header : NULL, header[0] ? (DWORD)-1 : 0, NULL, 0, 0, 0) &&
        WinHttpReceiveResponse(request, NULL))
    {
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &status,
                            &length, NULL);
        while (*total < size && WinHttpReadData(request, out + *total, size - *total, &got) && got)
            *total += got;
    }
    if (request)
        WinHttpCloseHandle(request);
    if (connect)
        WinHttpCloseHandle(connect);
    if (session)
        WinHttpCloseHandle(session);
    return status;
}

int GitHub_User(wchar_t *name, int length, BYTE *picture, DWORD size, DWORD *got)
{
    char token[256], login[64], url[256];
    static char json[16384];
    wchar_t wide[300];
    DWORD total, status;

    *got = 0;
    if (!GitHub_Token(token, sizeof(token)))
        return 0;
    status = Get(L"https://api.github.com/user", token, (BYTE *)json, sizeof(json) - 1, &total);
    json[total] = 0;
    if (status == 401) /* revoked */
    {
        GitHub_Forget();
        return 0;
    }
    if (status != 200 || !Value(json, "login", login, sizeof(login)))
    {
        wcscpy_s(name, length, L"GitHub（取得できません）");
        return 1;
    }
    MultiByteToWideChar(CP_UTF8, 0, login, -1, name, length);
    if (Value(json, "avatar_url", url, sizeof(url)) && MultiByteToWideChar(CP_UTF8, 0, url, -1, wide, 300))
    {
        /* the picture is public: no token goes with this request */
        if (Get(wide, NULL, picture, size, got) != 200)
            *got = 0;
    }
    return 1;
}

int GitHub_Repos(GitHubRepo *repos, int max)
{
    char token[256], name[140], *p;
    DWORD total, size = 2 << 20;
    int n = 0;
    BYTE *json;

    if (!GitHub_Token(token, sizeof(token)) || !(json = (BYTE *)malloc(size)))
        return 0;
    if (Get(L"https://api.github.com/user/repos?per_page=100&sort=updated", token, json, size - 1, &total) == 200)
    {
        json[total] = 0;
        for (p = (char *)json; n < max && (p = strstr(p, "\"full_name\"")) != NULL; p += 11)
            if (Value(p, "full_name", name, sizeof(name)) &&
                MultiByteToWideChar(CP_UTF8, 0, name, -1, repos[n].name, ARRAYSIZE(repos[n].name)))
                n++;
    }
    free(json);
    return n;
}

/* POST to the API; returns the status, 0 if nothing was reached */
static DWORD Send(const char *token, const char *body, char *out, int size)
{
    HINTERNET session, connect = NULL, request = NULL;
    wchar_t header[500];
    DWORD got = 0, total = 0, status = 0, length = sizeof(status), bytes = (DWORD)strlen(body);

    swprintf_s(header, ARRAYSIZE(header),
               L"Authorization: Bearer %hs\r\nAccept: application/vnd.github+json\r\nContent-Type: application/json",
               token);
    session = WinHttpOpen(L"PromEditor", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, 0);
    if (session)
        connect = WinHttpConnect(session, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (connect)
        request = WinHttpOpenRequest(connect, L"POST", L"/user/repos", NULL, NULL, NULL, WINHTTP_FLAG_SECURE);
    if (request && WinHttpSendRequest(request, header, (DWORD)-1, (LPVOID)body, bytes, bytes, 0) &&
        WinHttpReceiveResponse(request, NULL))
    {
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &status, &length,
                            NULL);
        while (total < (DWORD)size - 1 && WinHttpReadData(request, out + total, size - 1 - total, &got) && got)
            total += got;
    }
    out[total] = 0;
    if (request)
        WinHttpCloseHandle(request);
    if (connect)
        WinHttpCloseHandle(connect);
    if (session)
        WinHttpCloseHandle(session);
    return status;
}

const wchar_t *GitHub_CreateRepo(HWND notify, volatile LONG *cancel, const char *name, const char *about,
                                 int isPrivate, char *url, int size)
{
    static char reply[32768];
    char token[256], body[1500];
    const wchar_t *reason;
    DWORD status = 0;
    int attempt;

    _snprintf_s(body, sizeof(body), _TRUNCATE, "{\"name\":\"%s\",\"description\":\"%s\",\"private\":%s}", name, about,
                isPrivate ? "true" : "false");
    for (attempt = 0; attempt < 2; attempt++)
    {
        if (!GitHub_Token(token, sizeof(token)))
        {
            if ((reason = GitHub_Login(notify, cancel)) != NULL)
                return reason;
            if (!GitHub_Token(token, sizeof(token)))
                return L"ログインできませんでした。";
        }
        status = Send(token, body, reply, sizeof(reply));
        if (status != 401)
            break;
        GitHub_Forget(); /* revoked: log in again */
    }
    if (status == 201 && Value(reply, "clone_url", url, size))
        return NULL;
    if (status == 422)
        return L"作成できません。同じ名前のリポジトリがすでにある可能性があります。名前を変えてください。";
    return status ? L"GitHub がリポジトリの作成を拒否しました。" : L"GitHub に接続できません。";
}
