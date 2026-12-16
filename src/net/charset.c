#include "platform/dmfm.h"
#include "net/charset.h"

#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static int contains_ci(const char *haystack, const char *needle)
{
    if (haystack == NULL || needle == NULL) {
        return 0;
    }
    size_t nlen = strlen(needle);
    for (const char *p = haystack; *p != '\0'; p++) {
        size_t i = 0;
        while (i < nlen && p[i] != '\0' &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nlen) {
            return 1;
        }
    }
    return 0;
}

void charset_from_content_type(const char *content_type, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return;
    }
    out[0] = '\0';
    if (content_type == NULL) {
        return;
    }
    const char *key = "charset=";
    size_t klen = strlen(key);
    const char *found = NULL;
    for (const char *p = content_type; *p != '\0'; p++) {
        size_t i = 0;
        while (i < klen && p[i] != '\0' && tolower((unsigned char)p[i]) == key[i]) {
            i++;
        }
        if (i == klen) {
            found = p + klen;
            break;
        }
    }
    if (found == NULL) {
        return;
    }
    while (*found == ' ' || *found == '\t') {
        found++;
    }
    char quote = 0;
    if (*found == '"' || *found == '\'') {
        quote = *found++;
    }
    size_t n = 0;
    while (*found != '\0' && n + 1 < cap) {
        if (quote != 0) {
            if (*found == quote) {
                break;
            }
        } else if (*found == ';' || *found == ' ' || *found == '\t' || *found == '\r' ||
                   *found == '\n') {
            break;
        }
        out[n++] = (char)tolower((unsigned char)*found++);
    }
    out[n] = '\0';
}

void charset_sniff_html(const unsigned char *data, size_t len, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return;
    }
    out[0] = '\0';
    if (data == NULL) {
        return;
    }
    size_t scan = len < 4096 ? len : 4096;
    char window[4097];
    for (size_t i = 0; i < scan; i++) {
        unsigned char c = data[i];
        window[i] = (c == 0) ? ' ' : (char)tolower(c);
    }
    window[scan] = '\0';

    const char *p = window;
    while ((p = strstr(p, "charset")) != NULL) {
        const char *q = p + 7;
        while (*q == ' ' || *q == '\t') {
            q++;
        }
        if (*q != '=') {
            p += 7;
            continue;
        }
        q++;
        while (*q == ' ' || *q == '\t') {
            q++;
        }
        char quote = 0;
        if (*q == '"' || *q == '\'') {
            quote = *q++;
        }
        size_t n = 0;
        while (*q != '\0' && n + 1 < cap) {
            if (quote != 0) {
                if (*q == quote) {
                    break;
                }
            } else if (*q == ';' || *q == ' ' || *q == '\t' || *q == '"' || *q == '\'' ||
                       *q == '>' || *q == '/') {
                break;
            }
            out[n++] = *q++;
        }
        out[n] = '\0';
        if (n > 0) {
            return;
        }
        p += 7;
    }
}

int utf8_valid(const unsigned char *data, size_t len)
{
    size_t i = 0;
    while (i < len) {
        unsigned char c = data[i];
        if (c < 0x80) {
            i++;
            continue;
        }
        int need;
        unsigned cp;
        if ((c & 0xE0) == 0xC0) {
            need = 1;
            cp = c & 0x1F;
        } else if ((c & 0xF0) == 0xE0) {
            need = 2;
            cp = c & 0x0F;
        } else if ((c & 0xF8) == 0xF0) {
            need = 3;
            cp = c & 0x07;
        } else {
            return 0;
        }
        if (i + (size_t)need >= len) {
            return 0;
        }
        for (int j = 1; j <= need; j++) {
            unsigned char cc = data[i + (size_t)j];
            if ((cc & 0xC0) != 0x80) {
                return 0;
            }
            cp = (cp << 6) | (cc & 0x3F);
        }
        if ((need == 1 && cp < 0x80) || (need == 2 && cp < 0x800) ||
            (need == 3 && cp < 0x10000) || (cp >= 0xD800 && cp <= 0xDFFF) ||
            cp > 0x10FFFF) {
            return 0;
        }
        i += (size_t)need + 1;
    }
    return 1;
}

static size_t utf8_encode(uint32_t cp, unsigned char *out)
{
    if (cp < 0x80) {
        out[0] = (unsigned char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (unsigned char)(0xC0 | (cp >> 6));
        out[1] = (unsigned char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (unsigned char)(0xE0 | (cp >> 12));
        out[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (unsigned char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (unsigned char)(0xF0 | (cp >> 18));
    out[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (unsigned char)(0x80 | (cp & 0x3F));
    return 4;
}

/* Unicode code points for CP1252 bytes 0x80..0x9F, 0 means undefined. */
static const uint16_t cp1252_high[32] = {
    0x20AC, 0,      0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0,      0x017D, 0,
    0,      0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0,      0x017E, 0x0178,
};

static int charset_is_utf8(const char *charset)
{
    if (charset == NULL || charset[0] == '\0') {
        return 0;
    }
    return contains_ci(charset, "utf-8") || contains_ci(charset, "utf8");
}

char *charset_to_utf8(const unsigned char *data, size_t len, const char *charset,
                      size_t *out_len)
{
    if (data == NULL) {
        data = (const unsigned char *)"";
        len = 0;
    }
    if (charset == NULL) {
        charset = "";
    }

    int as_utf8 = charset_is_utf8(charset);
    if (!as_utf8) {
        int has_ascii_hint = contains_ci(charset, "us-ascii") || contains_ci(charset, "ascii");
        if (charset[0] == '\0' || (has_ascii_hint && utf8_valid(data, len))) {
            as_utf8 = utf8_valid(data, len);
        }
    }

    unsigned char *out = dmfm_malloc(len * 3 + 1);
    if (out == NULL) {
        return NULL;
    }
    size_t used = 0;

    if (as_utf8 && utf8_valid(data, len)) {
        dmfm_memcpy(out, data, len);
        used = len;
    } else {
        for (size_t i = 0; i < len; i++) {
            uint32_t cp = data[i];
            if (cp >= 0x80 && cp <= 0x9F) {
                uint32_t mapped = cp1252_high[cp - 0x80];
                cp = mapped != 0 ? mapped : '?';
            }
            used += utf8_encode(cp, out + used);
        }
    }
    out[used] = '\0';
    if (out_len != NULL) {
        *out_len = used;
    }
    return (char *)out;
}
