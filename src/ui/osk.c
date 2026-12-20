#include "ui/osk.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define K(l) {l, l, NULL, NULL, false, false}
#define KS(l, t) {l, t, NULL, NULL, false, false}
#define KSH(l, sl) {l, l, sl, sl, false, false}
#define SHIFT_KEY {"SHIFT", "", NULL, NULL, true, false}
#define BACKSPACE_KEY {"DEL", "", NULL, NULL, false, true}
#define EMPTY_KEY {NULL, NULL, NULL, NULL, false, false}

const struct osk_key osk_layers[OSK_LAYERS][OSK_ROWS][OSK_COLS] = {
    {
        {
            KSH("1", "!"), KSH("2", "@"), KSH("3", "#"), KSH("4", "$"),
            KSH("5", "%"), KSH("6", "^"), KSH("7", "&"), KSH("8", "*"),
            KSH("9", "("), KSH("0", ")"), BACKSPACE_KEY,
        },
        {
            K("q"), K("w"), K("e"), K("r"), K("t"),
            K("y"), K("u"), K("i"), K("o"), K("p"), EMPTY_KEY,
        },
        {
            K("a"), K("s"), K("d"), K("f"), K("g"),
            K("h"), K("j"), K("k"), K("l"), KSH(";", ":"), EMPTY_KEY,
        },
        {
            K("z"), K("x"), K("c"), K("v"), K("b"),
            K("n"), K("m"), KSH(",", "<"), KSH(".", ">"), KSH("/", "?"), EMPTY_KEY,
        },
        {
            SHIFT_KEY, KS(".com", ".com"), KS(".org", ".org"), KS(".net", ".net"),
            KS("www.", "www."), KS("https:", "https://"), KS("http:", "http://"),
            KSH("/", "?"), KS("?", "?"), KSH("=", "+"), EMPTY_KEY,
        },
    },
    {
        {
            K("!"), K("@"), K("#"), K("$"), K("%"),
            K("^"), K("&"), K("*"), K("("), K(")"), BACKSPACE_KEY,
        },
        {
            K("-"), K("_"), K("="), K("+"), K("["),
            K("]"), K("{"), K("}"), K(";"), K(":"), EMPTY_KEY,
        },
        {
            K("'"), K("\""), K(","), K("."), K("<"),
            K(">"), K("/"), K("\\"), K("|"), K("~"), EMPTY_KEY,
        },
        {
            K("£"), K("¥"), K("©"), K("®"), K("°"),
            K("±"), K("×"), K("÷"), K("µ"), K("¿"), EMPTY_KEY,
        },
        {
            SHIFT_KEY, KS(".com", ".com"), KS(".org", ".org"), KS(".net", ".net"),
            KS("www.", "www."), KS("https:", "https://"), KS("http:", "http://"),
            KSH("/", "?"), KS("?", "?"), KSH("=", "+"), EMPTY_KEY,
        },
    },
};

int osk_row_cols(int row)
{
    return row == 0 ? OSK_COLS : OSK_COLS - 1;
}

static bool is_letter_key(const struct osk_key *key)
{
    return key->label != NULL && key->label[0] != '\0' && key->label[1] == '\0' &&
           isalpha((unsigned char)key->label[0]);
}

void osk_key_label(const struct osk_key *key, bool shift, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return;
    }
    if (key == NULL || key->label == NULL) {
        out[0] = '\0';
        return;
    }
    if (shift && key->shift_label != NULL && key->shift_label[0] != '\0') {
        snprintf(out, cap, "%s", key->shift_label);
    } else if (is_letter_key(key)) {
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
    if (key == NULL || key->shift || key->backspace || key->text == NULL) {
        out[0] = '\0';
        return;
    }
    if (shift && key->shift_text != NULL && key->shift_text[0] != '\0') {
        snprintf(out, cap, "%s", key->shift_text);
    } else if (is_letter_key(key)) {
        snprintf(out, cap, "%c", shift ? toupper((unsigned char)key->text[0])
                                       : key->text[0]);
    } else {
        snprintf(out, cap, "%s", key->text);
    }
}
