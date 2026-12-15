#include "text/utf8.h"

#include <stddef.h>

uint32_t utf8_decode(const char **text)
{
    const unsigned char *s = (const unsigned char *)*text;
    if (s == NULL || s[0] == 0) {
        return 0;
    }

    unsigned c = s[0];
    if (c < 0x80u) {
        *text += 1;
        return c;
    }

    int need;
    uint32_t cp;
    if ((c & 0xE0u) == 0xC0u) {
        need = 1;
        cp = c & 0x1Fu;
    } else if ((c & 0xF0u) == 0xE0u) {
        need = 2;
        cp = c & 0x0Fu;
    } else if ((c & 0xF8u) == 0xF0u) {
        need = 3;
        cp = c & 0x07u;
    } else {
        *text += 1;
        return 0xFFFDu;
    }

    for (int i = 1; i <= need; i++) {
        if ((s[i] & 0xC0u) != 0x80u) {
            *text += 1;
            return 0xFFFDu;
        }
        cp = (cp << 6) | (s[i] & 0x3Fu);
    }
    *text += need + 1;

    if ((need == 1 && cp < 0x80u) ||
        (need == 2 && cp < 0x800u) ||
        (need == 3 && cp < 0x10000u) ||
        (cp >= 0xD800u && cp <= 0xDFFFu) ||
        cp > 0x10FFFFu) {
        return 0xFFFDu;
    }
    return cp;
}

int utf8_length(const char *text)
{
    int n = 0;
    while (text != NULL && *text != '\0') {
        const char *p = text;
        utf8_decode(&p);
        text = p;
        n++;
    }
    return n;
}
