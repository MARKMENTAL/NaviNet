#include "html/js_compat.h"

#include "doc/document.h"
#include "form/form.h"

#include <limits.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static void compat_error(char *err, size_t errlen, const char *fmt, ...)
{
    if (err == NULL || errlen == 0) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errlen, fmt, ap);
    va_end(ap);
}

static bool compat_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' ||
           c == '\v';
}

static void skip_space(const char **p)
{
    while (compat_space(**p)) {
        (*p)++;
    }
}

static bool consume_char(const char **p, char want)
{
    skip_space(p);
    if (**p != want) {
        return false;
    }
    (*p)++;
    return true;
}

static bool consume_word(const char **p, const char *word)
{
    skip_space(p);
    size_t len = strlen(word);
    if (strncmp(*p, word, len) != 0) {
        return false;
    }
    *p += len;
    return true;
}

static const char *form_dom_id(const struct document *doc, const struct form *form)
{
    if (doc == NULL || form == NULL || form->element_id == 0) {
        return NULL;
    }
    const struct dom_element *el =
        doc_get_element((struct document *)doc, form->element_id);
    if (el == NULL || el->dom_id == NULL || el->dom_id[0] == '\0') {
        return NULL;
    }
    return el->dom_id;
}

static struct form *find_form_key(const struct document *doc, const char *key)
{
    if (doc == NULL || key == NULL || key[0] == '\0') {
        return NULL;
    }
    for (int i = 0; i < doc->nforms; i++) {
        struct form *form = doc->forms[i];
        if (form == NULL) {
            continue;
        }
        if (form->name != NULL && strcmp(form->name, key) == 0) {
            return form;
        }
        const char *dom_id = form_dom_id(doc, form);
        if (dom_id != NULL && strcmp(dom_id, key) == 0) {
            return form;
        }
    }
    return NULL;
}

static int parse_form_statement(const struct document *doc, const char **cursor,
                                struct js_compat_result *out, char *err,
                                size_t errlen)
{
    const char *p = *cursor;
    skip_space(&p);
    if (!consume_word(&p, "document") || !consume_char(&p, '.') ||
        !consume_word(&p, "forms")) {
        compat_error(err, errlen,
                     "unsupported onload statement (expected document.forms...)");
        return -1;
    }
    skip_space(&p);
    if (*p != '[') {
        compat_error(err, errlen, "expected '[' after document.forms");
        return -1;
    }
    p++;
    skip_space(&p);

    bool numeric = false;
    int index = -1;
    char key[128];
    key[0] = '\0';
    if (*p >= '0' && *p <= '9') {
        numeric = true;
        long value = 0;
        while (*p >= '0' && *p <= '9') {
            value = value * 10 + (*p - '0');
            if (value > INT_MAX) {
                compat_error(err, errlen, "form index is too large");
                return -1;
            }
            p++;
        }
        index = (int)value;
    } else if (*p == '\'' || *p == '"') {
        char quote = *p++;
        size_t len = 0;
        while (*p != '\0' && *p != quote) {
            char c = *p++;
            if (c == '\\' && *p != '\0') {
                c = *p++;
            }
            if (len + 1 >= sizeof(key)) {
                compat_error(err, errlen, "form selector is too long");
                return -1;
            }
            key[len++] = c;
        }
        if (*p != quote) {
            compat_error(err, errlen, "unterminated form selector string");
            return -1;
        }
        p++;
        key[len] = '\0';
    } else {
        compat_error(err, errlen, "expected form index or string");
        return -1;
    }

    skip_space(&p);
    if (*p != ']') {
        compat_error(err, errlen, "expected ']' after form selector");
        return -1;
    }
    p++;
    if (!consume_char(&p, '.') || !consume_word(&p, "submit") ||
        !consume_char(&p, '(') || !consume_char(&p, ')')) {
        compat_error(err, errlen, "expected .submit()");
        return -1;
    }

    struct form *form = NULL;
    if (numeric) {
        if (index < 0 || index >= doc->nforms) {
            compat_error(err, errlen, "form index %d not found", index);
            return -1;
        }
        form = doc->forms[index];
    } else {
        form = find_form_key(doc, key);
        if (form == NULL) {
            compat_error(err, errlen, "form '%s' not found", key);
            return -1;
        }
    }
    if (form == NULL) {
        compat_error(err, errlen, "form target is unavailable");
        return -1;
    }
    if (out->nforms >= JS_COMPAT_MAX_SUBMITS) {
        compat_error(err, errlen, "too many form submits in onload");
        return -1;
    }
    out->forms[out->nforms++] = form;
    *cursor = p;
    return 0;
}

int js_compat_eval_onload(const struct document *doc, const char *expression,
                          struct js_compat_result *out, char *err, size_t errlen)
{
    if (out == NULL) {
        return -1;
    }
    out->nforms = 0;
    if (err != NULL && errlen > 0) {
        err[0] = '\0';
    }
    if (expression == NULL) {
        return 0;
    }
    if (doc == NULL) {
        compat_error(err, errlen, "document is unavailable");
        return -1;
    }
    const char *p = expression;
    for (;;) {
        skip_space(&p);
        while (*p == ';') {
            p++;
            skip_space(&p);
        }
        if (*p == '\0') {
            return 0;
        }
        if (parse_form_statement(doc, &p, out, err, errlen) != 0) {
            out->nforms = 0;
            return -1;
        }
        skip_space(&p);
        if (*p != '\0' && *p != ';') {
            compat_error(err, errlen, "unexpected text after submit()");
            out->nforms = 0;
            return -1;
        }
    }
}
