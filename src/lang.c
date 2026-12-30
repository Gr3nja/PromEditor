#include <windows.h>
#include <wchar.h>
#include "Scintilla.h"
#include "SciLexer.h"
#include "lang.h"

#define BLUE RGB(86, 156, 214)
#define ORANGE RGB(206, 145, 120)
#define GREEN RGB(106, 153, 85)
#define NUM RGB(181, 206, 168)
#define CYAN RGB(156, 220, 254)
#define GOLD RGB(215, 186, 125)
#define PURPLE RGB(197, 134, 192)

typedef struct
{
    int style;
    COLORREF color;
} Color;

static const Color C_COLORS[] = {
    {SCE_C_WORD, BLUE}, {SCE_C_STRING, ORANGE}, {SCE_C_CHARACTER, ORANGE}, {SCE_C_STRINGRAW, ORANGE}, {SCE_C_COMMENT, GREEN}, {SCE_C_COMMENTLINE, GREEN}, {SCE_C_COMMENTDOC, GREEN}, {SCE_C_NUMBER, NUM}, {SCE_C_PREPROCESSOR, PURPLE}, {-1, 0}};
static const Color PY_COLORS[] = {
    {SCE_P_WORD, BLUE}, {SCE_P_STRING, ORANGE}, {SCE_P_CHARACTER, ORANGE}, {SCE_P_TRIPLE, ORANGE}, {SCE_P_TRIPLEDOUBLE, ORANGE}, {SCE_P_COMMENTLINE, GREEN}, {SCE_P_COMMENTBLOCK, GREEN}, {SCE_P_NUMBER, NUM}, {SCE_P_DEFNAME, GOLD}, {SCE_P_CLASSNAME, CYAN}, {SCE_P_DECORATOR, PURPLE}, {-1, 0}};
static const Color HTML_COLORS[] = {
    {SCE_H_TAG, BLUE}, {SCE_H_TAGUNKNOWN, BLUE}, {SCE_H_TAGEND, BLUE}, {SCE_H_ATTRIBUTE, CYAN}, {SCE_H_ATTRIBUTEUNKNOWN, CYAN}, {SCE_H_DOUBLESTRING, ORANGE}, {SCE_H_SINGLESTRING, ORANGE}, {SCE_H_COMMENT, GREEN}, {SCE_H_NUMBER, NUM}, {SCE_HJ_KEYWORD, BLUE}, {SCE_HJ_DOUBLESTRING, ORANGE}, {SCE_HJ_SINGLESTRING, ORANGE}, {SCE_HJ_COMMENT, GREEN}, {SCE_HJ_COMMENTLINE, GREEN}, {SCE_HJ_NUMBER, NUM}, {-1, 0}};
static const Color CSS_COLORS[] = {
    {SCE_CSS_TAG, GOLD}, {SCE_CSS_CLASS, GOLD}, {SCE_CSS_ID, GOLD}, {SCE_CSS_PSEUDOCLASS, GOLD}, {SCE_CSS_UNKNOWN_PSEUDOCLASS, GOLD}, {SCE_CSS_IDENTIFIER, CYAN}, {SCE_CSS_UNKNOWN_IDENTIFIER, CYAN}, {SCE_CSS_VALUE, ORANGE}, {SCE_CSS_DOUBLESTRING, ORANGE}, {SCE_CSS_SINGLESTRING, ORANGE}, {SCE_CSS_COMMENT, GREEN}, {SCE_CSS_DIRECTIVE, PURPLE}, {-1, 0}};

#define JS_WORDS "async await break case catch class const continue default delete do else "          \
                 "export extends false finally for function if import in instanceof let new null of " \
                 "return static super switch this throw true try typeof undefined var void while yield"

typedef struct
{
    const wchar_t *ext, *name;
    const char *lexer, *words;
    int wordSet;
    const Color *colors;
} Lang;

static const Lang LANGS[] = {
    {L".c", L"C", "cpp", "auto break case char const continue default do double else enum "
                         "extern float for goto if inline int long register return short signed sizeof static "
                         "struct switch typedef union unsigned void volatile while",
     0, C_COLORS},
    {L".h", L"C", "cpp", "char const double else enum extern float if int long return short "
                         "signed sizeof static struct typedef union unsigned void",
     0, C_COLORS},
    {L".js", L"JavaScript", "cpp", JS_WORDS, 0, C_COLORS},
    {L".py", L"Python", "python", "False None True and as assert async await break class "
                                  "continue def del elif else except finally for from global if import in is lambda "
                                  "nonlocal not or pass raise return try while with yield",
     0, PY_COLORS},
    {L".html", L"HTML", "hypertext", JS_WORDS, 1, HTML_COLORS},
    {L".htm", L"HTML", "hypertext", JS_WORDS, 1, HTML_COLORS},
    {L".css", L"CSS", "css", NULL, 0, CSS_COLORS},
};

const wchar_t *Lang_Apply(HWND edit, CreateLexerFn create, const wchar_t *path)
{
    const wchar_t *ext = wcsrchr(path, L'.'), *name = L"テキスト";
    const Lang *lang = NULL;
    const Color *c;
    int i;

    for (i = 0; ext && i < ARRAYSIZE(LANGS); i++)
        if (!_wcsicmp(ext, LANGS[i].ext))
            lang = &LANGS[i];

    SendMessageW(edit, SCI_STYLECLEARALL, 0, 0);
    SendMessageW(edit, SCI_STYLESETFORE, STYLE_LINENUMBER, RGB(133, 133, 133));
    SendMessageW(edit, SCI_STYLESETBACK, STYLE_LINENUMBER, RGB(30, 30, 30));
    SendMessageW(edit, SCI_SETILEXER, 0, (LPARAM)create(lang ? lang->lexer : "null"));
    if (lang)
    {
        if (lang->words)
            SendMessageW(edit, SCI_SETKEYWORDS, lang->wordSet, (LPARAM)lang->words);
        for (c = lang->colors; c->style >= 0; c++)
            SendMessageW(edit, SCI_STYLESETFORE, c->style, c->color);
        name = lang->name;
    }
    return name;
}