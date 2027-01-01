/* run the current file: a new console for Python, C and JavaScript, the browser for HTML */
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include "run.h"
#include "dialog.h"

enum
{
    KIND_NONE,
    KIND_PYTHON,
    KIND_C,
    KIND_HTML,
    KIND_JS
};

/*
 * The batch files are fixed ASCII text. Paths are passed in environment
 * variables, so Japanese names, spaces and symbols such as & need no escaping.
 */
#define BAT_HEAD    \
    "@echo off\r\n" \
    "chcp 65001 >nul\r\n"

/* do not pick up node.exe etc. from the folder of the file being run */
#define BAT_ENTER                                      \
    "set \"NoDefaultCurrentDirectoryInExePath=1\"\r\n" \
    "pushd \"%PE_DIR%\"\r\n"

/* deleting the flag file tells the editor that the program has finished */
#define BAT_END                           \
    ":end\r\n"                            \
    "del \"%PE_FLAG%\" 2>nul\r\n"         \
    "echo.\r\n"                           \
    "echo --- exit code: %PE_RC% ---\r\n" \
    "pause\r\n"

static const char BAT_SCRIPT[] =
    BAT_HEAD BAT_ENTER
    "\"%PE_CMD%\" \"%PE_FILE%\"\r\n"
    "set \"PE_RC=%ERRORLEVEL%\"\r\n" BAT_END;

static const char BAT_C[] =
    BAT_HEAD
    "set \"PE_RC=1\"\r\n"
    "where cl >nul 2>nul\r\n"
    "if not errorlevel 1 goto :build\r\n"
    "set \"VSWHERE=%ProgramFiles(x86)%\\Microsoft Visual Studio\\Installer\\vswhere.exe\"\r\n"
    "if exist \"%VSWHERE%\" for /f \"usebackq delims=\" %%i in (`\"%VSWHERE%\" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set \"VCVARS=%%i\\VC\\Auxiliary\\Build\\vcvars64.bat\"\r\n"
    "if not defined VCVARS goto :novs\r\n"
    "call \"%VCVARS%\" >nul\r\n"
    ":build\r\n" BAT_ENTER
    "if exist \"%PE_EXE%\" del \"%PE_EXE%\"\r\n"
    "cl /nologo /utf-8 /W3 /Fo\"%PE_OUT%\\\\\" /Fe\"%PE_EXE%\" \"%PE_FILE%\" user32.lib gdi32.lib\r\n"
    "if errorlevel 1 goto :end\r\n"
    "echo.\r\n"
    "\"%PE_EXE%\"\r\n"
    "set \"PE_RC=%ERRORLEVEL%\"\r\n"
    "goto :end\r\n"
    ":novs\r\n"
    "echo [ERROR] MSVC not found.\r\n" BAT_END;

#define RUNS_MAX 16

typedef struct
{
    HANDLE job, process; /* process is NULL in a free slot */
    wchar_t path[MAX_PATH], flag[MAX_PATH];
} Running;

static Running g_runs[RUNS_MAX];

static Running *Find(const wchar_t *path)
{
    int i;
    for (i = 0; i < RUNS_MAX; i++)
        if (g_runs[i].process && !_wcsicmp(g_runs[i].path, path))
            return &g_runs[i];
    return NULL;
}

/* forget a run; the console stays open unless it was terminated first */
static void Release(Running *r)
{
    DeleteFileW(r->flag);
    CloseHandle(r->process);
    if (r->job)
        CloseHandle(r->job);
    memset(r, 0, sizeof(*r));
}

int Run_IsRunning(const wchar_t *path)
{
    return path[0] && Find(path) != NULL;
}

void Run_Stop(const wchar_t *path)
{
    Running *r = Find(path);
    if (!r)
        return;
    /* the job holds cmd and everything it started */
    if (!r->job || !TerminateJobObject(r->job, 1))
        TerminateProcess(r->process, 1);
    Release(r);
}

int Run_Poll(void)
{
    int i, done = 0;
    for (i = 0; i < RUNS_MAX; i++)
    {
        Running *r = &g_runs[i];
        /* finished, or the console window was closed */
        if (r->process && (WaitForSingleObject(r->process, 0) == WAIT_OBJECT_0 ||
                           GetFileAttributesW(r->flag) == INVALID_FILE_ATTRIBUTES))
        {
            Release(r);
            done = 1;
        }
    }
    return done;
}

int Run_Active(void)
{
    int i;
    for (i = 0; i < RUNS_MAX; i++)
        if (g_runs[i].process)
            return 1;
    return 0;
}

static void Error(HWND main, const wchar_t *text)
{
    Dialog_Box(main, text, L"PromEditor", MB_ICONERROR);
}

static int Kind(const wchar_t *path)
{
    static const struct
    {
        const wchar_t *ext;
        int kind;
    } TYPES[] = {
        {L".py", KIND_PYTHON}, {L".pyw", KIND_PYTHON}, {L".c", KIND_C}, {L".html", KIND_HTML}, {L".htm", KIND_HTML}, {L".js", KIND_JS}, {L".mjs", KIND_JS}, {L".cjs", KIND_JS}};
    const wchar_t *ext = wcsrchr(path, L'.');
    int i;

    for (i = 0; ext && i < ARRAYSIZE(TYPES); i++)
        if (!_wcsicmp(ext, TYPES[i].ext))
            return TYPES[i].kind;
    return KIND_NONE;
}

int Run_Can(const wchar_t *path)
{
    return !path[0] || Kind(path) != KIND_NONE;
}

static int FindProgram(const wchar_t *name, wchar_t *out)
{
    DWORD n = SearchPathW(NULL, name, L".exe", MAX_PATH, out, NULL);
    return n > 0 && n < MAX_PATH;
}

/* .venv in the open folder first, then the py launcher, then python */
static int FindPython(const wchar_t *folder, wchar_t *out)
{
    if (folder[0] &&
        _snwprintf_s(out, MAX_PATH, _TRUNCATE, L"%s\\.venv\\Scripts\\python.exe", folder) > 0 &&
        GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES)
        return 1;
    return FindProgram(L"py", out) || FindProgram(L"python", out);
}

static int WriteBatch(const wchar_t *path, const char *text)
{
    DWORD len = (DWORD)strlen(text), written = 0;
    HANDLE f = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    int ok;

    if (f == INVALID_HANDLE_VALUE)
        return 0;
    ok = WriteFile(f, text, len, &written, NULL) && written == len;
    CloseHandle(f);
    return ok;
}

void Run_File(HWND main, const wchar_t *path, const wchar_t *folder)
{
    wchar_t temp[MAX_PATH], out[MAX_PATH], bat[MAX_PATH], exe[MAX_PATH];
    wchar_t dir[MAX_PATH], cmd[MAX_PATH] = L"", comspec[MAX_PATH], line[MAX_PATH + 32];
    wchar_t title[MAX_PATH], *dot;
    const wchar_t *slash = wcsrchr(path, L'\\'), *name = slash ? slash + 1 : path;
    STARTUPINFOW si = {0};
    PROCESS_INFORMATION pi;
    int kind = Kind(path);
    DWORD n;
    static unsigned serial;
    Running *r = NULL;
    int i;

    if (kind == KIND_NONE || !slash || Run_IsRunning(path))
        return;
    if (kind == KIND_HTML)
    {
        if ((INT_PTR)ShellExecuteW(main, L"open", path, NULL, NULL, SW_SHOWNORMAL) <= 32)
            Error(main, L"ブラウザーで開けませんでした。");
        return;
    }
    if (kind == KIND_PYTHON && !FindPython(folder, cmd))
    {
        Error(main, L"Pythonが見つかりません。");
        return;
    }
    if (kind == KIND_JS && !FindProgram(L"node", cmd))
    {
        Error(main, L"Node.jsが見つかりません。JavaScriptの実行にはインストールが必要です。");
        return;
    }

    for (i = 0; i < RUNS_MAX && !r; i++)
        if (!g_runs[i].process)
            r = &g_runs[i];
    if (!r)
    {
        Error(main, L"同時に実行できる数を超えています。");
        return;
    }

    /* %TEMP%\PromEditor */
    n = GetTempPathW(MAX_PATH, temp);
    if (!n || n >= MAX_PATH ||
        _snwprintf_s(out, MAX_PATH, _TRUNCATE, L"%sPromEditor", temp) < 0 ||
        _snwprintf_s(bat, MAX_PATH, _TRUNCATE, L"%s\\%s", out, kind == KIND_C ? L"run_c.bat" : L"run.bat") < 0 ||
        _snwprintf_s(exe, MAX_PATH, _TRUNCATE, L"%s\\%s", out, name) < 0)
    {
        Error(main, L"一時フォルダーのパスが長すぎます。");
        return;
    }
    dot = wcsrchr(exe, L'.');
    if (dot)
        *dot = L'\0';
    if (wcscat_s(exe, MAX_PATH - 1, L".exe"))
        return;
    CreateDirectoryW(out, NULL);
    if (!WriteBatch(bat, kind == KIND_C ? BAT_C : BAT_SCRIPT))
    {
        Error(main, L"実行の準備に失敗しました。");
        return;
    }

    if (_snwprintf_s(r->flag, MAX_PATH, _TRUNCATE, L"%s\\%lu_%u.flag", out, GetCurrentProcessId(), ++serial) < 0 ||
        !WriteBatch(r->flag, ""))
    {
        Error(main, L"実行の準備に失敗しました。");
        return;
    }

    /* the folder of the file, with its trailing backslash */
    wcsncpy_s(dir, MAX_PATH, path, slash - path + 1);
    SetEnvironmentVariableW(L"PE_DIR", dir);
    SetEnvironmentVariableW(L"PE_FILE", path);
    SetEnvironmentVariableW(L"PE_CMD", cmd);
    SetEnvironmentVariableW(L"PE_OUT", out);
    SetEnvironmentVariableW(L"PE_EXE", exe);
    SetEnvironmentVariableW(L"PE_FLAG", r->flag);

    n = GetEnvironmentVariableW(L"ComSpec", comspec, MAX_PATH);
    if (!n || n >= MAX_PATH)
        wcscpy_s(comspec, MAX_PATH, L"C:\\Windows\\System32\\cmd.exe");
    swprintf_s(line, ARRAYSIZE(line), L"cmd.exe /d /c \"\"%s\"\"", bat);
    wcscpy_s(title, MAX_PATH, name);
    si.cb = sizeof(si);
    si.lpTitle = title;
    /* start suspended so that no child can be created outside the job */
    if (!CreateProcessW(comspec, line, NULL, NULL, FALSE, CREATE_NEW_CONSOLE | CREATE_SUSPENDED, NULL, out, &si, &pi))
    {
        DeleteFileW(r->flag);
        Error(main, L"実行できませんでした。");
        return;
    }
    r->job = CreateJobObjectW(NULL, NULL);
    if (r->job && !AssignProcessToJobObject(r->job, pi.hProcess))
    {
        CloseHandle(r->job);
        r->job = NULL;
    }
    r->process = pi.hProcess;
    wcscpy_s(r->path, MAX_PATH, path);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
}