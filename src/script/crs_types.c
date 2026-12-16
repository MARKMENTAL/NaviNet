#include "script/crs_types.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static const struct crs_type g_primitives[] = {
    { .kind = CRS_TYPE_UNIT },
    { .kind = CRS_TYPE_BOOL },
    { .kind = CRS_TYPE_I32 },
    { .kind = CRS_TYPE_F64 },
    { .kind = CRS_TYPE_STRING },
    { .kind = CRS_TYPE_CHAR },
    { .kind = CRS_TYPE_ELEMENT },
    { .kind = CRS_TYPE_DOCUMENT },
    { .kind = CRS_TYPE_FUNCTION },
    { .kind = CRS_TYPE_ERROR },
};

const struct crs_type *crs_type_of(enum crs_type_kind kind)
{
    size_t idx = (size_t)kind;
    if (idx >= sizeof(g_primitives) / sizeof(g_primitives[0])) {
        return &g_primitives[CRS_TYPE_ERROR];
    }
    return &g_primitives[idx];
}

const struct crs_type *crs_type_fn(struct dmfm_arena *arena,
                                   const struct crs_type *const *params, int nparams,
                                   const struct crs_type *return_type)
{
    if (nparams < 0 || nparams > CRS_MAX_FN_PARAMS) {
        return crs_type_of(CRS_TYPE_ERROR);
    }
    struct crs_type *type = NULL;
    if (arena != NULL) {
        type = dmfm_arena_calloc(arena, 1, sizeof(*type));
    }
    static const struct crs_type error_type = { .kind = CRS_TYPE_ERROR };
    if (type == NULL) {
        return &error_type;
    }
    type->kind = CRS_TYPE_FUNCTION;
    type->nparams = nparams;
    for (int i = 0; i < nparams; i++) {
        type->params[i] = params[i] != NULL ? params[i] : crs_type_of(CRS_TYPE_ERROR);
    }
    type->return_type = return_type != NULL ? return_type : crs_type_of(CRS_TYPE_UNIT);
    return type;
}

bool crs_type_is(const struct crs_type *type, enum crs_type_kind kind)
{
    return type != NULL && type->kind == kind;
}

bool crs_type_equal(const struct crs_type *a, const struct crs_type *b)
{
    if (a == NULL || b == NULL) {
        return a == b;
    }
    if (a->kind != b->kind) {
        return false;
    }
    if (a->kind != CRS_TYPE_FUNCTION) {
        return true;
    }
    if (a->nparams != b->nparams) {
        return false;
    }
    for (int i = 0; i < a->nparams; i++) {
        if (!crs_type_equal(a->params[i], b->params[i])) {
            return false;
        }
    }
    return crs_type_equal(a->return_type, b->return_type);
}

const char *crs_type_name(enum crs_type_kind type)
{
    switch (type) {
    case CRS_TYPE_UNIT:
        return "()";
    case CRS_TYPE_BOOL:
        return "bool";
    case CRS_TYPE_I32:
        return "i32";
    case CRS_TYPE_F64:
        return "f64";
    case CRS_TYPE_STRING:
        return "String";
    case CRS_TYPE_CHAR:
        return "char";
    case CRS_TYPE_ELEMENT:
        return "Element";
    case CRS_TYPE_DOCUMENT:
        return "Document";
    case CRS_TYPE_FUNCTION:
        return "fn";
    case CRS_TYPE_ERROR:
        return "<error>";
    }
    return "<unknown>";
}

static void append_str(char *out, size_t cap, size_t *used, const char *text)
{
    if (text == NULL || *used >= cap) {
        return;
    }
    size_t len = strlen(text);
    if (*used + len >= cap) {
        len = cap - *used - 1;
    }
    dmfm_memcpy(out + *used, text, len);
    *used += len;
    out[*used] = '\0';
}

const char *crs_type_describe(const struct crs_type *type, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return out;
    }
    out[0] = '\0';
    if (type == NULL) {
        snprintf(out, cap, "?");
        return out;
    }
    if (type->kind != CRS_TYPE_FUNCTION) {
        snprintf(out, cap, "%s", crs_type_name(type->kind));
        return out;
    }
    size_t used = 0;
    append_str(out, cap, &used, "fn(");
    char child[64];
    for (int i = 0; i < type->nparams; i++) {
        if (i > 0) {
            append_str(out, cap, &used, ", ");
        }
        append_str(out, cap, &used, crs_type_describe(type->params[i], child, sizeof(child)));
    }
    append_str(out, cap, &used, ") -> ");
    append_str(out, cap, &used,
               crs_type_describe(type->return_type, child, sizeof(child)));
    return out;
}

void crs_diag_set(struct crs_diag *diag, int line, int col, const char *fmt, ...)
{
    if (diag == NULL) {
        return;
    }
    diag->line = line;
    diag->col = col;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(diag->message, sizeof(diag->message), fmt, ap);
    va_end(ap);
}
