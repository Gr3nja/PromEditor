#include <windows.h>
#include <wchar.h>
#include <string.h>
#include "Scintilla.h"
#include "SciLexer.h"
#include "lang.h"
#define THEME_AREA 1
#include "theme.h"

#define BLUE RAW_RGB(86, 156, 214)
#define ORANGE RAW_RGB(206, 145, 120)
#define GREEN RAW_RGB(106, 153, 85)
#define NUM RAW_RGB(181, 206, 168)
#define CYAN RAW_RGB(156, 220, 254)
#define GOLD RAW_RGB(215, 186, 125)
#define PURPLE RAW_RGB(197, 134, 192)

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

static const Color PHP_COLORS[] = {
    {SCE_H_TAG, BLUE}, {SCE_H_TAGUNKNOWN, BLUE}, {SCE_H_TAGEND, BLUE}, {SCE_H_ATTRIBUTE, CYAN}, {SCE_H_DOUBLESTRING, ORANGE}, {SCE_H_SINGLESTRING, ORANGE}, {SCE_H_COMMENT, GREEN}, {SCE_H_QUESTION, BLUE}, {SCE_HPHP_WORD, BLUE}, {SCE_HPHP_HSTRING, ORANGE}, {SCE_HPHP_SIMPLESTRING, ORANGE}, {SCE_HPHP_COMMENT, GREEN}, {SCE_HPHP_COMMENTLINE, GREEN}, {SCE_HPHP_NUMBER, NUM}, {SCE_HPHP_VARIABLE, CYAN}, {SCE_HPHP_HSTRING_VARIABLE, CYAN}, {-1, 0}};
static const Color SH_COLORS[] = {
    {SCE_SH_WORD, BLUE}, {SCE_SH_STRING, ORANGE}, {SCE_SH_CHARACTER, ORANGE}, {SCE_SH_COMMENTLINE, GREEN}, {SCE_SH_NUMBER, NUM}, {SCE_SH_SCALAR, CYAN}, {SCE_SH_PARAM, CYAN}, {SCE_SH_BACKTICKS, ORANGE}, {-1, 0}};
static const Color RB_COLORS[] = {
    {SCE_RB_WORD, BLUE}, {SCE_RB_STRING, ORANGE}, {SCE_RB_CHARACTER, ORANGE}, {SCE_RB_COMMENTLINE, GREEN}, {SCE_RB_POD, GREEN}, {SCE_RB_NUMBER, NUM}, {SCE_RB_SYMBOL, GOLD}, {SCE_RB_INSTANCE_VAR, CYAN}, {SCE_RB_GLOBAL, CYAN}, {SCE_RB_CLASSNAME, GOLD}, {SCE_RB_DEFNAME, GOLD}, {-1, 0}};
static const Color LUA_COLORS[] = {
    {SCE_LUA_WORD, BLUE}, {SCE_LUA_STRING, ORANGE}, {SCE_LUA_CHARACTER, ORANGE}, {SCE_LUA_LITERALSTRING, ORANGE}, {SCE_LUA_COMMENT, GREEN}, {SCE_LUA_COMMENTLINE, GREEN}, {SCE_LUA_COMMENTDOC, GREEN}, {SCE_LUA_NUMBER, NUM}, {SCE_LUA_WORD2, CYAN}, {-1, 0}};
static const Color MK_COLORS[] = {
    {SCE_MAKE_COMMENT, GREEN}, {SCE_MAKE_PREPROCESSOR, PURPLE}, {SCE_MAKE_IDENTIFIER, CYAN}, {SCE_MAKE_TARGET, BLUE}, {-1, 0}};
static const Color CM_COLORS[] = {
    {SCE_CMAKE_COMMENT, GREEN}, {SCE_CMAKE_STRINGDQ, ORANGE}, {SCE_CMAKE_STRINGLQ, ORANGE}, {SCE_CMAKE_STRINGRQ, ORANGE}, {SCE_CMAKE_COMMANDS, BLUE}, {SCE_CMAKE_PARAMETERS, CYAN}, {SCE_CMAKE_VARIABLE, CYAN}, {SCE_CMAKE_NUMBER, NUM}, {SCE_CMAKE_WHILEDEF, PURPLE}, {SCE_CMAKE_FOREACHDEF, PURPLE}, {SCE_CMAKE_IFDEFINEDEF, PURPLE}, {SCE_CMAKE_MACRODEF, PURPLE}, {-1, 0}};
static const Color R_COLORS[] = {
    {SCE_R_KWORD, BLUE}, {SCE_R_BASEKWORD, BLUE}, {SCE_R_STRING, ORANGE}, {SCE_R_STRING2, ORANGE}, {SCE_R_COMMENT, GREEN}, {SCE_R_NUMBER, NUM}, {-1, 0}};
static const Color PL_COLORS[] = {
    {SCE_PL_WORD, BLUE}, {SCE_PL_STRING, ORANGE}, {SCE_PL_CHARACTER, ORANGE}, {SCE_PL_COMMENTLINE, GREEN}, {SCE_PL_POD, GREEN}, {SCE_PL_NUMBER, NUM}, {SCE_PL_SCALAR, CYAN}, {SCE_PL_ARRAY, CYAN}, {SCE_PL_HASH, CYAN}, {-1, 0}};
static const Color ZIG_COLORS[] = {
    {SCE_ZIG_KW_PRIMARY, BLUE}, {SCE_ZIG_STRING, ORANGE}, {SCE_ZIG_CHARACTER, ORANGE}, {SCE_ZIG_MULTISTRING, ORANGE}, {SCE_ZIG_COMMENTLINE, GREEN}, {SCE_ZIG_COMMENTLINEDOC, GREEN}, {SCE_ZIG_COMMENTLINETOP, GREEN}, {SCE_ZIG_NUMBER, NUM}, {SCE_ZIG_FUNCTION, GOLD}, {-1, 0}};
static const Color ASM_COLORS[] = {
    {SCE_ASM_CPUINSTRUCTION, BLUE}, {SCE_ASM_MATHINSTRUCTION, BLUE}, {SCE_ASM_REGISTER, CYAN}, {SCE_ASM_DIRECTIVE, PURPLE}, {SCE_ASM_STRING, ORANGE}, {SCE_ASM_CHARACTER, ORANGE}, {SCE_ASM_COMMENT, GREEN}, {SCE_ASM_COMMENTBLOCK, GREEN}, {SCE_ASM_NUMBER, NUM}, {-1, 0}};
static const Color HS_COLORS[] = {
    {SCE_HA_KEYWORD, BLUE}, {SCE_HA_STRING, ORANGE}, {SCE_HA_CHARACTER, ORANGE}, {SCE_HA_COMMENTLINE, GREEN}, {SCE_HA_COMMENTBLOCK, GREEN}, {SCE_HA_COMMENTBLOCK2, GREEN}, {SCE_HA_COMMENTBLOCK3, GREEN}, {SCE_HA_NUMBER, NUM}, {SCE_HA_CLASS, GOLD}, {SCE_HA_CAPITAL, CYAN}, {-1, 0}};
/* styles of the files colored here, without a lexer: CSV columns and log levels */
static const Color CSV_COLORS[] = {{1, BLUE}, {2, ORANGE}, {3, GREEN}, {4, PURPLE}, {5, GOLD}, {6, CYAN}, {-1, 0}};
static const Color LOG_COLORS[] = {{1, RAW_RGB(240, 100, 100)}, {2, GOLD}, {3, BLUE}, {4, GREEN}, {-1, 0}};

static const Lang LANGS[] = {
    {L".php", L"PHP", "hypertext", "abstract and array as break case catch class clone const continue declare default do echo else elseif empty enum extends false final finally fn for foreach function global goto if implements include instanceof interface isset list match namespace new null or print private protected public readonly require return static switch throw trait true try unset use var while yield", 4, PHP_COLORS},
    {L".sh", L"シェル", "bash", "if then else elif fi for while until do done case esac function in select return export local echo exit cd set unset source read shift", 0, SH_COLORS},
    {L".bash", L"シェル", "bash", "if then else elif fi for while until do done case esac function in select return export local echo exit cd set unset source read shift", 0, SH_COLORS},
    {L".rb", L"Ruby", "ruby", "alias and begin break case class def defined do else elsif end ensure false for if in module next nil not or redo rescue retry return self super then true undef unless until when while yield require attr_accessor puts", 0, RB_COLORS},
    {L".lua", L"Lua", "lua", "and break do else elseif end false for function goto if in local nil not or repeat return then true until while", 0, LUA_COLORS},
    {L".kt", L"Kotlin", "cpp", "as break class continue do else false for fun if in interface is null object package return super this throw true try typealias val var when while by catch constructor data enum finally import override private protected public sealed suspend", 0, C_COLORS},
    {L".kts", L"Kotlin", "cpp", "as break class continue do else false for fun if in interface is null object package return super this throw true try typealias val var when while by catch constructor data enum finally import override private protected public sealed suspend", 0, C_COLORS},
    {L".swift", L"Swift", "cpp", "as break case catch class continue default defer do else enum extension false for func guard if import in init inout is let nil private protocol public repeat return self static struct super switch throw throws true try var where while async await", 0, C_COLORS},
    {L".dart", L"Dart", "cpp", "abstract as assert async await break case catch class const continue default do else enum extends factory false final finally for get if implements import in is late library new null required return set static super switch this throw true try var void while with yield int double String bool", 0, C_COLORS},
    {L".vue", L"Vue", "hypertext", JS_WORDS, 1, HTML_COLORS},
    {L".svelte", L"Svelte", "hypertext", JS_WORDS, 1, HTML_COLORS},
    {L".astro", L"Astro", "hypertext", JS_WORDS, 1, HTML_COLORS},
    {L"Dockerfile", L"Dockerfile", "bash", "FROM RUN CMD LABEL EXPOSE ENV ADD COPY ENTRYPOINT VOLUME USER WORKDIR ARG ONBUILD STOPSIGNAL HEALTHCHECK SHELL MAINTAINER AS", 0, SH_COLORS},
    {L"Makefile", L"Makefile", "makefile", NULL, 0, MK_COLORS},
    {L".mk", L"Makefile", "makefile", NULL, 0, MK_COLORS},
    {L"CMakeLists.txt", L"CMake", "cmake", NULL, 0, CM_COLORS},
    {L".cmake", L"CMake", "cmake", NULL, 0, CM_COLORS},
    {L".env", L"環境設定", "props", NULL, 0, INI_COLORS},
    {L".gitignore", L"Git 設定", "props", NULL, 0, INI_COLORS},
    {L".properties", L"Properties", "props", NULL, 0, INI_COLORS},
    {L".r", L"R", "r", "if else repeat while function for in next break TRUE FALSE NULL NA Inf NaN library return", 0, R_COLORS},
    {L".pl", L"Perl", "perl", "my our local sub if elsif else unless while until for foreach do return use require package last next print die", 0, PL_COLORS},
    {L".pm", L"Perl", "perl", "my our local sub if elsif else unless while until for foreach do return use require package last next print die", 0, PL_COLORS},
    {L".zig", L"Zig", "zig", "const var fn pub return if else while for switch struct enum union error try catch defer errdefer comptime inline export extern test break continue orelse and or true false null undefined", 0, ZIG_COLORS},
    {L".asm", L"アセンブリ", "asm", "mov push pop add sub mul div inc dec cmp jmp je jne jz jnz call ret lea xor and or not shl shr int syscall nop", 0, ASM_COLORS},
    {L".s", L"アセンブリ", "asm", "mov push pop add sub mul div inc dec cmp jmp je jne jz jnz call ret lea xor and or not shl shr int syscall nop", 0, ASM_COLORS},
    {L".hs", L"Haskell", "haskell", "case class data default deriving do else if import in infix infixl infixr instance let module newtype of then type where", 0, HS_COLORS},
    {L".jsonl", L"JSON Lines", "json", "true false null", 0, JSON_COLORS},
    {L".ndjson", L"JSON Lines", "json", "true false null", 0, JSON_COLORS},
    {L".graphql", L"GraphQL", "bash", "query mutation subscription fragment on type interface union enum input scalar schema extend implements directive true false null", 0, SH_COLORS},
    {L".gql", L"GraphQL", "bash", "query mutation subscription fragment on type interface union enum input scalar schema extend implements directive true false null", 0, SH_COLORS},
    {L".proto", L"Protocol Buffers", "cpp", "syntax message enum service rpc returns import package option repeated optional required oneof map reserved int32 int64 uint32 uint64 bool string bytes float double true false", 0, C_COLORS},
    {L".csv", L"CSV", NULL, NULL, 0, CSV_COLORS},
    {L".tsv", L"TSV", NULL, NULL, 0, CSV_COLORS},
    {L".log", L"ログ", NULL, NULL, 0, LOG_COLORS},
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

    for (i = 0; i < ARRAYSIZE(LANGS); i++) /* an extension, or a whole file name */
    {
        const wchar_t *file = wcsrchr(path, L'\\'), *part = LANGS[i].ext[0] == L'.' ? ext : file ? file + 1 : path;
        if (part && !_wcsicmp(part, LANGS[i].ext))
        {
            lang = &LANGS[i];
            if (LANGS[i].ext[0] != L'.')
                break;
        }
    }
    RemovePropW(edit, L"PromStyle");

    SendMessageW(edit, SCI_STYLECLEARALL, 0, 0);
    SendMessageW(edit, SCI_STYLESETFORE, STYLE_LINENUMBER, RGB(133, 133, 133));
    SendMessageW(edit, SCI_STYLESETBACK, STYLE_LINENUMBER, RGB(18, 20, 24));
    /* indent guides: one colour for fore and back turns the dots into a solid line */
    SendMessageW(edit, SCI_STYLESETFORE, STYLE_INDENTGUIDE, RGB(58, 63, 75));
    SendMessageW(edit, SCI_STYLESETBACK, STYLE_INDENTGUIDE, RGB(58, 63, 75));
    /* Python blocks have no closing line: take the depth from the next line */
    SendMessageW(edit, SCI_SETINDENTATIONGUIDES,
                 lang && lang->lexer && !strcmp(lang->lexer, "python") ? SC_IV_LOOKFORWARD : SC_IV_LOOKBOTH, 0);
    SendMessageW(edit, SCI_SETILEXER, 0,
                 lang && !lang->lexer ? 0 : (LPARAM)create(lang ? lang->lexer : "null"));
    if (lang && !lang->lexer) /* colored by Lang_Style as it comes into view */
        SetPropW(edit, L"PromStyle", (HANDLE)(INT_PTR)(lang->colors == CSV_COLORS ? 1 : 2));
    if (lang)
    {
        if (lang->on)
            SendMessageW(edit, SCI_SETPROPERTY, (WPARAM)lang->on, (LPARAM) "1");
        if (lang->off)
            SendMessageW(edit, SCI_SETPROPERTY, (WPARAM)lang->off, (LPARAM) "0");
        if (lang->words)
            SendMessageW(edit, SCI_SETKEYWORDS, lang->wordSet, (LPARAM)lang->words);
        for (c = lang->colors; c->style >= 0; c++)
            SendMessageW(edit, SCI_STYLESETFORE, c->style, Theme_Color(c->color, 1));
        name = lang->name;
    }
    if (lang && !lang->lexer)
        SendMessageW(edit, SCI_COLOURISE, 0, -1);
    return name;
}
static void Paint(HWND edit, int length, int style)
{
    if (length > 0)
        SendMessageW(edit, SCI_SETSTYLING, length, style);
}

void Lang_Style(HWND edit, Sci_Position end)
{
    int kind = (int)(INT_PTR)GetPropW(edit, L"PromStyle");
    sptr_t line, last;
    if (!kind)
        return;
    line = SendMessageW(edit, SCI_LINEFROMPOSITION, SendMessageW(edit, SCI_GETENDSTYLED, 0, 0), 0);
    last = SendMessageW(edit, SCI_LINEFROMPOSITION, end, 0);
    SendMessageW(edit, SCI_STARTSTYLING, SendMessageW(edit, SCI_POSITIONFROMLINE, line, 0), 0);
    for (; line <= last; line++)
    {
        char text[4096];
        int n = (int)SendMessageW(edit, SCI_LINELENGTH, line, 0), i, from = 0, column = 0, quoted = 0;
        if (n >= (int)sizeof(text))
        {
            Paint(edit, n, 0);
            continue;
        }
        SendMessageW(edit, SCI_GETLINE, line, (LPARAM)text);
        text[n] = 0;
        if (kind == 2)
        {
            _strupr_s(text, sizeof(text));
            Paint(edit, n, strstr(text, "ERROR") || strstr(text, "FATAL") ? 1 : strstr(text, "WARN") ? 2
                           : strstr(text, "INFO") ? 3 : strstr(text, "DEBUG") ? 4 : 0);
            continue;
        }
        for (i = 0; i < n; i++)
        {
            if (text[i] == '"')
                quoted = !quoted;
            else if (!quoted && (text[i] == ',' || text[i] == '\t'))
            {
                Paint(edit, i - from, 1 + column++ % 6);
                Paint(edit, 1, 0);
                from = i + 1;
            }
        }
        Paint(edit, n - from, 1 + column % 6);
    }
}
