#include "script/crs_types.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static const struct crs_type g_types[] = {
    { .kind = CRS_TYPE_UNIT },       { .kind = CRS_TYPE_BOOL },
    { .kind = CRS_TYPE_I32 },        { .kind = CRS_TYPE_F64 },
    { .kind = CRS_TYPE_STRING },     { .kind = CRS_TYPE_CHAR },
    { .kind = CRS_TYPE_ELEMENT },    { .kind = CRS_TYPE_DOCUMENT },
    { .kind = CRS_TYPE_FUNCTION },   { .kind = CRS_TYPE_VEC },
    { .kind = CRS_TYPE_ARRAY },      { .kind = CRS_TYPE_TUPLE },
    { .kind = CRS_TYPE_MAP },        { .kind = CRS_TYPE_OPTION },
    { .kind = CRS_TYPE_RESULT },     { .kind = CRS_TYPE_ITERATOR },
    { .kind = CRS_TYPE_RNG },        { .kind = CRS_TYPE_RANGE },
    { .kind = CRS_TYPE_ERROR },
};

const struct crs_type *crs_type_of(enum crs_type_kind kind)
{
    size_t idx = (size_t)kind;
    if (idx >= sizeof(g_types) / sizeof(g_types[0])) {
        return &g_types[CRS_TYPE_ERROR];
    }
    return &g_types[idx];
}

const struct crs_type *crs_type_fn_infer(struct dmfm_arena *arena,
                                         const struct crs_type *const *params,
                                         int nparams)
{
    if (nparams < 0 || nparams > CRS_MAX_FN_PARAMS) {
        return crs_type_of(CRS_TYPE_ERROR);
    }
    struct crs_type *type = NULL;
    if (arena != NULL) {
        type = dmfm_arena_calloc(arena, 1, sizeof(*type));
    }
    if (type == NULL) {
        return crs_type_of(CRS_TYPE_ERROR);
    }
    type->kind = CRS_TYPE_FUNCTION;
    type->nparams = nparams;
    for (int i = 0; i < nparams; i++) {
        type->params[i] = params[i] != NULL ? params[i] : crs_type_of(CRS_TYPE_ERROR);
    }
    type->return_type = NULL;
    return type;
}

const struct crs_type *crs_type_fn(struct dmfm_arena *arena,
                                   const struct crs_type *const *params, int nparams,
                                   const struct crs_type *return_type)
{
    const struct crs_type *type = crs_type_fn_infer(arena, params, nparams);
    if (type == NULL || type->kind != CRS_TYPE_FUNCTION) {
        return crs_type_of(CRS_TYPE_ERROR);
    }
    if (((struct crs_type *)type)->return_type == NULL) {
        ((struct crs_type *)type)->return_type =
            return_type != NULL ? return_type : crs_type_of(CRS_TYPE_UNIT);
    }
    return type;
}

const struct crs_type *crs_type_ctor(struct dmfm_arena *arena,
                                     enum crs_type_kind kind,
                                     const struct crs_type *const *args, int nargs)
{
    if (nargs < 0 || nargs > CRS_MAX_TYPE_ARGS) {
        return crs_type_of(CRS_TYPE_ERROR);
    }
    struct crs_type *type = NULL;
    if (arena != NULL) {
        type = dmfm_arena_calloc(arena, 1, sizeof(*type));
    }
    if (type == NULL) {
        return crs_type_of(CRS_TYPE_ERROR);
    }
    type->kind = kind;
    type->nargs = nargs;
    for (int i = 0; i < nargs; i++) {
        type->args[i] = args[i] != NULL ? args[i] : crs_type_of(CRS_TYPE_ERROR);
    }
    return type;
}

const struct crs_type *crs_type_array_of(struct dmfm_arena *arena,
                                         const struct crs_type *elem, int len)
{
    const struct crs_type *args[1] = { elem };
    const struct crs_type *type = crs_type_ctor(arena, CRS_TYPE_ARRAY, args, 1);
    if (type != NULL && type->kind == CRS_TYPE_ARRAY && arena != NULL) {
        ((struct crs_type *)type)->array_len = len;
    }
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
    if (a->kind == CRS_TYPE_FUNCTION) {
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
    if (a->kind == CRS_TYPE_ARRAY && a->array_len != b->array_len) {
        return false;
    }
    if (a->nargs != b->nargs) {
        return false;
    }
    for (int i = 0; i < a->nargs; i++) {
        if (!crs_type_equal(a->args[i], b->args[i])) {
            return false;
        }
    }
    return true;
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
    case CRS_TYPE_VEC:
        return "Vec";
    case CRS_TYPE_ARRAY:
        return "array";
    case CRS_TYPE_TUPLE:
        return "tuple";
    case CRS_TYPE_MAP:
        return "Map";
    case CRS_TYPE_OPTION:
        return "Option";
    case CRS_TYPE_RESULT:
        return "Result";
    case CRS_TYPE_ITERATOR:
        return "Iterator";
    case CRS_TYPE_RNG:
        return "Rng";
    case CRS_TYPE_RANGE:
        return "Range";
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
    char child[96];
    if (type->kind == CRS_TYPE_FUNCTION) {
        size_t used = 0;
        append_str(out, cap, &used, "fn(");
        for (int i = 0; i < type->nparams; i++) {
            if (i > 0) {
                append_str(out, cap, &used, ", ");
            }
            append_str(out, cap, &used,
                       crs_type_describe(type->params[i], child, sizeof(child)));
        }
        append_str(out, cap, &used, ") -> ");
        append_str(out, cap, &used,
                   crs_type_describe(type->return_type, child, sizeof(child)));
        return out;
    }
    if (type->kind == CRS_TYPE_ARRAY) {
        snprintf(out, cap, "[%s; %d]",
                 type->nargs > 0
                     ? crs_type_describe(type->args[0], child, sizeof(child))
                     : "<error>",
                 type->array_len);
        return out;
    }
    if (type->kind == CRS_TYPE_TUPLE) {
        size_t used = 0;
        append_str(out, cap, &used, "(");
        for (int i = 0; i < type->nargs; i++) {
            if (i > 0) {
                append_str(out, cap, &used, ", ");
            }
            append_str(out, cap, &used,
                       crs_type_describe(type->args[i], child, sizeof(child)));
        }
        append_str(out, cap, &used, ")");
        return out;
    }
    if (type->kind == CRS_TYPE_VEC || type->kind == CRS_TYPE_MAP ||
        type->kind == CRS_TYPE_OPTION || type->kind == CRS_TYPE_RESULT ||
        type->kind == CRS_TYPE_ITERATOR || type->kind == CRS_TYPE_RANGE) {
        size_t used = 0;
        append_str(out, cap, &used, crs_type_name(type->kind));
        append_str(out, cap, &used, "<");
        for (int i = 0; i < type->nargs; i++) {
            if (i > 0) {
                append_str(out, cap, &used, ", ");
            }
            append_str(out, cap, &used,
                       crs_type_describe(type->args[i], child, sizeof(child)));
        }
        append_str(out, cap, &used, ">");
        return out;
    }
    snprintf(out, cap, "%s", crs_type_name(type->kind));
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
