// UTF-16 guest NLS and Windows code pages. The same table and UTF-8 decoder run on all hosts.
#include "xp_win32.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xp_nls_tables.h"

#define COUNT(a) (sizeof(a) / sizeof(*(a)))
enum { ACP = 1252, OEMCP = 437, UTF8 = 65001 };
static uint16_t default_langid = 0x0409;
void xp_set_default_langid(uint16_t langid) { default_langid = langid ? langid : 0x0409; }

static uint32_t resolve_locale(uint32_t lcid) {
    return !lcid || lcid == 0x400 || lcid == 0x800 ? default_langid : lcid;
}
size_t xp_wlen(const uint16_t* s) { const uint16_t* end = s; while (*end) ++end; return end - s; }

static uint32_t codepage(uint32_t cp) {
    switch (cp) {
    case 0: case 3: return ACP;
    case 1: return OEMCP;
    case 437: case 932: case 936: case 1252: case UTF8: return cp;
    default: return 0;
    }
}

static int dbcs_lead(uint32_t cp, unsigned b) {
    if (cp == 932) return (b >= 0x81 && b <= 0x9f) || (b >= 0xe0 && b <= 0xfc);
    return cp == 936 && b >= 0x81 && b <= 0xfe;
}

static unsigned dbcs_trails(uint32_t cp) { return cp == 932 ? 188 : 190; }

static uint32_t decode_utf8(const unsigned char* s, int left, int* count) {
    uint32_t c = s[0];
    if (c < 0x80) return c;
    if (c < 0xc2 || c > 0xf4) return UINT32_MAX;
    unsigned len = c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
    unsigned min = c == 0xe0 ? 0xa0 : c == 0xf0 ? 0x90 : 0x80;
    unsigned max = c == 0xed ? 0x9f : c == 0xf4 ? 0x8f : 0xbf;
    c &= (1 << (7 - len)) - 1;
    for (unsigned i = 1; i < len; ++i) {
        if ((unsigned)left <= i || s[i] < min || s[i] > max) return UINT32_MAX;
        min = 0x80; max = 0xbf;
        c = (c << 6) | (s[i] & 0x3f);
        ++*count;
    }
    return c;
}

static uint32_t decode_byte(uint32_t cp, const unsigned char* s, int left, int* count) {
    unsigned a = s[0];
    if (a < 128) return a;
    if (cp == UTF8) return decode_utf8(s, left, count);
    if (cp == ACP || cp == OEMCP) return (cp == ACP ? cp1252 : cp437)[a - 128];
    if (cp == 936 && a == 0x80) return 0x20ac;
    if (cp == 932) {
        if (a >= 0xa1 && a <= 0xdf) return 0xff61 + a - 0xa1;
        if (a == 0x80) return 0x80;
        if (a == 0xa0) return 0xf8f0;
        if (a >= 0xfd) return 0xf8f1 + a - 0xfd;
    }
    if (left < 2 || !dbcs_lead(cp, a)) return UINT32_MAX;
    unsigned b = s[1];
    if (b < 0x40 || b == 0x7f || b > (cp == 932 ? 0xfc : 0xfe)) return UINT32_MAX;
    unsigned row = cp == 932 && a >= 0xe0 ? a - 0xe0 + 31 : a - 0x81;
    unsigned col = b - 0x40 - (b > 0x7f);
    unsigned c = (cp == 932 ? cp932_decode : cp936_decode)[row * dbcs_trails(cp) + col];
    if (c) ++*count;
    return c ? c : UINT32_MAX;
}

static int decode_string(uint32_t cp, uint32_t flags, const char* src, int len, uint16_t* dst) {
    int n = 0;
    for (int at = 0; at < len;) {
        int consumed = 1;
        uint32_t c = decode_byte(cp, (const unsigned char*)src + at, len - at, &consumed);
        at += consumed;
        if (c == UINT32_MAX) {
            if (flags & 8) return xp_error(WIN_NO_UNICODE_TRANSLATION, 0);
            c = 0xfffd;
        }
        if (n >= INT_MAX - 1) return xp_error(WIN_INSUFFICIENT_BUFFER, 0);
        if (c <= 0xffff) { if (dst) dst[n] = c; ++n; }
        else {
            c -= 0x10000;
            if (dst) { dst[n] = 0xd800 | (c >> 10); dst[n + 1] = 0xdc00 | (c & 0x3ff); }
            n += 2;
        }
    }
    return n;
}

int xp_to_wide(uint32_t cp, uint32_t flags, const char* src, int len, uint16_t* dst, int cap) {
    cp = codepage(cp);
    if (!cp || !src || len < -1 || !len || cap < 0 || (cap && !dst) || src == (void*)dst)
        return xp_error(WIN_INVALID_PARAMETER, 0);
    if (flags & ~(cp == UTF8 ? 8u : 9u)) return xp_error(1004, 0); // ERROR_INVALID_FLAGS
    if (len == -1) len = strlen(src) + 1;
    int n = decode_string(cp, flags, src, len, NULL);
    if (!cap || !n) return n;
    if (n > cap) return xp_error(WIN_INSUFFICIENT_BUFFER, 0);
    return decode_string(cp, flags, src, len, dst);
}

static unsigned encode_utf8(uint32_t c, char out[4]) {
    if (c < 0x80) { out[0] = c; return 1; }
    unsigned n = c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    for (unsigned j = n - 1; j; --j) { out[j] = 0x80 | (c & 0x3f); c >>= 6; }
    out[0] = (0xf00u >> n) | c;
    return n;
}

static unsigned encode_legacy(uint32_t cp, uint32_t c, char out[4]) {
    if (c < 128) { out[0] = c; return 1; }
    if (cp == ACP || cp == OEMCP) {
        const uint16_t* table = cp == ACP ? cp1252 : cp437;
        for (unsigned i = 0; i < 128; ++i) if (table[i] == c) { out[0] = i + 128; return 1; }
        return 0;
    }
    if (cp == 932) {
        if (c >= 0xff61 && c <= 0xff9f) { out[0] = 0xa1 + c - 0xff61; return 1; }
        if (c == 0x80) { out[0] = 0x80; return 1; }
        if (c == 0xf8f0) { out[0] = 0xa0; return 1; }
        if (c >= 0xf8f1 && c <= 0xf8f3) { out[0] = 0xfd + c - 0xf8f1; return 1; }
    }
    if (cp == 936 && c == 0x20ac) { out[0] = 0x80; return 1; }
    const uint16_t* table = cp == 932 ? cp932_decode : cp936_decode;
    const uint16_t* inverse = cp == 932 ? cp932_encode : cp936_encode;
    unsigned left = 0, right = cp == 932 ? COUNT(cp932_encode) : COUNT(cp936_encode);
    while (left < right) {
        unsigned m = (left + right) / 2, i = inverse[m];
        if (table[i] < c) left = m + 1;
        else if (table[i] > c) right = m;
        else {
            unsigned row = i / dbcs_trails(cp), col = i % dbcs_trails(cp);
            out[0] = cp == 932 && row >= 31 ? row - 31 + 0xe0 : row + 0x81;
            out[1] = col + 0x40 + (col >= 0x3f);
            return 2;
        }
    }
    return 0;
}

static uint32_t utf16_char(const uint16_t* src, int len, int* at) {
    uint32_t c = src[(*at)++];
    if (c < 0xd800 || c > 0xdfff) return c;
    if (c < 0xdc00 && *at < len && src[*at] >= 0xdc00 && src[*at] <= 0xdfff)
        return 0x10000 + ((c - 0xd800) << 10) + (src[(*at)++] - 0xdc00);
    return UINT32_MAX;
}

static int encode_string(uint32_t cp, uint32_t flags, const uint16_t* src, int len, char* dst,
                         const char* fallback, int32_t* substituted) {
    unsigned n = 0;
    for (int at = 0; at < len;) {
        uint32_t c = utf16_char(src, len, &at);
        char out[4];
        unsigned size;
        if (cp == UTF8) {
            if (c == UINT32_MAX && (flags & 0x80)) return xp_error(WIN_NO_UNICODE_TRANSLATION, 0);
            size = encode_utf8(c == UINT32_MAX ? 0xfffd : c, out);
        } else {
            size = c == UINT32_MAX ? 0 : encode_legacy(cp, c, out);
            if (!size) {
                if (substituted) *substituted = 1;
                out[0] = fallback ? *fallback : '?';
                size = fallback && dbcs_lead(cp, (uint8_t)out[0]) ? 2 : 1;
                if (size == 2) out[1] = fallback[1];
            }
        }
        if (n > INT_MAX - size) return xp_error(WIN_INSUFFICIENT_BUFFER, 0);
        if (dst) memcpy(dst + n, out, size);
        n += size;
    }
    return n;
}

int xp_from_wide(uint32_t cp, uint32_t flags, const uint16_t* src, int len, char* dst, int cap,
                 const char* fallback, int32_t* substituted) {
    cp = codepage(cp);
    if (!cp || !src || len < -1 || !len || cap < 0 || (cap && !dst) || (void*)src == dst ||
        (cp == UTF8 && (fallback || substituted))) return xp_error(WIN_INVALID_PARAMETER, 0);
    if (flags & ~(cp == UTF8 ? 0x80u : 0x400u)) return xp_error(1004, 0);
    if (len == -1) len = xp_wlen(src) + 1;
    int32_t used = 0;
    int n = encode_string(cp, flags, src, len, NULL, fallback, &used);
    if (!n || (cap && n > cap)) return n ? xp_error(WIN_INSUFFICIENT_BUFFER, 0) : 0;
    if (substituted) *substituted = used;
    return cap ? encode_string(cp, flags, src, len, dst, fallback, NULL) : n;
}

char* xp_utf8(const uint16_t* name) {
    int n = xp_from_wide(UTF8, 0x80, name, -1, NULL, 0, NULL, NULL);
    if (!n) return NULL;
    char* path = malloc(n);
    if (!path) { xp_set_error(WIN_NOT_ENOUGH_MEMORY); return NULL; }
    xp_from_wide(UTF8, 0x80, name, -1, path, n, NULL, NULL);
    return path;
}

uint16_t* xp_widen(uint32_t cp, const char* name, int len, int* nout) {
    int n = xp_to_wide(cp, 0, name, len, NULL, 0);
    if (!n || (size_t)n > SIZE_MAX / sizeof(uint16_t)) return NULL;
    uint16_t* text = malloc(n * sizeof *text);
    if (!text) { xp_set_error(WIN_NOT_ENOUGH_MEMORY); return NULL; }
    xp_to_wide(cp, 0, name, len, text, n);
    if (nout) *nout = n;
    return text;
}

FN(MultiByteToWideChar) { return xp_to_wide(A(0), A(1), P(2), A(3), P(4), A(5)); }
FN(WideCharToMultiByte) { return xp_from_wide(A(0), A(1), P(2), A(3), P(4), A(5), P(6), P(7)); }
FN(GetACP) { return ACP; }
FN(GetOEMCP) { return OEMCP; }
FN(IsValidCodePage) { return A(0) > 3 && codepage(A(0)); }
FN(IsDBCSLeadByteEx) { return dbcs_lead(codepage(A(0)), A(1) & 0xff); }
FN(IsDBCSLeadByte) { return dbcs_lead(ACP, A(0) & 0xff); }

FN(GetCPInfo) {
    uint32_t cp = codepage(A(0));
    if (!cp || !P(1)) return xp_error(WIN_INVALID_PARAMETER, 0);
    uint8_t* out = P(1);
    memset(out, 0, 20);
    out[0] = cp == UTF8 ? 4 : cp == 932 || cp == 936 ? 2 : 1;
    out[4] = '?';
    if (cp == 932) memcpy(out + 6, "\x81\x9f\xe0\xfc", 4);
    if (cp == 936) memcpy(out + 6, "\x81\xfe", 2);
    return 1;
}

static uint16_t char_type(uint16_t c, unsigned type) {
    unsigned lo = 0, hi = COUNT(character_types) / 4;
    while (lo + 1 < hi) {
        unsigned i = (lo + hi) / 2;
        if (character_types[4 * i] > c) hi = i;
        else lo = i;
    }
    return character_types[4 * lo + type];
}

uint16_t xp_case(uint16_t ch, int upper) {
    const uint16_t* table = upper ? upper_pairs : lower_pairs;
    unsigned lo = 0, hi = (upper ? COUNT(upper_pairs) : COUNT(lower_pairs)) / 2;
    while (lo < hi) {
        unsigned i = (lo + hi) / 2;
        if (table[2 * i] < ch) lo = i + 1;
        else if (table[2 * i] > ch) hi = i;
        else return table[2 * i + 1];
    }
    return ch;
}

FN(GetStringTypeW) {
    int len = A(2);
    unsigned type = A(0);
    if ((type != 1 && type != 2 && type != 4) || !P(1) || !P(3) || len < -1 || !len)
        return xp_error(WIN_INVALID_PARAMETER, 0);
    if (type == 4) type = 3; // CT_CTYPE3 occupies the third table column.
    if (len == -1) len = xp_wlen(P(1)) + 1;
    for (int i = 0; i < len; ++i) ((uint16_t*)P(3))[i] = char_type(W(1)[i], type);
    return 1;
}

static uint32_t locale_cp(uint32_t lcid) {
    switch (resolve_locale(lcid) & 0x3ff) {
    case 0x11: return 932;
    case 0x04: return 936;
    default: return ACP;
    }
}

FN(GetStringTypeA) {
    int n;
    uint16_t* text = xp_widen(locale_cp(A(0)), P(2), A(3), &n);
    if (!text) return 0;
    uint32_t a[] = {A(1), GUEST(text), n, A(4)};
    uint32_t ok = GetStringTypeW(a, NULL);
    free(text);
    return ok;
}

enum { IGNORECASE = 1, IGNORENONSPACE = 2, IGNORESYMBOLS = 4, IGNOREWIDTH = 0x20000,
       IGNOREKANA = 0x10000, SORTKEY = 0x400, LOWERCASE = 0x100, UPPERCASE = 0x200,
       NLS_FLAGS = IGNORECASE | IGNORENONSPACE | IGNORESYMBOLS | IGNOREWIDTH | IGNOREKANA | 0x1000 };

static uint16_t fold(uint16_t ch, uint32_t flags) {
    if (flags & IGNOREWIDTH) {
        if (ch >= 0xff01 && ch <= 0xff5e) ch -= 0xfee0;
        else if (ch == 0x3000) ch = ' ';
    }
    if ((flags & IGNOREKANA) && ch >= 0x30a1 && ch <= 0x30f6) ch -= 0x60;
    return xp_case(ch, 0);
}

static uint32_t sort_char(const uint16_t* s, int n, int* at, uint32_t flags) {
    while (*at < n) {
        uint16_t c = s[(*at)++];
        if ((flags & IGNORENONSPACE) && (char_type(c, 3) & 7)) continue;
        if ((flags & IGNORESYMBOLS) && (char_type(c, 3) & 8 || char_type(c, 1) & 0x18)) continue;
        uint16_t primary = fold(c, flags);
        return ((uint32_t)primary << 8 | (!(flags & IGNORECASE) && xp_case(c, 0) != c)) + 1;
    }
    return 0;
}

static uint32_t compare(uint32_t flags, const uint16_t* s, int n, const uint16_t* t, int m) {
    if (!s || !t || n < -1 || m < -1) return xp_error(WIN_INVALID_PARAMETER, 0);
    if (flags & ~NLS_FLAGS) return xp_error(1004, 0);
    if (n == -1) n = xp_wlen(s);
    if (m == -1) m = xp_wlen(t);
    int i = 0, j = 0;
    for (;;) {
        uint32_t a = sort_char(s, n, &i, flags), b = sort_char(t, m, &j, flags);
        if (a != b) return a < b ? 1 : 3;
        if (!a) return 2;
    }
}

FN(CompareStringW) { return compare(A(1), W(2), A(3), W(4), A(5)); }
FN(CompareStringOrdinal) {
    int n = A(1), m = A(3);
    if (!P(0) || !P(2) || n < -1 || m < -1) return xp_error(WIN_INVALID_PARAMETER, 0);
    if (n == -1) n = xp_wlen(W(0));
    if (m == -1) m = xp_wlen(W(2));
    for (int i = 0; i < n && i < m; ++i) {
        uint16_t a = W(0)[i], b = W(2)[i];
        if (A(4)) { a = xp_case(a, 1); b = xp_case(b, 1); }
        if (a != b) return a < b ? 1 : 3;
    }
    return n == m ? 2 : n < m ? 1 : 3;
}

FN(CompareStringA) {
    int n = A(3), m = A(5);
    uint32_t cp = locale_cp(A(0));
    uint16_t* s = n ? xp_widen(cp, P(2), n, &n) : calloc(1, 2);
    uint16_t* t = m ? xp_widen(cp, P(4), m, &m) : calloc(1, 2);
    if (s && (int32_t)A(3) == -1) --n;
    if (t && (int32_t)A(5) == -1) --m;
    uint32_t result = s && t ? compare(A(1), s, n, t, m) : 0;
    free(s); free(t);
    return result;
}

FN(LCMapStringW) {
    int n = A(3), cap = A(5);
    uint32_t flags = A(1);
    if (!P(2) || !n || n < -1 || cap < 0 || (cap && !P(4))) return xp_error(WIN_INVALID_PARAMETER, 0);
    if (flags & SORTKEY) {
        if (flags & ~(SORTKEY | NLS_FLAGS)) return xp_error(1004, 0);
        if (n == -1) n = xp_wlen(P(2));
        int at = 0, len = 1;
        while (sort_char(W(2), n, &at, flags)) {
            if (len > INT_MAX - 4) return xp_error(WIN_INSUFFICIENT_BUFFER, 0);
            len += 4;
        }
        if (!cap) return len;
        if (cap < len) return xp_error(WIN_INSUFFICIENT_BUFFER, 0);
        uint8_t* out = P(4);
        at = 0;
        for (uint32_t key; (key = sort_char(W(2), n, &at, flags)); out += 4) {
            for (unsigned i = 0; i < 4; ++i) out[i] = 1 + ((key >> (7 * (3 - i))) & 0x7f);
        }
        *out = 0;
        return len;
    }
    if (flags != LOWERCASE && flags != UPPERCASE) return xp_error(1004, 0);
    if (n == -1) n = xp_wlen(P(2)) + 1;
    if (!cap) return n;
    if (cap < n) return xp_error(WIN_INSUFFICIENT_BUFFER, 0);
    for (int i = 0; i < n; ++i) ((uint16_t*)P(4))[i] = xp_case(W(2)[i], flags == UPPERCASE);
    return n;
}

FN(LCMapStringA) {
    int n;
    uint32_t cp = locale_cp(A(0));
    uint16_t* s = xp_widen(cp, P(2), A(3), &n);
    if (!s) return 0;
    uint32_t a[] = {A(0), A(1), GUEST(s), n, A(4), A(5)};
    uint32_t result;
    if (A(1) & SORTKEY) {
        if (A(3) == UINT32_MAX) --a[3];
        result = a[3] ? LCMapStringW(a, NULL) : 0;
    } else {
        a[4] = GUEST(s); a[5] = n;
        result = LCMapStringW(a, NULL) ? xp_from_wide(cp, 0, s, n, P(4), A(5), NULL, NULL) : 0;
    }
    free(s);
    return result;
}

FN(GetUserDefaultLCID) { return default_langid; }
FN(GetThreadLocale) {
    uint32_t lcid = *(uint32_t*)(xp_teb() + 0xc4);
    return lcid ? lcid : default_langid;
}
FN(SetThreadLocale) { if (!A(0)) return xp_error(WIN_INVALID_PARAMETER, 0); *(uint32_t*)(xp_teb() + 0xc4) = A(0); return 1; }

typedef struct {
    uint16_t langid;
    const char *language, *native_language, *language_abbr, *country, *country_abbr;
    const char *decimal, *thousands, *currency, *currency_iso, *date;
} text_locale;

static const text_locale locales[] = {
    {0x0411, "Japanese", "日本語", "JPN", "Japan", "JPN", ".", ",", "¥", "JPY", "yyyy/MM/dd"},
    {0x0409, "English", "English", "ENU", "United States", "USA", ".", ",", "$", "USD", "M/d/yyyy"},
    {0x040c, "French", "français", "FRA", "France", "FRA", ",", " ", "€", "EUR", "dd/MM/yyyy"},
    {0x0c0a, "Spanish", "español", "ESN", "Spain", "ESP", ",", ".", "€", "EUR", "dd/MM/yyyy"},
    {0x0407, "German", "Deutsch", "DEU", "Germany", "DEU", ",", ".", "€", "EUR", "dd.MM.yyyy"},
    {0x0410, "Italian", "italiano", "ITA", "Italy", "ITA", ",", ".", "€", "EUR", "dd/MM/yyyy"},
    {0x0413, "Dutch", "Nederlands", "NLD", "Netherlands", "NLD", ",", ".", "€", "EUR", "d-M-yyyy"},
    {0x0816, "Portuguese", "português", "PTG", "Portugal", "PRT", ",", " ", "€", "EUR", "dd/MM/yyyy"},
    {0x0419, "Russian", "русский", "RUS", "Russia", "RUS", ",", " ", "₽", "RUB", "dd.MM.yyyy"},
    {0x0412, "Korean", "한국어", "KOR", "Korea", "KOR", ".", ",", "₩", "KRW", "yyyy-MM-dd"},
    {0x0404, "Chinese", "中文(繁體)", "CHT", "Taiwan", "TWN", ".", ",", "NT$", "TWD", "yyyy/M/d"},
    {0x0804, "Chinese", "中文(简体)", "CHS", "China", "CHN", ".", ",", "¥", "CNY", "yyyy/M/d"},
    {0x040b, "Finnish", "suomi", "FIN", "Finland", "FIN", ",", " ", "€", "EUR", "d.M.yyyy"},
    {0x041d, "Swedish", "svenska", "SVE", "Sweden", "SWE", ",", " ", "kr", "SEK", "yyyy-MM-dd"},
    {0x0406, "Danish", "dansk", "DAN", "Denmark", "DNK", ",", ".", "kr.", "DKK", "dd-MM-yyyy"},
    {0x0414, "Norwegian", "norsk (bokmål)", "NOR", "Norway", "NOR", ",", " ", "kr", "NOK", "dd.MM.yyyy"},
    {0x0415, "Polish", "polski", "PLK", "Poland", "POL", ",", " ", "zł", "PLN", "yyyy-MM-dd"},
    {0x0416, "Portuguese", "português", "PTB", "Brazil", "BRA", ",", ".", "R$", "BRL", "dd/MM/yyyy"},
    {0x0809, "English", "English", "ENG", "United Kingdom", "GBR", ".", ",", "£", "GBP", "dd/MM/yyyy"},
    {0x041f, "Turkish", "Türkçe", "TRK", "Turkey", "TUR", ",", ".", "₺", "TRY", "d.MM.yyyy"},
};

static const char* locale_value(uint32_t lcid, uint32_t kind, char value[128]) {
    lcid = resolve_locale(lcid);
    const text_locale* locale = NULL;
    for (unsigned i = 0; i < COUNT(locales); ++i)
        if (locales[i].langid == (lcid & 0xffff)) { locale = &locales[i]; break; }
    if (!locale) return NULL;
    lcid = locale->langid;
    switch (kind) {
    case 1: snprintf(value, 128, "%04x", locale->langid); return value;
    case 2: snprintf(value, 128, "%s (%s)", locale->language, locale->country); return value;
    case 3: return locale->language_abbr;
    case 4: return locale->native_language;
    case 6: case 0x1002: return locale->country;
    case 7: return locale->country_abbr;
    case 0xb: return "437";
    case 0xe: return locale->decimal;
    case 0xf: return locale->thousands;
    case 0x10: return "3;0";
    case 0x11: return "2";
    case 0x12: return "1";
    case 0x13: return "0123456789";
    case 0x14: return locale->currency;
    case 0x15: return locale->currency_iso;
    case 0x16: return locale->decimal;
    case 0x17: return locale->thousands;
    case 0x18: return "3;0";
    case 0x19: return lcid == 0x0411 || lcid == 0x0412 ? "0" : "2";
    case 0x1b: return lcid == 0x0409 ? "0" : "1";
    case 0x1c: return "0";
    case 0x1d: return strchr(locale->date, '.') ? "." : strchr(locale->date, '-') ? "-" : "/";
    case 0x1e: return ":";
    case 0x1f: return locale->date;
    case 0x20: return lcid == 0x0409 ? "dddd, MMMM d, yyyy" : "dddd, d MMMM yyyy";
    case 0x28: return "AM";
    case 0x29: return "PM";
    case 0x50: return "+";
    case 0x51: return "-";
    case 0x1001: return locale->language;
    case 0x1003: return lcid == 0x0409 ? "h:mm:ss tt" : "HH:mm:ss";
    case 0x1004: return locale_cp(lcid) == 932 ? "932" : locale_cp(lcid) == 936 ? "936" : "1252";
    default: return NULL;
    }
}

static uint32_t locale_info(uint32_t* args, int wide) {
    char value[128];
    const char* s = locale_value(A(0), A(1) & 0xffff, value);
    int cap = A(3);
    if (!s || cap < 0 || (cap && !P(2))) return xp_error(WIN_INVALID_PARAMETER, 0);
    if (A(1) & 0x20000000) {
        char* end;
        uint32_t v = strtoul(s, &end, A(1) % 65536 == 1 ? 16 : 10);
        unsigned n = wide ? 2 : 4;
        if (*end) return xp_error(WIN_INVALID_PARAMETER, 0);
        if (cap && (unsigned)cap < n) return xp_error(WIN_INSUFFICIENT_BUFFER, 0);
        if (cap) memcpy(P(2), &v, 4);
        return n;
    }
    if (wide) return xp_to_wide(UTF8, 0, s, -1, P(2), cap);
    int n;
    uint16_t* text = xp_widen(UTF8, s, -1, &n);
    if (!text) return 0;
    uint32_t cp = A(1) & 0x40000000 ? ACP : locale_cp(A(0));
    uint32_t result = xp_from_wide(cp, 0, text, n, P(2), cap, NULL, NULL);
    free(text);
    return result;
}
FN(GetLocaleInfoA) { return locale_info(args, 0); }
FN(GetLocaleInfoW) { return locale_info(args, 1); }

FN(lstrlenA) { return P(0) ? strlen(P(0)) : 0; }
FN(lstrlenW) { return P(0) ? xp_wlen(W(0)) : 0; }
FN(lstrcpyA) { if (!P(0) || !P(1)) return 0; return GUEST(strcpy(P(0), P(1))); }
FN(lstrcpyW) { if (!P(0) || !P(1)) return 0; memcpy(P(0), P(1), 2 * (xp_wlen(W(1)) + 1)); return A(0); }
FN(lstrcpynA) {
    if (!P(0) || !P(1) || (int32_t)A(2) < 0) return 0;
    if (A(2)) { size_t n = strnlen(P(1), A(2) - 1); memcpy(P(0), P(1), n); ((char*)P(0))[n] = 0; }
    return A(0);
}
FN(lstrcpynW) {
    if (!P(0) || !P(1) || (int32_t)A(2) < 0) return 0;
    if (A(2)) {
        size_t n = 0;
        while (n + 1 < A(2) && W(1)[n]) ++n;
        memcpy(P(0), P(1), n * 2);
        ((uint16_t*)P(0))[n] = 0;
    }
    return A(0);
}
FN(lstrcatA) { if (!P(0) || !P(1)) return 0; return GUEST(strcat(P(0), P(1))); }
FN(lstrcatW) {
    if (!P(0) || !P(1)) return 0;
    memcpy((uint16_t*)P(0) + xp_wlen(W(0)), P(1), 2 * (xp_wlen(W(1)) + 1));
    return A(0);
}
FN(lstrcmpA) { uint32_t a[] = {0, 0, A(0), UINT32_MAX, A(1), UINT32_MAX}; return (uint32_t)CompareStringA(a, NULL) - 2; }
FN(lstrcmpiA) { uint32_t a[] = {0, IGNORECASE, A(0), UINT32_MAX, A(1), UINT32_MAX}; return (uint32_t)CompareStringA(a, NULL) - 2; }
FN(lstrcmpW) { return compare(0, W(0), -1, W(1), -1) - 2; }
FN(lstrcmpiW) { return compare(IGNORECASE, W(0), -1, W(1), -1) - 2; }

xp_win_api xp_text_api[] = {
    API(MultiByteToWideChar, 6), API(WideCharToMultiByte, 8), API(GetACP, 0), API(GetOEMCP, 0),
    API(IsValidCodePage, 1), API(IsDBCSLeadByte, 1), API(IsDBCSLeadByteEx, 2), API(GetCPInfo, 2),
    API(GetStringTypeA, 5), API(GetStringTypeW, 4), API(LCMapStringA, 6), API(LCMapStringW, 6),
    API(CompareStringA, 6), API(CompareStringW, 6), API(CompareStringOrdinal, 5),
    API(GetLocaleInfoA, 4), API(GetLocaleInfoW, 4), API(GetThreadLocale, 0), API(SetThreadLocale, 1),
    API(GetUserDefaultLCID, 0), ALIAS(GetSystemDefaultLCID, GetUserDefaultLCID, 0),
    ALIAS(GetUserDefaultLangID, GetUserDefaultLCID, 0), ALIAS(GetSystemDefaultLangID, GetUserDefaultLCID, 0),
    ALIAS(GetUserDefaultUILanguage, GetUserDefaultLCID, 0), ALIAS(GetSystemDefaultUILanguage, GetUserDefaultLCID, 0),
    API(lstrlenA, 1), API(lstrlenW, 1), API(lstrcpyA, 2), API(lstrcpyW, 2), API(lstrcpynA, 3), API(lstrcpynW, 3),
    API(lstrcatA, 2), API(lstrcatW, 2), API(lstrcmpA, 2), API(lstrcmpW, 2), API(lstrcmpiA, 2), API(lstrcmpiW, 2), END
};
