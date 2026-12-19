#include "gramma.h"
#include <ctype.h>

size_t utf8_decode(const char *s, uint32_t *cp)
{
    const unsigned char *u = (const unsigned char *)s;
    if (u[0] < 0x80) { *cp = u[0]; return 1; }
    int n = (u[0] & 0xE0) == 0xC0 ? 2 : (u[0] & 0xF0) == 0xE0 ? 3 : (u[0] & 0xF8) == 0xF0 ? 4 : 0;
    if (!n) { *cp = 0xFFFD; return 1; }
    uint32_t c = u[0] & (0xFF >> (n + 1));
    for (int i = 1; i < n; i++) {
        if ((u[i] & 0xC0) != 0x80) { *cp = 0xFFFD; return 1; }
        c = c << 6 | (u[i] & 0x3F);
    }
    *cp = c;
    return (size_t)n;
}

static size_t utf8_encode(uint32_t c, char *o)
{
    if (c < 0x80)    { o[0] = (char)c; return 1; }
    if (c < 0x800)   { o[0] = (char)(0xC0 | c >> 6); o[1] = (char)(0x80 | (c & 0x3F)); return 2; }
    if (c < 0x10000) { o[0] = (char)(0xE0 | c >> 12); o[1] = (char)(0x80 | (c >> 6 & 0x3F));
                       o[2] = (char)(0x80 | (c & 0x3F)); return 3; }
    o[0] = (char)(0xF0 | c >> 18); o[1] = (char)(0x80 | (c >> 12 & 0x3F));
    o[2] = (char)(0x80 | (c >> 6 & 0x3F)); o[3] = (char)(0x80 | (c & 0x3F));
    return 4;
}

/* Case folding for the scripts that have case and fold without changing
 * the encoded length (Latin-1, Greek, Cyrillic); curly apostrophes become '. */
static uint32_t fold(uint32_t c)
{
    if (c >= 'A' && c <= 'Z') return c + 32;
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 32;
    if (c >= 0x391 && c <= 0x3A9 && c != 0x3A2) return c + 32;
    if (c >= 0x410 && c <= 0x42F) return c + 32;
    if (c >= 0x400 && c <= 0x40F) return c + 80;
    if (c == 0x2018 || c == 0x2019) return '\'';
    return c;
}

void normalize(const char *src, char *dst)
{
    while (*src) {
        uint32_t cp;
        size_t n = utf8_decode(src, &cp);
        if (n == 1 && (unsigned char)*src >= 0x80) *dst++ = *src;   /* invalid byte: keep */
        else dst += utf8_encode(fold(cp), dst);
        src += n;
    }
    *dst = 0;
}

int is_space_cp(uint32_t c)
{
    return (c < 0x80 && isspace((int)c)) || c == 0xA0 || c == 0x3000;
}

int is_punct_cp(uint32_t c)
{
    static const uint32_t extra[] = {
        0xA1, 0xBF, 0xAB, 0xBB, 0x60C, 0x61F, 0x964, 0x2013, 0x2014, 0x201C, 0x201D, 0x201E,
        0x2026, 0x3001, 0x3002, 0x300C, 0x300D, 0xFF01, 0xFF08, 0xFF09, 0xFF0C, 0xFF1A,
        0xFF1B, 0xFF1F, 0
    };
    if (c < 0x80) return ispunct((int)c) && c != '\'' && c != '-' && c != '_';
    for (const uint32_t *p = extra; *p; p++) if (*p == c) return 1;
    return 0;
}
