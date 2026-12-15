#include "ui/osk.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define K(l) {l, l, false}
#define KS(l, t) {l, t, false}
#define SHIFT_KEY {"SHIFT", "", true}

const struct osk_key osk_layers[OSK_LAYERS][OSK_ROWS][OSK_COLS] = {
    {
        {
            K("q"), K("w"), K("e"), K("r"), K("t"),
            K("y"), K("u"), K("i"), K("o"), K("p"),
        },
        {
            K("a"), K("s"), K("d"), K("f"), K("g"),
            K("h"), K("j"), K("k"), K("l"), K("."),
        },
        {
            K("z"), K("x"), K("c"), K("v"), K("b"),
            K("n"), K("m"), K(":"), K("-"), K("_"),
        },
        {
            K("1"), K("2"), K("3"), K("4"), K("5"),
            K("6"), K("7"), K("8"), K("9"), K("0"),
        },
        {
            SHIFT_KEY, KS(".com", ".com"), KS(".org", ".org"), KS(".net", ".net"),
            KS("www.", "www."), KS("https:", "https://"), KS("http:", "http://"),
            KS("/", "/"), KS("?", "?"), KS("=", "="),
        },
    },
    {
        {
            K("!"), K("@"), K("#"), K("$"), K("%"),
            K("^"), K("&"), K("*"), K("("), K(")"),
        },
        {
            K("-"), K("_"), K("="), K("+"), K("["),
            K("]"), K("{"), K("}"), K(";"), K(":"),
        },
        {
            K("'"), K("\""), K(","), K("."), K("<"),
            K(">"), K("/"), K("\\"), K("|"), K("~"),
        },
        {
            K("£"), K("¥"), K("©"), K("®"), K("°"),
            K("±"), K("×"), K("÷"), K("µ"), K("¿"),
        },
        {
            SHIFT_KEY, KS(".com", ".com"), KS(".org", ".org"), KS(".net", ".net"),
            KS("www.", "www."), KS("https:", "https://"), KS("http:", "http://"),
            KS("/", "/"), KS("?", "?"), KS("=", "="),
        },
    },
};

static bool is_letter_key(const struct osk_key *key)
{
    return key->label[0] != '\0' && key->label[1] == '\0' &&
           isalpha((unsigned char)key->label[0]);
}

void osk_key_label(const struct osk_key *key, bool shift, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return;
    }
    if (key == NULL) {
        out[0] = '\0';
        return;
    }
    if (is_letter_key(key)) {
        snprintf(out, cap, "%c", shift ? toupper((unsigned char)key->label[0])
                                       : key->label[0]);
    } else {
        snprintf(out, cap, "%s", key->label);
    }
}

void osk_key_text(const struct osk_key *key, bool shift, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return;
    }
    if (key == NULL || key->shift) {
        out[0] = '\0';
        return;
    }
    if (is_letter_key(key)) {
        snprintf(out, cap, "%c", shift ? toupper((unsigned char)key->text[0])
                                       : key->text[0]);
    } else {
        snprintf(out, cap, "%s", key->text);
    }
}
