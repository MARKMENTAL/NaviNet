#ifndef NAVINET_HTML_JS_COMPAT_H
#define NAVINET_HTML_JS_COMPAT_H

#include <stddef.h>

struct document;
struct form;

/* JDFC1: narrow <body onload> compatibility evaluator. It only recognizes
 * document.forms[...].submit() statements and returns the referenced forms in
 * execution order. It is not a general JavaScript interpreter. */
#define JS_COMPAT_MAX_SUBMITS 8

struct js_compat_result {
    struct form *forms[JS_COMPAT_MAX_SUBMITS];
    int nforms;
};

int js_compat_eval_onload(const struct document *doc, const char *expression,
                          struct js_compat_result *out, char *err, size_t errlen);

#endif
