/* auto indent and bracket / quote pairing */
#include <windows.h>
#include <string.h>
#include "Scintilla.h"
#include "autoedit.h"

#define INDIC_AUTO 8 /* marks closers that were inserted automatically */
#define MAX_INDENT 256

static sptr_t Msg(HWND e, UINT m, uptr_t w, sptr_t l)
{
    return (sptr_t)SendMessageW(e, m, (WPARAM)w, (LPARAM)l);
}

static int At(HWND e, sptr_t pos)
{
    return pos < 0 ? 0 : (unsigned char)Msg(e, SCI_GETCHARAT, pos, 0);
}

static int IsWord(int c)
{
    return c >= 0x80 || c == '_' || (c >= '0' && c <= '9') ||
           (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static int IsPython(HWND e)
{
    char name[64] = {0};
    if (Msg(e, SCI_GETLEXERLANGUAGE, 0, 0) < (sptr_t)sizeof(name))
        Msg(e, SCI_GETLEXERLANGUAGE, 0, (sptr_t)name);
    return !strcmp(name, "python");
}

static int CloserOf(int c)
{
    return c == '(' ? ')' : c == '[' ? ']' : c == '{' ? '}' : c == '"' || c == '\'' ? c : 0;
}

static int IsAuto(HWND e, sptr_t pos)
{
    return Msg(e, SCI_INDICATORVALUEAT, INDIC_AUTO, pos) != 0;
}

/* copy the leading spaces/tabs of a line, return their length */
static int Indent(HWND e, sptr_t line, char *out)
{
    sptr_t pos = Msg(e, SCI_POSITIONFROMLINE, line, 0);
    int n = 0, c;
    while (n < MAX_INDENT && ((c = At(e, pos + n)) == ' ' || c == '\t'))
        out[n++] = (char)c;
    out[n] = 0;
    return n;
}

/* last character of a line, ignoring blanks and comments */
static int LastCode(HWND e, sptr_t line, int python)
{
    sptr_t pos = Msg(e, SCI_POSITIONFROMLINE, line, 0);
    sptr_t end = Msg(e, SCI_GETLINEENDPOSITION, line, 0);
    int quote = 0, last = 0;
    for (; pos < end; pos++)
    {
        int c = At(e, pos);
        if (quote)
        {
            if (c == '\\')
                pos++;
            else if (c == quote)
                quote = 0;
        }
        else if (python ? c == '#' : c == '/' && At(e, pos + 1) == '/')
            break;
        else if (c == '"' || c == '\'')
            quote = c;
        if (c != ' ' && c != '\t')
            last = c;
    }
    return last;
}

static void NewLine(HWND e)
{
    sptr_t pos = Msg(e, SCI_GETCURRENTPOS, 0, 0);
    sptr_t line = Msg(e, SCI_LINEFROMPOSITION, pos, 0);
    sptr_t start, prevStart, prevEnd;
    char base[MAX_INDENT + 1], inner[MAX_INDENT + 8], own[MAX_INDENT + 1];
    int baseLen, ownLen, python, last, closer, next;

    if (line == 0)
        return;
    start = Msg(e, SCI_POSITIONFROMLINE, line, 0);
    prevStart = Msg(e, SCI_POSITIONFROMLINE, line - 1, 0);
    prevEnd = Msg(e, SCI_GETLINEENDPOSITION, line - 1, 0);
    baseLen = Indent(e, line - 1, base);
    ownLen = Indent(e, line, own);
    /* Enter at the start of a line: leave the moved text as it is */
    if (prevStart + baseLen == prevEnd && ownLen && At(e, start + ownLen) >= ' ')
        return;

    python = IsPython(e);
    last = LastCode(e, line - 1, python);
    strcpy_s(inner, sizeof(inner), base);
    if (last == '{' || last == '(' || last == '[' || (python && last == ':'))
        strcat_s(inner, sizeof(inner), base[0] == '\t' ? "\t" : "    ");

    Msg(e, SCI_SETTARGETRANGE, start, start + ownLen);
    Msg(e, SCI_REPLACETARGET, (uptr_t)-1, (sptr_t)inner);
    pos = start + (sptr_t)strlen(inner);
    Msg(e, SCI_GOTOPOS, pos, 0);

    /* between { and }: put the closer on its own line */
    closer = CloserOf(last);
    next = At(e, pos);
    if (closer && next == closer)
    {
        char tail[MAX_INDENT + 4];
        int mode = (int)Msg(e, SCI_GETEOLMODE, 0, 0);
        strcpy_s(tail, sizeof(tail), mode == SC_EOL_CRLF ? "\r\n" : mode == SC_EOL_CR ? "\r" : "\n");
        strcat_s(tail, sizeof(tail), base);
        Msg(e, SCI_INSERTTEXT, pos, (sptr_t)tail);
    }
}

/* a lone } moves back to the indent of its { line */
static void CloseBrace(HWND e, sptr_t pos)
{
    sptr_t line = Msg(e, SCI_LINEFROMPOSITION, pos, 0);
    sptr_t start = Msg(e, SCI_POSITIONFROMLINE, line, 0);
    sptr_t match;
    char own[MAX_INDENT + 1], want[MAX_INDENT + 1];
    int ownLen = Indent(e, line, own);

    if (start + ownLen != pos - 1)
        return;
    match = Msg(e, SCI_BRACEMATCH, pos - 1, 0);
    if (match < 0)
        return;
    Indent(e, Msg(e, SCI_LINEFROMPOSITION, match, 0), want);
    Msg(e, SCI_SETTARGETRANGE, start, start + ownLen);
    Msg(e, SCI_REPLACETARGET, (uptr_t)-1, (sptr_t)want);
    Msg(e, SCI_GOTOPOS, start + (sptr_t)strlen(want) + 1, 0);
}

/* true if a quote typed after "prev" should get a partner */
static int QuoteOk(HWND e, sptr_t pos, int quote)
{
    int prev = At(e, pos - 2);
    sptr_t p = pos - 2;
    int n = 0;
    if (prev == quote || prev == '\\')
        return 0;
    if (!IsWord(prev))
        return 1;
    if (!IsPython(e))
        return 0; /* e.g. don't */
    while (n < 3 && prev && strchr("fFrRbBuU", prev))
    {
        n++;
        prev = At(e, --p);
    }
    return n > 0 && n < 3 && !IsWord(prev); /* f"..", rb".." */
}

void AutoEdit_Init(HWND e)
{
    Msg(e, SCI_SETUSETABS, 0, 0);
    Msg(e, SCI_SETINDENT, 4, 0);
    Msg(e, SCI_INDICSETSTYLE, INDIC_AUTO, INDIC_HIDDEN);
}

void AutoEdit_CharAdded(HWND e, int ch)
{
    sptr_t pos = Msg(e, SCI_GETCURRENTPOS, 0, 0);
    int next = At(e, pos);
    int quote = ch == '"' || ch == '\'';
    int closer = CloserOf(ch);

    if (ch == (Msg(e, SCI_GETEOLMODE, 0, 0) == SC_EOL_CR ? '\r' : '\n'))
    {
        NewLine(e);
        return;
    }
    /* typing over an automatic closer */
    if ((ch == ')' || ch == ']' || ch == '}' || quote) && next == ch && IsAuto(e, pos))
    {
        Msg(e, SCI_DELETERANGE, pos, 1);
        return;
    }
    if (ch == '}')
    {
        CloseBrace(e, pos);
        return;
    }
    if (closer && (next == 0 || (next < 0x80 && strchr(" \t\r\n)]}:;,", next))) &&
        (!quote || QuoteOk(e, pos, ch)))
    {
        char text[2] = {(char)closer, 0};
        Msg(e, SCI_INSERTTEXT, pos, (sptr_t)text);
        Msg(e, SCI_SETINDICATORCURRENT, INDIC_AUTO, 0);
        Msg(e, SCI_INDICATORFILLRANGE, pos, 1);
    }
}

void AutoEdit_Backspace(HWND e)
{
    sptr_t pos = Msg(e, SCI_GETCURRENTPOS, 0, 0);
    int closer;
    if (pos <= 0 || !Msg(e, SCI_GETSELECTIONEMPTY, 0, 0))
        return;
    closer = CloserOf(At(e, pos - 1));
    if (closer && At(e, pos) == closer && IsAuto(e, pos))
        Msg(e, SCI_DELETERANGE, pos, 1);
}