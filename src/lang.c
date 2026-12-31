#include <windows.h>
#include <wchar.h>
#include <string.h>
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
    {SCE_C_WORD, BLUE}, {SCE_C_STRING, ORANGE}, {SCE_C_CHARACTER, ORANGE}, {SCE_C_STRINGRAW, ORANGE}, {SCE_C_VERBATIM, ORANGE}, {SCE_C_COMMENTLINEDOC, GREEN}, {SCE_C_COMMENT, GREEN}, {SCE_C_COMMENTLINE, GREEN}, {SCE_C_COMMENTDOC, GREEN}, {SCE_C_NUMBER, NUM}, {SCE_C_PREPROCESSOR, PURPLE}, {-1, 0}};
static const Color PY_COLORS[] = {
    {SCE_P_WORD, BLUE}, {SCE_P_STRING, ORANGE}, {SCE_P_CHARACTER, ORANGE}, {SCE_P_TRIPLE, ORANGE}, {SCE_P_TRIPLEDOUBLE, ORANGE}, {SCE_P_COMMENTLINE, GREEN}, {SCE_P_COMMENTBLOCK, GREEN}, {SCE_P_NUMBER, NUM}, {SCE_P_DEFNAME, GOLD}, {SCE_P_CLASSNAME, CYAN}, {SCE_P_DECORATOR, PURPLE}, {-1, 0}};
static const Color HTML_COLORS[] = {
    {SCE_H_TAG, BLUE}, {SCE_H_TAGUNKNOWN, BLUE}, {SCE_H_TAGEND, BLUE}, {SCE_H_ATTRIBUTE, CYAN}, {SCE_H_ATTRIBUTEUNKNOWN, CYAN}, {SCE_H_DOUBLESTRING, ORANGE}, {SCE_H_SINGLESTRING, ORANGE}, {SCE_H_COMMENT, GREEN}, {SCE_H_NUMBER, NUM}, {SCE_HJ_KEYWORD, BLUE}, {SCE_HJ_DOUBLESTRING, ORANGE}, {SCE_HJ_SINGLESTRING, ORANGE}, {SCE_HJ_COMMENT, GREEN}, {SCE_HJ_COMMENTLINE, GREEN}, {SCE_HJ_NUMBER, NUM}, {-1, 0}};
static const Color CSS_COLORS[] = {
    {SCE_CSS_TAG, GOLD}, {SCE_CSS_CLASS, GOLD}, {SCE_CSS_ID, GOLD}, {SCE_CSS_PSEUDOCLASS, GOLD}, {SCE_CSS_UNKNOWN_PSEUDOCLASS, GOLD}, {SCE_CSS_IDENTIFIER, CYAN}, {SCE_CSS_UNKNOWN_IDENTIFIER, CYAN}, {SCE_CSS_VALUE, ORANGE}, {SCE_CSS_DOUBLESTRING, ORANGE}, {SCE_CSS_SINGLESTRING, ORANGE}, {SCE_CSS_COMMENT, GREEN}, {SCE_CSS_DIRECTIVE, PURPLE}, {SCE_CSS_VARIABLE, CYAN}, {-1, 0}};

static const Color JSON_COLORS[] = {
    {SCE_JSON_PROPERTYNAME, CYAN}, {SCE_JSON_STRING, ORANGE}, {SCE_JSON_URI, ORANGE}, {SCE_JSON_NUMBER, NUM}, {SCE_JSON_KEYWORD, BLUE}, {SCE_JSON_ESCAPESEQUENCE, GOLD}, {SCE_JSON_LINECOMMENT, GREEN}, {SCE_JSON_BLOCKCOMMENT, GREEN}, {-1, 0}};
static const Color MD_COLORS[] = {
    {SCE_MARKDOWN_HEADER1, BLUE}, {SCE_MARKDOWN_HEADER2, BLUE}, {SCE_MARKDOWN_HEADER3, BLUE}, {SCE_MARKDOWN_HEADER4, BLUE}, {SCE_MARKDOWN_HEADER5, BLUE}, {SCE_MARKDOWN_HEADER6, BLUE}, {SCE_MARKDOWN_STRONG1, GOLD}, {SCE_MARKDOWN_STRONG2, GOLD}, {SCE_MARKDOWN_EM1, PURPLE}, {SCE_MARKDOWN_EM2, PURPLE}, {SCE_MARKDOWN_ULIST_ITEM, PURPLE}, {SCE_MARKDOWN_OLIST_ITEM, PURPLE}, {SCE_MARKDOWN_HRULE, PURPLE}, {SCE_MARKDOWN_CODE, ORANGE}, {SCE_MARKDOWN_CODE2, ORANGE}, {SCE_MARKDOWN_CODEBK, ORANGE}, {SCE_MARKDOWN_LINK, CYAN}, {SCE_MARKDOWN_BLOCKQUOTE, GREEN}, {-1, 0}};
static const Color BAT_COLORS[] = {
    {SCE_BAT_COMMENT, GREEN}, {SCE_BAT_WORD, BLUE}, {SCE_BAT_COMMAND, BLUE}, {SCE_BAT_LABEL, GOLD}, {SCE_BAT_IDENTIFIER, CYAN}, {SCE_BAT_HIDE, PURPLE}, {-1, 0}};
static const Color PS_COLORS[] = {
    {SCE_POWERSHELL_COMMENT, GREEN}, {SCE_POWERSHELL_COMMENTSTREAM, GREEN}, {SCE_POWERSHELL_STRING, ORANGE}, {SCE_POWERSHELL_CHARACTER, ORANGE}, {SCE_POWERSHELL_HERE_STRING, ORANGE}, {SCE_POWERSHELL_HERE_CHARACTER, ORANGE}, {SCE_POWERSHELL_NUMBER, NUM}, {SCE_POWERSHELL_VARIABLE, CYAN}, {SCE_POWERSHELL_KEYWORD, BLUE}, {SCE_POWERSHELL_CMDLET, GOLD}, {-1, 0}};
static const Color INI_COLORS[] = {
    {SCE_PROPS_COMMENT, GREEN}, {SCE_PROPS_SECTION, GOLD}, {SCE_PROPS_KEY, CYAN}, {SCE_PROPS_DEFVAL, PURPLE}, {-1, 0}};
#ifdef SCE_TOML_COMMENT /* only in newer Lexilla */
static const Color TOML_COLORS[] = {
    {SCE_TOML_COMMENT, GREEN}, {SCE_TOML_KEYWORD, BLUE}, {SCE_TOML_NUMBER, NUM}, {SCE_TOML_DATETIME, NUM}, {SCE_TOML_TABLE, GOLD}, {SCE_TOML_KEY, CYAN}, {SCE_TOML_STRING_SQ, ORANGE}, {SCE_TOML_STRING_DQ, ORANGE}, {SCE_TOML_TRIPLE_STRING_SQ, ORANGE}, {SCE_TOML_TRIPLE_STRING_DQ, ORANGE}, {-1, 0}};
#else
#define TOML_COLORS INI_COLORS
#endif
static const Color YAML_COLORS[] = {
    {SCE_YAML_COMMENT, GREEN}, {SCE_YAML_IDENTIFIER, CYAN}, {SCE_YAML_KEYWORD, BLUE}, {SCE_YAML_NUMBER, NUM}, {SCE_YAML_REFERENCE, GOLD}, {SCE_YAML_DOCUMENT, GOLD}, {SCE_YAML_TEXT, ORANGE}, {-1, 0}};
static const Color RUST_COLORS[] = {
    {SCE_RUST_COMMENTBLOCK, GREEN}, {SCE_RUST_COMMENTLINE, GREEN}, {SCE_RUST_COMMENTBLOCKDOC, GREEN}, {SCE_RUST_COMMENTLINEDOC, GREEN}, {SCE_RUST_NUMBER, NUM}, {SCE_RUST_WORD, BLUE}, {SCE_RUST_STRING, ORANGE}, {SCE_RUST_STRINGR, ORANGE}, {SCE_RUST_CHARACTER, ORANGE}, {SCE_RUST_LIFETIME, GOLD}, {SCE_RUST_MACRO, PURPLE}, {-1, 0}};
static const Color SQL_COLORS[] = {
    {SCE_SQL_COMMENT, GREEN}, {SCE_SQL_COMMENTLINE, GREEN}, {SCE_SQL_COMMENTDOC, GREEN}, {SCE_SQL_NUMBER, NUM}, {SCE_SQL_WORD, BLUE}, {SCE_SQL_STRING, ORANGE}, {SCE_SQL_CHARACTER, ORANGE}, {-1, 0}};

#define JS_WORDS "async await break case catch class const continue default delete do else "          \
                 "export extends false finally for function if import in instanceof let new null of " \
                 "return static super switch this throw true try typeof undefined var void while yield"

#define TS_WORDS JS_WORDS " abstract any as boolean declare enum implements interface keyof "       \
                          "namespace never number private protected public readonly string symbol " \
                          "type unknown"

#define CPP_WORDS "alignas alignof auto bool break case catch char class concept const consteval " \
                  "constexpr constinit const_cast continue co_await co_return co_yield decltype "  \
                  "default delete do double dynamic_cast else enum explicit export extern false "  \
                  "final float for friend goto if inline int long mutable namespace new noexcept " \
                  "nullptr operator override private protected public reinterpret_cast requires "  \
                  "return short signed sizeof static static_assert static_cast struct switch "     \
                  "template this thread_local throw true try typedef typeid typename union "       \
                  "unsigned using virtual void volatile wchar_t while"

#define JAVA_WORDS "abstract assert boolean break byte case catch char class const continue "   \
                   "default do double else enum extends false final finally float for goto if " \
                   "implements import instanceof int interface long native new null package "   \
                   "private protected public record return short static strictfp super switch " \
                   "synchronized this throw throws transient true try var void volatile while yield"

#define CS_WORDS "abstract as async await base bool break byte case catch char checked class "     \
                 "const continue decimal default delegate do double else enum event explicit "     \
                 "extern false finally fixed float for foreach goto if implicit in int interface " \
                 "internal is lock long namespace new null object operator out override params "   \
                 "private protected public readonly record ref return sbyte sealed short sizeof "  \
                 "stackalloc static string struct switch this throw true try typeof uint ulong "   \
                 "unchecked unsafe ushort using var virtual void volatile while"

#define GO_WORDS "any bool break byte case chan const continue default defer else error "        \
                 "fallthrough false float32 float64 for func go goto if import int int32 int64 " \
                 "interface map nil package range return rune select string struct switch true " \
                 "type uint var"

#define RUST_WORDS "as async await break const continue crate dyn else enum extern false fn for "   \
                   "if impl in let loop match mod move mut pub ref return self Self static struct " \
                   "super trait true type unsafe use where while"

/* the SQL lexer compares in lower case */
#define SQL_WORDS "add all alter and as asc begin between by case check column commit constraint "  \
                  "create database default delete desc distinct drop else end exists foreign from " \
                  "group having in index inner insert int integer into is join key left like "      \
                  "limit not null on or order outer primary references right rollback select set "  \
                  "table text then union unique update values varchar view when where"

/* cpp lexer: color code inside #if blocks too; backquoted strings */
#define NO_TRACK "lexer.cpp.track.preprocessor"
#define BACKQUOTE "lexer.cpp.backquoted.strings"

typedef struct
{
    const wchar_t *ext, *name;
    const char *lexer, *words;
    int wordSet;
    const Color *colors;
    const char *on, *off; /* lexer properties to set to 1 and to 0 */
} Lang;

static const Lang LANGS[] = {
    {L".c", L"C", "cpp", "auto break case char const continue default do double else enum "
                         "extern float for goto if inline int long register return short signed sizeof static "
                         "struct switch typedef union unsigned void volatile while",
     0, C_COLORS},
    {L".h", L"C", "cpp", "char const double else enum extern float if int long return short "
                         "signed sizeof static struct typedef union unsigned void",
     0, C_COLORS},
    {L".js", L"JavaScript", "cpp", JS_WORDS, 0, C_COLORS, BACKQUOTE},
    {L".py", L"Python", "python", "False None True and as assert async await break class "
                                  "continue def del elif else except finally for from global if import in is lambda "
                                  "nonlocal not or pass raise return try while with yield",
     0, PY_COLORS},
    {L".html", L"HTML", "hypertext", JS_WORDS, 1, HTML_COLORS},
    {L".htm", L"HTML", "hypertext", JS_WORDS, 1, HTML_COLORS},
    {L".css", L"CSS", "css", NULL, 0, CSS_COLORS},
    {L".jsx", L"JavaScript", "cpp", JS_WORDS, 0, C_COLORS, BACKQUOTE},
    {L".mjs", L"JavaScript", "cpp", JS_WORDS, 0, C_COLORS, BACKQUOTE},
    {L".cjs", L"JavaScript", "cpp", JS_WORDS, 0, C_COLORS, BACKQUOTE},
    {L".ts", L"TypeScript", "cpp", TS_WORDS, 0, C_COLORS, BACKQUOTE},
    {L".tsx", L"TypeScript", "cpp", TS_WORDS, 0, C_COLORS, BACKQUOTE},
    {L".cpp", L"C++", "cpp", CPP_WORDS, 0, C_COLORS, NULL, NO_TRACK},
    {L".cc", L"C++", "cpp", CPP_WORDS, 0, C_COLORS, NULL, NO_TRACK},
    {L".cxx", L"C++", "cpp", CPP_WORDS, 0, C_COLORS, NULL, NO_TRACK},
    {L".hpp", L"C++", "cpp", CPP_WORDS, 0, C_COLORS, NULL, NO_TRACK},
    {L".hh", L"C++", "cpp", CPP_WORDS, 0, C_COLORS, NULL, NO_TRACK},
    {L".hxx", L"C++", "cpp", CPP_WORDS, 0, C_COLORS, NULL, NO_TRACK},
    {L".java", L"Java", "cpp", JAVA_WORDS, 0, C_COLORS},
    {L".cs", L"C#", "cpp", CS_WORDS, 0, C_COLORS, NULL, NO_TRACK},
    {L".go", L"Go", "cpp", GO_WORDS, 0, C_COLORS, BACKQUOTE},
    {L".rs", L"Rust", "rust", RUST_WORDS, 0, RUST_COLORS},
    {L".sql", L"SQL", "sql", SQL_WORDS, 0, SQL_COLORS},
    {L".xml", L"XML", "xml", NULL, 0, HTML_COLORS},
    {L".svg", L"XML", "xml", NULL, 0, HTML_COLORS},
    {L".scss", L"SCSS", "css", NULL, 0, CSS_COLORS, "lexer.css.scss.language"},
    {L".less", L"Less", "css", NULL, 0, CSS_COLORS, "lexer.css.less.language"},
    {L".json", L"JSON", "json", "true false null", 0, JSON_COLORS, "lexer.json.allow.comments"},
    {L".jsonc", L"JSON", "json", "true false null", 0, JSON_COLORS, "lexer.json.allow.comments"},
    {L".md", L"Markdown", "markdown", NULL, 0, MD_COLORS},
    {L".markdown", L"Markdown", "markdown", NULL, 0, MD_COLORS},
    {L".bat", L"バッチ", "batch", "call echo else exist exit for goto if not pause rem set setlocal endlocal shift start", 0, BAT_COLORS},
    {L".cmd", L"バッチ", "batch", "call echo else exist exit for goto if not pause rem set setlocal endlocal shift start", 0, BAT_COLORS},
    {L".ps1", L"PowerShell", "powershell", "begin break catch class continue do else elseif end enum exit filter finally for foreach from function if in param process return switch throw trap try until while", 0, PS_COLORS},
    {L".psm1", L"PowerShell", "powershell", "begin break catch class continue do else elseif end enum exit filter finally for foreach from function if in param process return switch throw trap try until while", 0, PS_COLORS},
    {L".psd1", L"PowerShell", "powershell", "begin break catch class continue do else elseif end enum exit filter finally for foreach from function if in param process return switch throw trap try until while", 0, PS_COLORS},
    {L".ini", L"設定ファイル", "props", NULL, 0, INI_COLORS},
    {L".cfg", L"設定ファイル", "props", NULL, 0, INI_COLORS},
    {L".toml", L"TOML", "toml", "true false", 0, TOML_COLORS},
    {L".yml", L"YAML", "yaml", "true false yes no null", 0, YAML_COLORS},
    {L".yaml", L"YAML", "yaml", "true false yes no null", 0, YAML_COLORS},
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
    SendMessageW(edit, SCI_STYLESETBACK, STYLE_LINENUMBER, RGB(35, 38, 46));
    /* indent guides: one colour for fore and back turns the dots into a solid line */
    SendMessageW(edit, SCI_STYLESETFORE, STYLE_INDENTGUIDE, RGB(58, 63, 75));
    SendMessageW(edit, SCI_STYLESETBACK, STYLE_INDENTGUIDE, RGB(58, 63, 75));
    /* Python blocks have no closing line: take the depth from the next line */
    SendMessageW(edit, SCI_SETINDENTATIONGUIDES,
                 lang && !strcmp(lang->lexer, "python") ? SC_IV_LOOKFORWARD : SC_IV_LOOKBOTH, 0);
    SendMessageW(edit, SCI_SETILEXER, 0, (LPARAM)create(lang ? lang->lexer : "null"));
    if (lang)
    {
        if (lang->on)
            SendMessageW(edit, SCI_SETPROPERTY, (WPARAM)lang->on, (LPARAM) "1");
        if (lang->off)
            SendMessageW(edit, SCI_SETPROPERTY, (WPARAM)lang->off, (LPARAM) "0");
        if (lang->words)
            SendMessageW(edit, SCI_SETKEYWORDS, lang->wordSet, (LPARAM)lang->words);
        for (c = lang->colors; c->style >= 0; c++)
            SendMessageW(edit, SCI_STYLESETFORE, c->style, c->color);
        name = lang->name;
    }
    return name;
}