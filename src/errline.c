/* file and line number in compiler and runtime messages (no Win32 here) */
#include <wchar.h>
#include <wctype.h>
#include "errline.h"

static int Try(const wchar_t *name, int len, const wchar_t *cwd, int (*exists)(const wchar_t *),
               wchar_t *path, int cap)
{
    int at = 0, i, dir;
    int full = len > 1 && (name[1] == L':' || (name[0] == L'\\' && name[1] == L'\\'));
    if (len <= 0)
        return 0;
    if (!full)
    {
        dir = (int)wcslen(cwd);
        if (!dir || dir + 1 >= cap)
            return 0;
        wmemcpy(path, cwd, dir);
        at = dir;
        if (path[at - 1] != L'\\')
            path[at++] = L'\\';
    }
    if (at + len >= cap)
        return 0;
    for (i = 0; i < len; i++)
        path[at++] = name[i] == L'/' ? L'\\' : name[i];
    path[at] = 0;
    return exists(path);
}

static int Number(const wchar_t **p)
{
    int n = 0;
    while (iswdigit(**p) && n < 10000000)
        n = n * 10 + (*(*p)++ - L'0');
    return n;
}

int ErrLine_Parse(const wchar_t *text, const wchar_t *cwd, int (*exists)(const wchar_t *),
                  wchar_t *path, int cap, int *line)
{
    const wchar_t *py = wcsstr(text, L"File \""), *end, *s;

    if (py)
    {
        py += 6;
        end = wcschr(py, L'"');
        if (end && !wcsncmp(end, L"\", line ", 8))
        {
            s = end + 8;
            *line = Number(&s);
            if (*line && Try(py, (int)(end - py), cwd, exists, path, cap))
                return 1;
        }
    }
    for (end = text; *end; end++)
    {
        if (*end != L'(' && *end != L':')
            continue;
        s = end + 1;
        *line = Number(&s);
        if (!*line)
            continue;
        if (*end == L'(' && *s != L')' && *s != L',')
            continue;
        /* names may hold spaces: try every word start, the longest first */
        for (s = text; s < end; s++)
            if ((s == text || wcschr(L" (\"'>[", s[-1])) && *s != L' ' &&
                Try(s, (int)(end - s), cwd, exists, path, cap))
                return 1;
    }
    return 0;
}
