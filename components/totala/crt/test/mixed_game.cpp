// SPDX-License-Identifier: MIT
//
// The boundary test, game side. Compiled as the game is: clang, Microsoft
// C++ ABI, __stdcall by default, no system header but the port's C headers
// (components/totala/crt/include). It calls a spread of runtime functions
// through those headers; mixed_main.c links it with the native runtime.
#pragma pack(1)
#include <ctype.h>
#include <direct.h>
#include <float.h>
#include <io.h>
#include <malloc.h>
#include <math.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#pragma pack()

static int g_failures;
static int g_exitOrder[4];
static int g_exitCount;

static void Check(int ok, const char* what)
{
    if (!ok) {
        g_failures++;
        printf("FAIL (game side) %s\n", what);
    }
}

// A callback that the native qsort calls: it must be __cdecl.
static int __cdecl CompareInts(const void* a, const void* b)
{
    int x = *(const int*)a, y = *(const int*)b;
    return x < y ? -1 : x > y;
}

static void __cdecl ExitHandlerOne(void) { g_exitOrder[g_exitCount++] = 1; }
static void __cdecl ExitHandlerTwo(void) { g_exitOrder[g_exitCount++] = 2; }

// A variadic function of the game that hands its va_list to the runtime.
static int __cdecl FormatInto(char* out, const char* format, ...)
{
    va_list args;
    va_start(args, format);
    int n = vsprintf(out, format, args);
    va_end(args);
    return n;
}

static jmp_buf g_jump;

static void __stdcall JumpBack(int depth)
{
    char pad[64];
    memset(pad, depth, sizeof pad);
    if (depth > 0)
        JumpBack(depth - 1);
    else
        longjmp(g_jump, 42);
}

// The game packs its own structs; the runtime's structs keep their layout.
#pragma pack(push, 1)
struct Layout {
    char tag;
    struct tm when;
    struct _stat st;
    struct _finddata_t find;
    div_t d;
};
#pragma pack(pop)

extern "C" int __cdecl mixed_exit_order(int index)
{
    return index < g_exitCount ? g_exitOrder[index] : 0;
}

extern "C" int __cdecl mixed_entry(void)
{
    char text[256];

    // sprintf with an int, a double, a 64-bit integer and a string after it.
    __int64 big = 0x0123456789abcdefLL;
    int n = sprintf(text, "%d %.3f %I64x %s %c", -7, 3.14159, big, "tail", 'z');
    Check(n == 31 && strcmp(text, "-7 3.142 123456789abcdef tail z") == 0, "sprintf");
    Check(strlen(text) == 31, "strlen");
    n = sprintf(text, "%5.1f|%-6d|%06.2f|%u", 2.25, 12, -1.5, 4000000000u);
    Check(strcmp(text, "  2.3|12    |-01.50|4000000000") == 0, "sprintf widths");
    Check(FormatInto(text, "%s=%d %g", "k", 5, 0.5) == 7 && strcmp(text, "k=5 0.5") == 0, "vsprintf");
    memset(text, '#', 8);
    Check(_snprintf(text, 4, "%d", 123456) == -1 && memcmp(text, "1234####", 8) == 0, "_snprintf");

    // Text to numbers, with doubles coming back across the boundary.
    int a = 0, b = 0;
    float f = 0;
    char word[16];
    Check(sscanf("10 0x20 2.5 word", "%d %i %f %s", &a, &b, &f, word) == 4 && a == 10 && b == 32
          && f == 2.5f && strcmp(word, "word") == 0, "sscanf");
    Check(atof("1.25e2") == 125.0 && atoi(" -42x") == -42 && strtoul("ff", NULL, 16) == 255, "atof atoi strtoul");
    Check(sqrt(2.25) == 1.5 && _hypot(3.0, 4.0) == 5.0 && floor(-0.5) == -1.0 && fabs(-2.0) == 2.0, "math");
    Check(sqrtf(16.0f) == 4.0f && abs(-3) == 3, "sqrtf abs");
    Check(_itoa(-255, text, 16) == text && strcmp(text, "ffffff01") == 0, "_itoa");

    // The heap.
    char* block = (char*)malloc(100);
    Check(block != NULL && ((size_t)block & 7) == 0 && _msize(block) == 100, "malloc _msize");
    strcpy(block, "heap text");
    block = (char*)realloc(block, 5000);
    Check(block != NULL && _msize(block) == 5000 && strcmp(block, "heap text") == 0, "realloc");
    free(block);
    char* stack = (char*)_alloca(32);
    strcpy(stack, "on the stack");
    Check(strcmp(stack, "on the stack") == 0, "_alloca");

    // Strings.
    Check(_strcmpi("Hello", "hELLO") == 0 && _strnicmp("abcX", "ABCy", 3) == 0 && _stricmp("a", "B") < 0, "_strcmpi");
    strcpy(text, "MiXeD");
    Check(strcmp(_strlwr(text), "mixed") == 0 && strcmp(_strupr(text), "MIXED") == 0, "_strlwr _strupr");
    strcpy(text, "a,b;;c");
    char* tok = strtok(text, ",;");
    int tokens = 0;
    while (tok != NULL) {
        tokens++;
        tok = strtok(NULL, ",;");
    }
    Check(tokens == 3, "strtok");
    Check(toupper('q') == 'Q' && tolower('Q') == 'q' && isdigit('7') && !isalpha('7') && isspace(' '), "ctype");

    // qsort calls back into the game.
    int values[9] = {5, 3, 9, 1, 8, 2, 7, 4, 6};
    qsort(values, 9, sizeof(int), CompareInts);
    int sorted = 1;
    for (int i = 0; i < 9; i++)
        sorted &= values[i] == i + 1;
    Check(sorted, "qsort");
    srand(1);
    Check(rand() == 41 && rand() == 18467 && rand() == 6334, "rand");

    // Files: a game path with backslashes, written and read back.
    FILE* out = fopen("MIXED\\Test.DAT", "wb");
    Check(out != NULL, "fopen wb");
    if (out != NULL) {
        Check(fwrite("0123456789", 1, 10, out) == 10, "fwrite");
        Check(fprintf(out, "%s:%d", "n", 77) == 4, "fprintf");
        Check(fclose(out) == 0, "fclose");
    }
    FILE* in = fopen("mixed/test.dat", "rb");
    Check(in != NULL, "fopen rb");
    if (in != NULL) {
        char data[32];
        memset(data, 0, sizeof data);
        Check(fseek(in, 0, SEEK_END) == 0 && ftell(in) == 14, "fseek ftell");
        rewind(in);
        Check(fread(data, 1, sizeof data, in) == 14 && strcmp(data, "0123456789n:77") == 0, "fread");
        Check(_filelength(_fileno(in)) == 14, "_filelength");
        fclose(in);
    }
    struct _stat st;
    Check(_stat("mixed\\test.dat", &st) == 0 && st.st_size == 14 && (st.st_mode & _S_IFREG), "_stat");
    struct _finddata_t find;
    long handle = _findfirst("MIXED\\*.dat", &find);
    Check(handle > 0 && _strcmpi(find.name, "test.dat") == 0 && find.size == 14 && !(find.attrib & _A_SUBDIR), "_findfirst");
    Check(_findnext(handle, &find) == -1 && _findclose(handle) == 0, "_findnext _findclose");
    char cwd[_MAX_PATH];
    Check(_getcwd(cwd, sizeof cwd) == cwd && strcmp(cwd, "C:\\TA") == 0 && _getdrive() == 3, "_getcwd");
    Check(remove("mixed\\test.dat") == 0 && fopen("mixed\\test.dat", "rb") == NULL, "remove");
    char drive[_MAX_DRIVE], dir[_MAX_DIR], fname[_MAX_FNAME], ext[_MAX_EXT];
    _splitpath("C:\\TA\\totala.exe", drive, dir, fname, ext);
    Check(strcmp(drive, "C:") == 0 && strcmp(dir, "\\TA\\") == 0 && strcmp(fname, "totala") == 0
          && strcmp(ext, ".exe") == 0, "_splitpath");
    fputs("", stdout);
    Check(stdout != NULL && stderr != NULL && stdout != stderr, "stdout stderr");

    // The floating-point control word.
    Check(_control87(0, 0) == 0x9001f, "_control87");
    _controlfp(0, _EM_ZERODIVIDE | _EM_INVALID);
    Check(_controlfp(_EM_ZERODIVIDE | _EM_INVALID, _EM_ZERODIVIDE | _EM_INVALID) == 0x9001f, "_controlfp");

    // Time: a struct that the native side fills.
    time_t when = 86400;
    struct tm* parts = gmtime(&when);
    Check(parts != NULL && parts->tm_year == 70 && parts->tm_mday == 2 && parts->tm_wday == 5, "gmtime");
    Check(time(NULL) > 1700000000 && strncmp(asctime(parts), "Fri Jan 02", 10) == 0, "time asctime");

    // setjmp is a direct call to the platform; longjmp comes back here.
    volatile int stage = 1;
    int jumped = setjmp(g_jump);
    if (jumped == 0) {
        stage = 2;
        JumpBack(3);
        stage = 3;
    }
    Check(jumped == 42 && stage == 2, "setjmp longjmp");

    // Layouts: the headers were included under a packing of 1.
    Check(sizeof(struct tm) == 36 && sizeof(struct _stat) == 36 && sizeof(struct _finddata_t) == 0x118, "struct sizes");
    Check(offsetof(struct _stat, st_rdev) == 16 && offsetof(struct _finddata_t, name) == 0x14, "member offsets");
    Check(offsetof(Layout, when) == 1 && sizeof(Layout) == 1 + 36 + 36 + 0x118 + 8, "packed struct of the game");
    Check(sizeof(jmp_buf) >= 320 && sizeof(div_t) == 8 && sizeof(time_t) == 4 && sizeof(size_t) == 4, "type sizes");
    div_t q = div(17, 5);
    Check(q.quot == 3 && q.rem == 2 && __max(2, 3) == 3 && __min(2, 3) == 2, "div __max");

    // Handlers that the native side runs later, the last one first.
    Check(atexit(ExitHandlerOne) == 0 && atexit(ExitHandlerTwo) == 0, "atexit");
    return g_failures;
}
