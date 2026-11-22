// Common MSVCRT/UCRT entry points. Guest va_list is a pointer to i386 stack words.
#include "xp_win32.h"
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define RET(x) ((uint32_t)(x))
#define S(i) ((const char*)P(i))
FN(c_malloc) { return GUEST(malloc(A(0))); }
FN(c_calloc) { return GUEST(calloc(A(0), A(1))); }
FN(c_realloc) { return GUEST(realloc(P(0), A(1))); }
FN(c_free) { free(P(0)); return 0; }
FN(c_memcpy) { return GUEST(memcpy(P(0), P(1), A(2))); }
FN(c_memmove) { return GUEST(memmove(P(0), P(1), A(2))); }
FN(c_memset) { return GUEST(memset(P(0), A(1), A(2))); }
FN(c_memcmp) { return RET(memcmp(P(0), P(1), A(2))); }
FN(c_memchr) { return GUEST(memchr(P(0), A(1), A(2))); }
FN(c_strlen) { return strlen(S(0)); }
FN(c_strnlen) { return strnlen(S(0), A(1)); }
FN(c_strcpy) { return GUEST(strcpy(P(0), S(1))); }
FN(c_strcat) { return GUEST(strcat(P(0), S(1))); }
FN(c_strncpy) { return GUEST(strncpy(P(0), S(1), A(2))); }
FN(c_strcmp) { return RET(strcmp(S(0), S(1))); }
FN(c_strncmp) { return RET(strncmp(S(0), S(1), A(2))); }
FN(c_stricmp) { return RET(strcasecmp(S(0), S(1))); }
FN(c_strnicmp) { return RET(strncasecmp(S(0), S(1), A(2))); }
FN(c_strchr) { return GUEST(strchr(S(0), A(1))); }
FN(c_strrchr) { return GUEST(strrchr(S(0), A(1))); }
FN(c_strstr) { return GUEST(strstr(S(0), S(1))); }
FN(c_strdup) { return GUEST(strdup(S(0))); }
FN(c_strerror) { return GUEST(strerror(A(0))); }
FN(c_atoi) { return RET(atoi(S(0))); }
FN(c_strtol) { return RET(strtol(S(0), P(1), A(2))); }
FN(c_strtoul) { return RET(strtoul(S(0), P(1), A(2))); }
FN(c_wcslen) { return xp_wlen(W(0)); }
FN(c_wcscpy) { return GUEST(memcpy(P(0), W(1), 2 * (xp_wlen(W(1)) + 1))); }
FN(c_wcscat) {
    memcpy((uint16_t*)P(0) + xp_wlen(W(0)), W(1), 2 * (xp_wlen(W(1)) + 1));
    return A(0);
}
FN(c_wcscmp) {
    const uint16_t *s = W(0), *t = W(1);
    while (*s && *s == *t) { ++s; ++t; }
    return RET(*s - *t);
}
FN(c_wcschr) {
    const uint16_t* s = W(0);
    uint16_t c = A(1);
    while (*s && *s != c) ++s;
    return *s == c ? GUEST(s) : 0;
}
FN(c_wcsdup) {
    size_t bytes = 2 * (xp_wlen(W(0)) + 1);
    void* out = malloc(bytes);
    if (out) memcpy(out, W(0), bytes);
    return GUEST(out);
}

FN(c_errno) { return GUEST(&errno); }
static const char c_locale[] = "C";
static int mb_cur_max = 1;
static struct {
    const char* text[10];
    unsigned char settings[8];
} c_locale_info = {{"." , "", "", "", "", "", "", "", "", ""}, {127,127,127,127,127,127,127,127}};
FN(c_localeconv) { return GUEST(&c_locale_info); }
FN(c_setlocale) { return !P(1) || !*S(1) || !strcmp(S(1), "C") ? GUEST(c_locale) : 0; }
FN(c_getmbcp) { return 0; }
FN(c_getmbcurmax) { return mb_cur_max; }
FN(c_tolower) { return RET(tolower(A(0))); }
FN(c_toupper) { return RET(toupper(A(0))); }
FN(c_towlower) { return xp_case(A(0), 0); }
FN(c_towupper) { return xp_case(A(0), 1); }

FN(c_abort) { xp_fail("plugin called CRT abort"); return 0; }
FN(c_exit) { xp_failf("plugin called CRT exit(%d)", (int32_t)A(0)); return 0; }
FN(c_amsg_exit) { xp_failf("plugin CRT startup error %u", A(0)); return 0; }
FN(c_assert) { xp_failf("plugin assertion: %s, %s:%u", S(0), S(1), A(2)); return 0; }

static uint32_t initterm(uint32_t* begin, uint32_t* end, int returns_status) {
    for (; begin < end; ++begin) {
        if (!*begin) continue;
        uint32_t result;
        if (!xp_callv(*begin, &result, 0, NULL)) return 1;
        if (returns_status && result) return result;
    }
    return 0;
}
FN(c_initterm) { return initterm(P(0), P(1), 0); }
FN(c_initterm_e) { return initterm(P(0), P(1), 1); }
FN(c_dllonexit) {
    uint32_t **first = P(1), **last = P(2);
    if (!first || !last || *last < *first) return 0;
    size_t count = *first ? *last - *first : 0;
    if (count >= SIZE_MAX / 4 - 1) return 0;
    uint32_t* p = realloc(*first, (count + 1) * sizeof *p);
    if (!p) return 0;
    p[count] = A(0);
    *first = p; *last = p + count + 1;
    return A(0);
}

enum { CRT_LOCKS = 64 };
static pthread_once_t crt_lock_once = PTHREAD_ONCE_INIT;
static pthread_mutex_t crt_locks[CRT_LOCKS];
static void init_crt_locks(void) {
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    for (unsigned i = 0; i < CRT_LOCKS; ++i) pthread_mutex_init(&crt_locks[i], &attr);
    pthread_mutexattr_destroy(&attr);
}
FN(c_lock) {
    pthread_once(&crt_lock_once, init_crt_locks);
    if (A(0) < CRT_LOCKS) pthread_mutex_lock(&crt_locks[A(0)]);
    else xp_fail("invalid MSVCRT lock index");
    return 0;
}
FN(c_unlock) {
    if (A(0) < CRT_LOCKS) pthread_mutex_unlock(&crt_locks[A(0)]);
    else xp_fail("invalid MSVCRT lock index");
    return 0;
}

// The exported 32-byte i386 FILE objects are only used as identities at the bridge.
static uint32_t iob[3][8] = {{[4] = 0}, {[4] = 1}, {[4] = 2}};
static FILE* stream(void* ptr) {
    if (ptr == iob[0]) return stdin;
    if (ptr == iob[1]) return stdout;
    if (ptr == iob[2]) return stderr;
    return ptr;
}
FN(c_iob_func) { return GUEST(iob); }
FN(c_acrt_iob_func) { return A(0) < 3 ? GUEST(iob[A(0)]) : 0; }
FN(c_fopen) {
    char* path = xp_path(S(0), 0);
    FILE* f = path ? fopen(path, S(1)) : NULL;
    free(path);
    return GUEST(f);
}
FN(c_wfopen) {
    char *path = xp_utf8(W(0)), *mode = xp_utf8(W(1));
    char* translated = path ? xp_path(path, 65001) : NULL;
    FILE* f = translated && mode ? fopen(translated, mode) : NULL;
    free(path); free(mode); free(translated);
    return GUEST(f);
}
FN(c_fclose) { return RET(fclose(stream(P(0)))); }
FN(c_fflush) { return RET(fflush(stream(P(0)))); }
FN(c_fread) { return fread(P(0), A(1), A(2), stream(P(3))); }
FN(c_fwrite) { return fwrite(P(0), A(1), A(2), stream(P(3))); }
FN(c_fseek) { return RET(fseek(stream(P(0)), (int32_t)A(1), A(2))); }
FN(c_ftell) { return RET(ftell(stream(P(0)))); }
FN(c_fgetc) { return RET(fgetc(stream(P(0)))); }
FN(c_fputc) { return RET(fputc(A(0), stream(P(1)))); }
FN(c_fgets) { return GUEST(fgets(P(0), A(1), stream(P(2)))); }
FN(c_fputs) { return RET(fputs(S(0), stream(P(1)))); }
FN(c_puts) { return RET(puts(S(0))); }
FN(c_feof) { return RET(feof(stream(P(0)))); }
FN(c_ferror) { return RET(ferror(stream(P(0)))); }
FN(c_read) { return RET(read(A(0), P(1), A(2))); }
FN(c_write) { return RET(write(A(0), P(1), A(2))); }
FN(c_close) { return RET(close(A(0))); }
FN(c_fileno) { return RET(fileno(stream(P(0)))); }

typedef struct { FILE* file; char* buffer; size_t cap, used; } print_sink;
static int emit(print_sink* s, const char* text, size_t n) {
    if (n > INT32_MAX - s->used) return 0;
    if (s->file) {
        if (fwrite(text, 1, n, s->file) != n) return 0;
    } else if (s->buffer && s->cap > s->used) {
        size_t room = s->cap - s->used;
        memcpy(s->buffer + s->used, text, n < room ? n : room);
    }
    s->used += n;
    return 1;
}

static int guest_format(print_sink* out, const char* format, const uint32_t* args) {
    if (!format) return -1;
    const char* p = format;
    while (*p) {
        size_t n = strcspn(p, "%");
        if (!emit(out, p, n)) return -1;
        p += n;
        if (!*p) break;
        if (*++p == '%') { if (!emit(out, p++, 1)) return -1; continue; }
        char fmt[64] = {'%'};
        size_t at = 1;
        while (*p && strchr("-+ #0", *p) && at < 8) fmt[at++] = *p++;
        for (unsigned field = 0; field < 2; ++field) {
            if (field && *p != '.') break;
            if (field) ++p;
            int width;
            if (*p == '*') { width = *args++; ++p; }
            else {
                char* end;
                unsigned long v = strtoul(p, &end, 10);
                if (!isdigit((unsigned char)*p)) { if (field) fmt[at++] = '.'; continue; }
                if (v > INT32_MAX) return -1;
                width = v;
                p = end;
            }
            if (field && width < 0) continue;
            at += snprintf(fmt + at, sizeof fmt - at, field ? ".%d" : "%d", width);
        }
        int bits = 32, wide = 0;
        if (!strncmp(p, "I64", 3) || !strncmp(p, "ll", 2)) { bits = 64; p += *p == 'I' ? 3 : 2; }
        else if (!strncmp(p, "I32", 3)) p += 3;
        else if (*p == 'h') { ++p; bits = 16; if (*p == 'h') { ++p; bits = 8; } }
        else if (*p && strchr("IlLztjw", *p)) { wide = *p == 'l' || *p == 'w'; if (*p == 'j') bits = 64; ++p; }
        char code = *p;
        if (!code) return -1;
        ++p;
        char local[128], *rendered = local, *converted = NULL;
        int length;
        enum { SIGNED, UNSIGNED, DOUBLE, STRING, PTR, CHAR } kind;
        uint64_t integer = 0;
        double floating = 0;
        const char* string = NULL;
        if (strchr("diouxX", code)) {
            kind = code == 'd' || code == 'i' ? SIGNED : UNSIGNED;
            uint32_t lo = *args++;
            integer = lo;
            if (bits == 64) integer |= (uint64_t)*args++ << 32;
            else if (kind == SIGNED) integer = bits == 8 ? (int8_t)lo : bits == 16 ? (int16_t)lo : (int32_t)lo;
            else if (bits == 8) integer = (uint8_t)lo;
            else if (bits == 16) integer = (uint16_t)lo;
            fmt[at++] = 'l'; fmt[at++] = 'l';
        } else if (strchr("fFeEgGaA", code)) {
            kind = DOUBLE;
            memcpy(&floating, args, 8);
            args += 2;
        } else if (code == 's' || code == 'S') {
            kind = STRING;
            string = (const char*)(uintptr_t)*args++;
            if (string && (wide || code == 'S')) string = converted = xp_utf8((const uint16_t*)string);
            if (!string) string = "(null)";
            code = 's';
        } else if (code == 'p') { kind = PTR; integer = *args++; }
        else if (code == 'c' || code == 'C') { kind = CHAR; integer = *args++; code = 'c'; }
        else return -1;
        fmt[at++] = code; fmt[at] = 0;
        for (size_t cap = sizeof local;; cap = length + 1) {
            switch (kind) {
            case SIGNED: length = snprintf(rendered, cap, fmt, (long long)integer); break;
            case UNSIGNED: length = snprintf(rendered, cap, fmt, (unsigned long long)integer); break;
            case DOUBLE: length = snprintf(rendered, cap, fmt, floating); break;
            case STRING: length = snprintf(rendered, cap, fmt, string); break;
            case PTR: length = snprintf(rendered, cap, fmt, (void*)(uintptr_t)integer); break;
            case CHAR: length = snprintf(rendered, cap, fmt, (int)integer); break;
            }
            if (length < 0 || (size_t)length < cap || rendered != local) break;
            rendered = malloc((size_t)length + 1);
            if (!rendered) { length = -1; break; }
        }
        int ok = rendered && length >= 0 && emit(out, rendered, length);
        if (rendered != local) free(rendered);
        free(converted);
        if (!ok) return -1;
    }
    return out->used;
}

static uint32_t print_buffer(char* s, size_t n, const char* fmt, const uint32_t* args, int legacy) {
    print_sink out = {.buffer = s, .cap = n ? n - !legacy : 0};
    int result = guest_format(&out, fmt, args);
    if (s && n && (!legacy || out.used < n)) s[out.used < n ? out.used : n - 1] = 0;
    if (result >= 0 && legacy && (size_t)result > n) return UINT32_MAX;
    return RET(result);
}
FN(c_sprintf) { return print_buffer(P(0), SIZE_MAX, S(1), args + 2, 0); }
FN(c_snprintf) { return print_buffer(P(0), A(1), S(2), args + 3, 1); }
FN(c_vsnprintf) { return print_buffer(P(0), A(1), S(2), P(3), 1); }
FN(c_printf) { print_sink out = {.file = stdout}; return RET(guest_format(&out, S(0), args + 1)); }
FN(c_fprintf) { print_sink out = {.file = stream(P(0))}; return RET(guest_format(&out, S(1), args + 2)); }
FN(c_vfprintf) { print_sink out = {.file = stream(P(0))}; return RET(guest_format(&out, S(1), P(2))); }

static double double_arg(const uint32_t* args, unsigned i) {
    double d;
    memcpy(&d, args + i, 8);
    return d;
}
#define MATH1(name) FN(c_##name) { xp_return_double(name(double_arg(args, 0))); return 0; }
#define MATH2(name) FN(c_##name) { xp_return_double(name(double_arg(args, 0), double_arg(args, 2))); return 0; }
MATH1(sqrt)
MATH1(sin)
MATH1(cos)
MATH1(tan)
MATH1(floor)
MATH1(ceil)
MATH1(exp)
MATH1(log)
MATH1(log10)
MATH1(fabs)
MATH2(pow)
MATH2(fmod)
MATH2(atan2)
FN(c_atof) { xp_return_double(atof(S(0))); return 0; }
FN(c_strtod) { xp_return_double(strtod(S(0), P(1))); return 0; }
FN(c_rand) { return rand(); }
FN(c_srand) { srand(A(0)); return 0; }

#define DATA(name, symbol) {#name, NULL, 0, XP_CDECL, (uintptr_t)&symbol}
#define ENTRY(name, n) CRT(name, c_##name, n)
xp_win_api xp_crt_api[] = {
    ENTRY(malloc, 1), ENTRY(calloc, 2), ENTRY(realloc, 2), ENTRY(free, 1), ENTRY(memcpy, 3), ENTRY(memmove, 3),
    ENTRY(memset, 3), ENTRY(memcmp, 3), ENTRY(memchr, 3), ENTRY(strlen, 1), ENTRY(strnlen, 2), ENTRY(strcpy, 2),
    ENTRY(strcat, 2), ENTRY(strncpy, 3), ENTRY(strcmp, 2), ENTRY(strncmp, 3), CRT(_stricmp, c_stricmp, 2),
    CRT(_strnicmp, c_strnicmp, 3), ENTRY(strchr, 2), ENTRY(strrchr, 2), ENTRY(strstr, 2), CRT(_strdup, c_strdup, 1),
    ENTRY(atoi, 1), ENTRY(strtol, 3), ENTRY(strtoul, 3), ENTRY(strtod, 2), ENTRY(atof, 1), ENTRY(strerror, 1),
    ENTRY(wcslen, 1), ENTRY(wcscpy, 2), ENTRY(wcscat, 2), ENTRY(wcscmp, 2), ENTRY(wcschr, 2),
    CRT(_wcsdup, c_wcsdup, 1), ENTRY(tolower, 1), ENTRY(toupper, 1), ENTRY(towlower, 1), ENTRY(towupper, 1),
    CRT(_errno, c_errno, 0), ENTRY(localeconv, 0), ENTRY(setlocale, 2), CRT(_getmbcp, c_getmbcp, 0),
    CRT(___mb_cur_max_func, c_getmbcurmax, 0), DATA(__mb_cur_max, mb_cur_max), DATA(_iob, iob),
    CRT(__iob_func, c_iob_func, 0), CRT(__acrt_iob_func, c_acrt_iob_func, 1),
    ENTRY(abort, 0), ENTRY(exit, 1), CRT(_exit, c_exit, 1), CRT(_amsg_exit, c_amsg_exit, 1),
    CRT(_assert, c_assert, 3), CRT(_initterm, c_initterm, 2), CRT(_initterm_e, c_initterm_e, 2),
    CRT(__dllonexit, c_dllonexit, 3), CRT(_lock, c_lock, 1), CRT(_unlock, c_unlock, 1),
    ENTRY(fopen, 2), CRT(_wfopen, c_wfopen, 2), ENTRY(fclose, 1), ENTRY(fflush, 1),
    ENTRY(fread, 4), ENTRY(fwrite, 4), ENTRY(fseek, 3), ENTRY(ftell, 1), ENTRY(fgetc, 1), ENTRY(fputc, 2),
    ENTRY(fgets, 3), ENTRY(fputs, 2), ENTRY(puts, 1), ENTRY(feof, 1), ENTRY(ferror, 1),
    CRT(_read, c_read, 3), CRT(_write, c_write, 3), CRT(_close, c_close, 1), CRT(_fileno, c_fileno, 1),
    ENTRY(sprintf, 2), CRT(_snprintf, c_snprintf, 3), CRT(_vsnprintf, c_vsnprintf, 4),
    ENTRY(printf, 1), ENTRY(fprintf, 2), ENTRY(vfprintf, 3),
    ENTRY(sqrt, 2), ENTRY(sin, 2), ENTRY(cos, 2), ENTRY(tan, 2), ENTRY(floor, 2), ENTRY(ceil, 2), ENTRY(exp, 2),
    ENTRY(log, 2), ENTRY(log10, 2), ENTRY(fabs, 2), ENTRY(pow, 4), ENTRY(fmod, 4), ENTRY(atan2, 4),
    ENTRY(rand, 0), ENTRY(srand, 1), END
};
