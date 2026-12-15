#include "html/entities.h"

#include <stdint.h>
#include <string.h>

struct entity {
    const char *name;
    const char *utf8;
};

/* Named references that matter for HTML 3.2-era pages. Values are limited to
 * characters the bundled Latin-1 bitmap fonts can render (common Unicode
 * punctuation is approximated with ASCII). */
static const struct entity entities[] = {
    {"amp", "&"},       {"lt", "<"},         {"gt", ">"},
    {"quot", "\""},     {"apos", "'"},       {"nbsp", " "},
    {"copy", "©"},     {"reg", "®"},       {"trade", "TM"},
    {"deg", "°"},      {"plusmn", "±"},     {"times", "×"},
    {"divide", "÷"},   {"middot", "·"},     {"bull", "*"},
    {"hellip", "..."},  {"mdash", "-"},       {"ndash", "-"},
    {"lsquo", "'"},     {"rsquo", "'"},       {"ldquo", "\""},
    {"rdquo", "\""},    {"laquo", "«"},      {"raquo", "»"},
    {"pound", "£"},    {"yen", "¥"},        {"cent", "¢"},
    {"euro", "EUR"},    {"sect", "§"},       {"para", "¶"},
    {"micro", "µ"},    {"acute", "´"},      {"cedil", "¸"},
    {"uml", "¨"},      {"macr", "¯"},      {"brvbar", "¦"},
    {"curren", "¤"},   {"not", "¬"},        {"shy", ""},
    {"sup1", "¹"},     {"sup2", "²"},       {"sup3", "³"},
    {"frac12", "½"},   {"frac14", "¼"},     {"frac34", "¾"},
    {"iexcl", "¡"},    {"iquest", "¿"},     {"ordf", "ª"},
    {"ordm", "º"},     {"Agrave", "À"},    {"Aacute", "Á"},
    {"Acirc", "Â"},    {"Atilde", "Ã"},    {"Auml", "Ä"},
    {"Aring", "Å"},    {"AElig", "Æ"},     {"Ccedil", "Ç"},
    {"Egrave", "È"},   {"Eacute", "É"},    {"Ecirc", "Ê"},
    {"Euml", "Ë"},     {"Igrave", "Ì"},    {"Iacute", "Í"},
    {"Icirc", "Î"},    {"Iuml", "Ï"},      {"ETH", "Ð"},
    {"Ntilde", "Ñ"},   {"Ograve", "Ò"},    {"Oacute", "Ó"},
    {"Ocirc", "Ô"},    {"Otilde", "Õ"},    {"Ouml", "Ö"},
    {"Oslash", "Ø"},   {"Ugrave", "Ù"},    {"Uacute", "Ú"},
    {"Ucirc", "Û"},    {"Uuml", "Ü"},      {"Yacute", "Ý"},
    {"THORN", "Þ"},    {"szlig", "ß"},     {"agrave", "à"},
    {"aacute", "á"},   {"acirc", "â"},     {"atilde", "ã"},
    {"auml", "ä"},     {"aring", "å"},     {"aelig", "æ"},
    {"ccedil", "ç"},   {"egrave", "è"},    {"eacute", "é"},
    {"ecirc", "ê"},    {"euml", "ë"},      {"igrave", "ì"},
    {"iacute", "í"},   {"icirc", "î"},     {"iuml", "ï"},
    {"eth", "ð"},      {"ntilde", "ñ"},    {"ograve", "ò"},
    {"oacute", "ó"},   {"ocirc", "ô"},     {"otilde", "õ"},
    {"ouml", "ö"},     {"oslash", "ø"},    {"ugrave", "ù"},
    {"uacute", "ú"},   {"ucirc", "û"},     {"uuml", "ü"},
    {"yacute", "ý"},   {"thorn", "þ"},     {"yuml", "ÿ"},
};

static void append_char(char *dst, size_t dstcap, size_t *used, char c)
{
    if (*used + 1 < dstcap) {
        dst[(*used)++] = c;
    }
}

static void append_str(char *dst, size_t dstcap, size_t *used, const char *s)
{
    while (*s != '\0') {
        append_char(dst, dstcap, used, *s++);
    }
}

static void append_utf8(char *dst, size_t dstcap, size_t *used, uint32_t cp)
{
    unsigned char tmp[4];
    size_t n = 0;
    if (cp < 0x80) {
        tmp[n++] = (unsigned char)cp;
    } else if (cp < 0x800) {
        tmp[n++] = (unsigned char)(0xC0 | (cp >> 6));
        tmp[n++] = (unsigned char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        tmp[n++] = (unsigned char)(0xE0 | (cp >> 12));
        tmp[n++] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[n++] = (unsigned char)(0x80 | (cp & 0x3F));
    } else {
        tmp[n++] = (unsigned char)(0xF0 | (cp >> 18));
        tmp[n++] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
        tmp[n++] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[n++] = (unsigned char)(0x80 | (cp & 0x3F));
    }
    for (size_t i = 0; i < n; i++) {
        append_char(dst, dstcap, used, (char)tmp[i]);
    }
}

static const char *lookup_entity(const char *name, size_t len)
{
    for (size_t i = 0; i < sizeof(entities) / sizeof(entities[0]); i++) {
        if (strlen(entities[i].name) == len &&
            memcmp(entities[i].name, name, len) == 0) {
            return entities[i].utf8;
        }
    }
    return NULL;
}

size_t html_decode_entities(const char *src, size_t len, char *dst, size_t dstcap)
{
    if (dst == NULL || dstcap == 0) {
        return 0;
    }
    size_t used = 0;
    size_t i = 0;
    while (i < len) {
        char c = src[i];
        if (c != '&') {
            append_char(dst, dstcap, &used, c);
            i++;
            continue;
        }
        size_t semi = i + 1;
        while (semi < len && semi < i + 33 && src[semi] != ';' &&
               src[semi] != '&' && src[semi] != ' ' && src[semi] != '<') {
            semi++;
        }
        if (semi >= len || src[semi] != ';' || semi == i + 1) {
            append_char(dst, dstcap, &used, '&');
            i++;
            continue;
        }

        const char *name = src + i + 1;
        size_t nlen = semi - (i + 1);
        if (name[0] == '#') {
            uint32_t cp = 0;
            int ok = 0;
            if (nlen >= 2 && (name[1] == 'x' || name[1] == 'X')) {
                for (size_t k = 2; k < nlen; k++) {
                    char h = name[k];
                    int digit = -1;
                    if (h >= '0' && h <= '9') digit = h - '0';
                    else if (h >= 'a' && h <= 'f') digit = h - 'a' + 10;
                    else if (h >= 'A' && h <= 'F') digit = h - 'A' + 10;
                    if (digit < 0 || cp > 0x10FFFF) {
                        ok = 0;
                        break;
                    }
                    cp = cp * 16 + (uint32_t)digit;
                    ok = 1;
                }
            } else {
                for (size_t k = 1; k < nlen; k++) {
                    char d = name[k];
                    if (d < '0' || d > '9' || cp > 0x10FFFF) {
                        ok = 0;
                        break;
                    }
                    cp = cp * 10 + (uint32_t)(d - '0');
                    ok = 1;
                }
            }
            if (ok) {
                if (cp == 0xA0) {
                    append_char(dst, dstcap, &used, ' ');
                } else if (cp == 0x2018 || cp == 0x2019) {
                    append_char(dst, dstcap, &used, '\'');
                } else if (cp == 0x201C || cp == 0x201D) {
                    append_char(dst, dstcap, &used, '"');
                } else if (cp == 0x2013 || cp == 0x2014) {
                    append_char(dst, dstcap, &used, '-');
                } else if (cp == 0x2026) {
                    append_str(dst, dstcap, &used, "...");
                } else if (cp == 0x2022) {
                    append_char(dst, dstcap, &used, '*');
                } else if (cp == 0x2122) {
                    append_str(dst, dstcap, &used, "TM");
                } else if (cp == 0x20AC) {
                    append_str(dst, dstcap, &used, "EUR");
                } else if (cp < 0x80 || (cp >= 0xA0 && cp <= 0xFF)) {
                    append_utf8(dst, dstcap, &used, cp);
                } else {
                    append_char(dst, dstcap, &used, '?');
                }
                i = semi + 1;
                continue;
            }
        }

        const char *value = lookup_entity(name, nlen);
        if (value != NULL) {
            append_str(dst, dstcap, &used, value);
            i = semi + 1;
        } else {
            append_char(dst, dstcap, &used, '&');
            i++;
        }
    }
    if (used < dstcap) {
        dst[used] = '\0';
    }
    return used;
}
