#include "script/crs_check.h"

#include "script/crs_builtins.h"
#include "script/crs_host.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define CRS_MAX_SYMBOLS 256
#define CRS_MAX_MATCH_PATTERNS 64

struct crs_symbol {
    const char *name;
    const struct crs_type *type;
    int slot;
    bool is_mut;
};

struct checker {
    struct crs_ast *ast;
    struct dmfm_arena *arena;
    struct crs_diag *diag;
    bool failed;
    struct crs_symbol syms[CRS_MAX_SYMBOLS];
    int nsyms;
    int next_slot;
    bool in_function;
    bool infer_return;
    const struct crs_type *return_type;
    const struct crs_type *block_expected;
    const struct crs_type *block_result_type;
};

static void checker_fail(struct checker *c, int line, int col, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));

static void checker_fail(struct checker *c, int line, int col, const char *fmt, ...)
{
    if (c->failed) {
        return;
    }
    c->failed = true;
    if (c->diag != NULL) {
        c->diag->line = line;
        c->diag->col = col;
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(c->diag->message, sizeof(c->diag->message), fmt, ap);
        va_end(ap);
    }
}

static bool is_reserved_name(const char *name)
{
    return name != NULL && strcmp(name, "document") == 0;
}

static struct crs_fn *find_function(struct crs_ast *ast, const char *name)
{
    for (struct crs_fn *fn = ast->functions; fn != NULL; fn = fn->next) {
        if (strcmp(fn->name, name) == 0) {
            return fn;
        }
    }
    return NULL;
}

static int find_symbol(struct checker *c, const char *name)
{
    for (int i = c->nsyms - 1; i >= 0; i--) {
        if (strcmp(c->syms[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static bool add_symbol(struct checker *c, const char *name, const struct crs_type *type,
                       int slot, bool is_mut, int line, int col)
{
    if (is_reserved_name(name)) {
        checker_fail(c, line, col, "'%s' is a reserved browser object name", name);
        return false;
    }
    if (c->nsyms >= CRS_MAX_SYMBOLS) {
        checker_fail(c, line, col, "too many local variables");
        return false;
    }
    struct crs_symbol *sym = &c->syms[c->nsyms++];
    sym->name = name;
    sym->type = type;
    sym->slot = slot;
    sym->is_mut = is_mut;
    return true;
}

static int alloc_slot(struct checker *c, int line, int col)
{
    if (c->next_slot >= CRS_MAX_SYMBOLS) {
        checker_fail(c, line, col, "too many local variables");
        return 0;
    }
    return c->next_slot++;
}

static const struct crs_type *type_vec(struct checker *c, const struct crs_type *elem)
{
    const struct crs_type *args[1] = { elem };
    return crs_type_ctor(c->arena, CRS_TYPE_VEC, args, 1);
}

static const struct crs_type *type_option(struct checker *c, const struct crs_type *elem)
{
    const struct crs_type *args[1] = { elem };
    return crs_type_ctor(c->arena, CRS_TYPE_OPTION, args, 1);
}

static const struct crs_type *type_iterator(struct checker *c, const struct crs_type *elem)
{
    const struct crs_type *args[1] = { elem };
    return crs_type_ctor(c->arena, CRS_TYPE_ITERATOR, args, 1);
}

static const struct crs_type *type_tuple2(struct checker *c, const struct crs_type *a,
                                          const struct crs_type *b)
{
    const struct crs_type *args[2] = { a, b };
    return crs_type_ctor(c->arena, CRS_TYPE_TUPLE, args, 2);
}

static const struct crs_type *function_type_of(struct checker *c,
                                               const struct crs_fn *fn)
{
    const struct crs_type *params[CRS_MAX_FN_PARAMS];
    int n = fn->nparams;
    if (n > CRS_MAX_FN_PARAMS) {
        n = CRS_MAX_FN_PARAMS;
    }
    int i = 0;
    for (const struct crs_param *p = fn->params; p != NULL && i < n; p = p->next, i++) {
        params[i] = p->type != NULL ? p->type : crs_type_of(CRS_TYPE_ERROR);
    }
    return crs_type_fn(c->arena, params, n, fn->return_type);
}

static const struct crs_type *check_expr(struct checker *c, struct crs_expr *e);
static const struct crs_type *check_expr_expected(struct checker *c, struct crs_expr *e,
                                                  const struct crs_type *expected);
static const struct crs_type *check_block(struct checker *c, struct crs_block *block,
                                          bool function_body);

static bool check_same_type(struct checker *c, int line, int col,
                            const struct crs_type *actual, const struct crs_type *expected,
                            const char *context)
{
    if (actual == NULL || expected == NULL ||
        crs_type_is(actual, CRS_TYPE_ERROR) || crs_type_is(expected, CRS_TYPE_ERROR)) {
        return false;
    }
    if (!crs_type_equal(actual, expected)) {
        char abuf[96];
        char ebuf[96];
        checker_fail(c, line, col, "%s: expected %s, found %s", context,
                     crs_type_describe(expected, ebuf, sizeof(ebuf)),
                     crs_type_describe(actual, abuf, sizeof(abuf)));
        return false;
    }
    return true;
}

static bool expr_root_mutable(struct checker *c, const struct crs_expr *e)
{
    if (e == NULL) {
        return false;
    }
    if (e->kind == CRS_EXPR_IDENT) {
        int si = find_symbol(c, e->as.ident.name);
        return si >= 0 && c->syms[si].is_mut;
    }
    if (e->kind == CRS_EXPR_INDEX) {
        return expr_root_mutable(c, e->as.index.base);
    }
    if (e->kind == CRS_EXPR_TUPLE_FIELD) {
        return expr_root_mutable(c, e->as.tuple_field.base);
    }
    return false;
}

static bool map_key_type_ok(const struct crs_type *t)
{
    return crs_type_is(t, CRS_TYPE_BOOL) || crs_type_is(t, CRS_TYPE_I32) ||
           crs_type_is(t, CRS_TYPE_F64) || crs_type_is(t, CRS_TYPE_STRING) ||
           crs_type_is(t, CRS_TYPE_CHAR);
}

static bool check_arg(struct checker *c, struct crs_expr *arg,
                      const struct crs_type *expected, const char *context)
{
    const struct crs_type *at = check_expr_expected(c, arg, expected);
    if (c->failed) {
        return false;
    }
    return check_same_type(c, arg->line, arg->col, at, expected, context);
}

static const struct crs_type *check_callback_arg(struct checker *c,
                                                  struct crs_expr *arg,
                                                  const struct crs_type *param_type,
                                                  const struct crs_type *ret_expected,
                                                  bool *ok)
{
    const struct crs_type *params[1] = { param_type };
    const struct crs_type *expected =
        ret_expected != NULL ? crs_type_fn(c->arena, params, 1, ret_expected)
                             : crs_type_fn_infer(c->arena, params, 1);
    const struct crs_type *at = check_expr_expected(c, arg, expected);
    if (c->failed) {
        *ok = false;
        return crs_type_of(CRS_TYPE_ERROR);
    }
    if (!crs_type_is(at, CRS_TYPE_FUNCTION)) {
        char buf[96];
        checker_fail(c, arg->line, arg->col, "expected function callback, found %s",
                     crs_type_describe(at, buf, sizeof(buf)));
        *ok = false;
        return crs_type_of(CRS_TYPE_ERROR);
    }
    if (at->nparams != 1) {
        checker_fail(c, arg->line, arg->col, "callback must take 1 parameter");
        *ok = false;
        return crs_type_of(CRS_TYPE_ERROR);
    }
    if (!check_same_type(c, arg->line, arg->col, at->params[0], param_type,
                         "callback parameter")) {
        *ok = false;
        return crs_type_of(CRS_TYPE_ERROR);
    }
    const struct crs_type *ret = at->return_type != NULL ? at->return_type
                                                         : crs_type_of(CRS_TYPE_UNIT);
    if (ret_expected != NULL &&
        !check_same_type(c, arg->line, arg->col, ret, ret_expected, "callback return")) {
        *ok = false;
        return crs_type_of(CRS_TYPE_ERROR);
    }
    *ok = true;
    return ret;
}

static const struct crs_type *check_builtin_method(struct checker *c, struct crs_expr *e,
                                                   const struct crs_type *rtype)
{
    const char *name = e->as.method.name;
    int nargs = e->as.method.nargs;
    struct crs_expr_list *args = e->as.method.args;
    int id = -1;
    const struct crs_type *result = crs_type_of(CRS_TYPE_ERROR);
    bool mutating = false;

    if (crs_type_is(rtype, CRS_TYPE_VEC) || crs_type_is(rtype, CRS_TYPE_ARRAY)) {
        bool is_vec = crs_type_is(rtype, CRS_TYPE_VEC);
        const struct crs_type *elem =
            rtype->nargs > 0 ? rtype->args[0] : crs_type_of(CRS_TYPE_ERROR);
        if (strcmp(name, "len") == 0) {
            if (nargs != 0) {
                goto bad_args;
            }
            id = CRS_BM_LEN;
            result = crs_type_of(CRS_TYPE_I32);
        } else if (strcmp(name, "is_empty") == 0) {
            if (nargs != 0) {
                goto bad_args;
            }
            id = CRS_BM_IS_EMPTY;
            result = crs_type_of(CRS_TYPE_BOOL);
        } else if (strcmp(name, "get") == 0) {
            if (nargs != 1 ||
                !check_arg(c, args->expr, crs_type_of(CRS_TYPE_I32), "method argument")) {
                goto fail;
            }
            id = CRS_BM_GET;
            result = type_option(c, elem);
        } else if (strcmp(name, "iter") == 0) {
            if (nargs != 0) {
                goto bad_args;
            }
            id = CRS_BM_ITER;
            result = type_iterator(c, elem);
        } else if (is_vec && strcmp(name, "push") == 0) {
            mutating = true;
            if (nargs != 1 || !check_arg(c, args->expr, elem, "method argument")) {
                goto fail;
            }
            id = CRS_BM_PUSH;
            result = crs_type_of(CRS_TYPE_UNIT);
        } else if (is_vec && strcmp(name, "pop") == 0) {
            mutating = true;
            if (nargs != 0) {
                goto bad_args;
            }
            id = CRS_BM_POP;
            result = type_option(c, elem);
        } else if ((is_vec || crs_type_is(rtype, CRS_TYPE_ARRAY)) &&
                   strcmp(name, "set") == 0) {
            mutating = true;
            if (nargs != 2 ||
                !check_arg(c, args->expr, crs_type_of(CRS_TYPE_I32), "method argument") ||
                !check_arg(c, args->next->expr, elem, "method argument")) {
                goto fail;
            }
            id = CRS_BM_SET;
            result = crs_type_of(CRS_TYPE_UNIT);
        } else if (is_vec && strcmp(name, "insert") == 0) {
            mutating = true;
            if (nargs != 2 ||
                !check_arg(c, args->expr, crs_type_of(CRS_TYPE_I32), "method argument") ||
                !check_arg(c, args->next->expr, elem, "method argument")) {
                goto fail;
            }
            id = CRS_BM_INSERT;
            result = crs_type_of(CRS_TYPE_UNIT);
        } else if (is_vec && strcmp(name, "remove") == 0) {
            mutating = true;
            if (nargs != 1 ||
                !check_arg(c, args->expr, crs_type_of(CRS_TYPE_I32), "method argument")) {
                goto fail;
            }
            id = CRS_BM_REMOVE;
            result = elem;
        } else {
            char buf[96];
            checker_fail(c, e->line, e->col, "unknown %s method '%s'",
                         crs_type_describe(rtype, buf, sizeof(buf)), name);
            return crs_type_of(CRS_TYPE_ERROR);
        }
    } else if (crs_type_is(rtype, CRS_TYPE_MAP)) {
        const struct crs_type *key =
            rtype->nargs > 0 ? rtype->args[0] : crs_type_of(CRS_TYPE_ERROR);
        const struct crs_type *val =
            rtype->nargs > 1 ? rtype->args[1] : crs_type_of(CRS_TYPE_ERROR);
        if (strcmp(name, "len") == 0) {
            if (nargs != 0) {
                goto bad_args;
            }
            id = CRS_BM_LEN;
            result = crs_type_of(CRS_TYPE_I32);
        } else if (strcmp(name, "is_empty") == 0) {
            if (nargs != 0) {
                goto bad_args;
            }
            id = CRS_BM_IS_EMPTY;
            result = crs_type_of(CRS_TYPE_BOOL);
        } else if (strcmp(name, "insert") == 0) {
            mutating = true;
            if (nargs != 2 ||
                !check_arg(c, args->expr, key, "method argument") ||
                !check_arg(c, args->next->expr, val, "method argument")) {
                goto fail;
            }
            id = CRS_BM_MAP_INSERT;
            result = crs_type_of(CRS_TYPE_UNIT);
        } else if (strcmp(name, "get") == 0) {
            if (nargs != 1 || !check_arg(c, args->expr, key, "method argument")) {
                goto fail;
            }
            id = CRS_BM_MAP_GET;
            result = type_option(c, val);
        } else if (strcmp(name, "contains_key") == 0) {
            if (nargs != 1 || !check_arg(c, args->expr, key, "method argument")) {
                goto fail;
            }
            id = CRS_BM_MAP_CONTAINS_KEY;
            result = crs_type_of(CRS_TYPE_BOOL);
        } else if (strcmp(name, "remove") == 0) {
            mutating = true;
            if (nargs != 1 || !check_arg(c, args->expr, key, "method argument")) {
                goto fail;
            }
            id = CRS_BM_MAP_REMOVE;
            result = type_option(c, val);
        } else if (strcmp(name, "iter") == 0) {
            if (nargs != 0) {
                goto bad_args;
            }
            id = CRS_BM_MAP_ITER;
            result = type_iterator(c, type_tuple2(c, key, val));
        } else {
            char buf[96];
            checker_fail(c, e->line, e->col, "unknown %s method '%s'",
                         crs_type_describe(rtype, buf, sizeof(buf)), name);
            return crs_type_of(CRS_TYPE_ERROR);
        }
    } else if (crs_type_is(rtype, CRS_TYPE_ITERATOR)) {
        const struct crs_type *elem =
            rtype->nargs > 0 ? rtype->args[0] : crs_type_of(CRS_TYPE_ERROR);
        if (strcmp(name, "map") == 0) {
            if (nargs != 1) {
                goto bad_args;
            }
            bool ok = false;
            const struct crs_type *ret = check_callback_arg(
                c, args->expr, elem, NULL, &ok);
            if (!ok) {
                goto fail;
            }
            id = CRS_BM_ITER_MAP;
            result = type_iterator(c, ret);
        } else if (strcmp(name, "filter") == 0) {
            if (nargs != 1) {
                goto bad_args;
            }
            bool ok = false;
            check_callback_arg(c, args->expr, elem, crs_type_of(CRS_TYPE_BOOL), &ok);
            if (!ok) {
                goto fail;
            }
            id = CRS_BM_ITER_FILTER;
            result = type_iterator(c, elem);
        } else if (strcmp(name, "take") == 0 || strcmp(name, "skip") == 0) {
            if (nargs != 1 ||
                !check_arg(c, args->expr, crs_type_of(CRS_TYPE_I32), "method argument")) {
                goto fail;
            }
            id = strcmp(name, "take") == 0 ? CRS_BM_ITER_TAKE : CRS_BM_ITER_SKIP;
            result = type_iterator(c, elem);
        } else if (strcmp(name, "find") == 0) {
            if (nargs != 1) {
                goto bad_args;
            }
            bool ok = false;
            check_callback_arg(c, args->expr, elem, crs_type_of(CRS_TYPE_BOOL), &ok);
            if (!ok) {
                goto fail;
            }
            id = CRS_BM_ITER_FIND;
            result = type_option(c, elem);
        } else if (strcmp(name, "any") == 0 || strcmp(name, "all") == 0) {
            if (nargs != 1) {
                goto bad_args;
            }
            bool ok = false;
            check_callback_arg(c, args->expr, elem, crs_type_of(CRS_TYPE_BOOL), &ok);
            if (!ok) {
                goto fail;
            }
            id = strcmp(name, "any") == 0 ? CRS_BM_ITER_ANY : CRS_BM_ITER_ALL;
            result = crs_type_of(CRS_TYPE_BOOL);
        } else if (strcmp(name, "count") == 0) {
            if (nargs != 0) {
                goto bad_args;
            }
            id = CRS_BM_ITER_COUNT;
            result = crs_type_of(CRS_TYPE_I32);
        } else if (strcmp(name, "sum") == 0) {
            if (nargs != 0) {
                goto bad_args;
            }
            if (!crs_type_is(elem, CRS_TYPE_I32) && !crs_type_is(elem, CRS_TYPE_F64)) {
                checker_fail(c, e->line, e->col, "sum() requires an i32 or f64 iterator");
                return crs_type_of(CRS_TYPE_ERROR);
            }
            id = CRS_BM_ITER_SUM;
            result = elem;
        } else if (strcmp(name, "collect") == 0) {
            if (nargs != 0) {
                goto bad_args;
            }
            id = CRS_BM_ITER_COLLECT;
            result = type_vec(c, elem);
        } else if (strcmp(name, "for_each") == 0) {
            if (nargs != 1) {
                goto bad_args;
            }
            bool ok = false;
            check_callback_arg(c, args->expr, elem, crs_type_of(CRS_TYPE_UNIT), &ok);
            if (!ok) {
                goto fail;
            }
            id = CRS_BM_ITER_FOR_EACH;
            result = crs_type_of(CRS_TYPE_UNIT);
        } else {
            char buf[96];
            checker_fail(c, e->line, e->col, "unknown %s method '%s'",
                         crs_type_describe(rtype, buf, sizeof(buf)), name);
            return crs_type_of(CRS_TYPE_ERROR);
        }
    } else if (crs_type_is(rtype, CRS_TYPE_RNG)) {
        if (strcmp(name, "random_range") == 0) {
            mutating = true;
            if (nargs != 1 || args == NULL) {
                goto bad_args;
            }
            const struct crs_type *rt = check_expr(c, args->expr);
            if (c->failed) {
                return crs_type_of(CRS_TYPE_ERROR);
            }
            if (!crs_type_is(rt, CRS_TYPE_RANGE) || rt->nargs != 1 ||
                (!crs_type_is(rt->args[0], CRS_TYPE_I32) &&
                 !crs_type_is(rt->args[0], CRS_TYPE_F64))) {
                char buf[96];
                checker_fail(c, args->expr->line, args->expr->col,
                             "random_range expects a Range<i32> or Range<f64>, found %s",
                             crs_type_describe(rt, buf, sizeof(buf)));
                return crs_type_of(CRS_TYPE_ERROR);
            }
            id = CRS_BM_RNG_RANDOM_RANGE;
            result = rt->args[0];
        } else if (strcmp(name, "random") == 0) {
            mutating = true;
            if (nargs != 0) {
                goto bad_args;
            }
            id = CRS_BM_RNG_RANDOM;
            result = crs_type_of(CRS_TYPE_F64);
        } else if (strcmp(name, "random_bool") == 0) {
            mutating = true;
            if (nargs != 1 || args == NULL) {
                goto bad_args;
            }
            if (!check_arg(c, args->expr, crs_type_of(CRS_TYPE_F64), "method argument")) {
                goto fail;
            }
            id = CRS_BM_RNG_RANDOM_BOOL;
            result = crs_type_of(CRS_TYPE_BOOL);
        } else {
            char buf[96];
            checker_fail(c, e->line, e->col, "unknown %s method '%s'",
                         crs_type_describe(rtype, buf, sizeof(buf)), name);
            return crs_type_of(CRS_TYPE_ERROR);
        }
    }

    if (mutating && !expr_root_mutable(c, e->as.method.receiver)) {
        checker_fail(c, e->line, e->col,
                     "cannot call mutating method '%s' on an immutable binding", name);
        return crs_type_of(CRS_TYPE_ERROR);
    }
    e->as.method.is_builtin = true;
    e->as.method.host_method = id;
    e->as.method.document_receiver = false;
    return result;

bad_args:
    checker_fail(c, e->line, e->col, "method '%s' expects a different number of arguments",
                 name);
fail:
    return crs_type_of(CRS_TYPE_ERROR);
}

static const struct crs_type *check_method(struct checker *c, struct crs_expr *e)
{
    struct crs_expr *receiver = e->as.method.receiver;
    const struct crs_type *rtype = check_expr(c, receiver);
    if (c->failed) {
        return crs_type_of(CRS_TYPE_ERROR);
    }
    if (crs_type_is(rtype, CRS_TYPE_VEC) || crs_type_is(rtype, CRS_TYPE_ARRAY) ||
        crs_type_is(rtype, CRS_TYPE_MAP) || crs_type_is(rtype, CRS_TYPE_ITERATOR) ||
        crs_type_is(rtype, CRS_TYPE_RNG)) {
        return check_builtin_method(c, e, rtype);
    }
    if (!crs_type_is(rtype, CRS_TYPE_DOCUMENT) && !crs_type_is(rtype, CRS_TYPE_ELEMENT)) {
        char buf[80];
        checker_fail(c, e->line, e->col, "method '%s' is not available on %s",
                     e->as.method.name, crs_type_describe(rtype, buf, sizeof(buf)));
        return crs_type_of(CRS_TYPE_ERROR);
    }
    bool document_receiver = crs_type_is(rtype, CRS_TYPE_DOCUMENT);
    const struct crs_host_method_desc *desc =
        crs_host_method_find(e->as.method.name, document_receiver);
    if (desc == NULL) {
        checker_fail(c, e->line, e->col, "unknown %s method '%s'",
                     document_receiver ? "document" : "Element", e->as.method.name);
        return crs_type_of(CRS_TYPE_ERROR);
    }
    e->as.method.document_receiver = document_receiver;
    e->as.method.host_method = (int)desc->id;
    e->as.method.is_builtin = false;
    if (e->as.method.nargs != desc->nargs) {
        checker_fail(c, e->line, e->col,
                     "method '%s' expects %d argument%s, got %d", desc->name,
                     desc->nargs, desc->nargs == 1 ? "" : "s", e->as.method.nargs);
        return crs_type_of(CRS_TYPE_ERROR);
    }
    int idx = 0;
    for (struct crs_expr_list *arg = e->as.method.args; arg != NULL; arg = arg->next, idx++) {
        const struct crs_type *expected = crs_type_of(desc->arg_types[idx]);
        if (idx == desc->callback_arg_index) {
            expected = crs_type_fn(c->arena, NULL, 0, crs_type_of(CRS_TYPE_UNIT));
        }
        const struct crs_type *at = check_expr_expected(c, arg->expr, expected);
        if (c->failed) {
            return crs_type_of(CRS_TYPE_ERROR);
        }
        check_same_type(c, arg->expr->line, arg->expr->col, at, expected,
                        "method argument");
        if (c->failed) {
            return crs_type_of(CRS_TYPE_ERROR);
        }
    }
    return crs_type_of(desc->return_type);
}

static const struct crs_type *check_closure(struct checker *c, struct crs_expr *e,
                                            const struct crs_type *expected)
{
    const struct crs_type *expected_fn = NULL;
    if (expected != NULL && crs_type_is(expected, CRS_TYPE_FUNCTION)) {
        expected_fn = expected;
    }
    if (expected_fn != NULL && expected_fn->nparams != e->as.closure.nparams) {
        checker_fail(c, e->line, e->col,
                     "closure has %d parameter%s but expected function type has %d",
                     e->as.closure.nparams, e->as.closure.nparams == 1 ? "" : "s",
                     expected_fn->nparams);
        return crs_type_of(CRS_TYPE_ERROR);
    }
    bool expected_ret_known = expected_fn != NULL && expected_fn->return_type != NULL &&
                              !crs_type_is(expected_fn->return_type, CRS_TYPE_ERROR);
    int saved_nsyms = c->nsyms;
    int saved_slot = c->next_slot;
    bool saved_in_function = c->in_function;
    bool saved_infer = c->infer_return;
    const struct crs_type *saved_return = c->return_type;
    const struct crs_type *saved_block_expected = c->block_expected;
    c->block_expected = NULL;

    c->in_function = true;
    c->infer_return = !expected_ret_known;
    c->return_type = expected_ret_known ? expected_fn->return_type : NULL;
    c->next_slot = 0;

    int idx = 0;
    for (struct crs_param *param = e->as.closure.params; param != NULL;
         param = param->next, idx++) {
        const struct crs_type *ptype = param->type;
        if (ptype == NULL) {
            if (expected_fn != NULL && idx < expected_fn->nparams &&
                expected_fn->params[idx] != NULL &&
                !crs_type_is(expected_fn->params[idx], CRS_TYPE_ERROR)) {
                ptype = expected_fn->params[idx];
            } else {
                ptype = crs_type_of(CRS_TYPE_I32);
            }
        }
        param->type = ptype;
        param->has_type = true;
        if (crs_type_is(ptype, CRS_TYPE_DOCUMENT)) {
            checker_fail(c, param->line, param->col,
                         "document cannot be passed as a parameter");
            break;
        }
        int slot = alloc_slot(c, param->line, param->col);
        if (c->failed) {
            break;
        }
        if (!add_symbol(c, param->name, ptype, slot, param->is_mut, param->line,
                        param->col)) {
            break;
        }
        param->slot = slot;
    }
    if (!c->failed) {
        check_block(c, e->as.closure.body, true);
    }
    const struct crs_type *ret = c->return_type;
    if (ret == NULL) {
        ret = crs_type_of(CRS_TYPE_UNIT);
    }
    c->nsyms = saved_nsyms;
    c->next_slot = saved_slot;
    c->in_function = saved_in_function;
    c->infer_return = saved_infer;
    c->return_type = saved_return;
    c->block_expected = saved_block_expected;
    if (c->failed) {
        return crs_type_of(CRS_TYPE_ERROR);
    }
    const struct crs_type *p_types[CRS_MAX_FN_PARAMS];
    int n = 0;
    for (const struct crs_param *p = e->as.closure.params; p != NULL && n < CRS_MAX_FN_PARAMS;
         p = p->next, n++) {
        p_types[n] = p->type != NULL ? p->type : crs_type_of(CRS_TYPE_I32);
    }
    const struct crs_type *ftype = crs_type_fn(c->arena, p_types, n, ret);
    e->type = ftype;
    return ftype;
}

static const struct crs_type *check_constructor(struct checker *c, struct crs_expr *e,
                                                const struct crs_type *expected)
{
    enum crs_constructor_kind kind = e->as.constructor.kind;
    struct crs_expr *payload = e->as.constructor.payload;
    if (kind == CRS_CTOR_NONE) {
        if (expected != NULL && crs_type_is(expected, CRS_TYPE_OPTION) &&
            expected->nargs == 1) {
            return expected;
        }
        checker_fail(c, e->line, e->col,
                     "cannot infer Option type for None; add a type annotation");
        return crs_type_of(CRS_TYPE_ERROR);
    }
    if (kind == CRS_CTOR_SOME) {
        const struct crs_type *expected_elem = NULL;
        if (expected != NULL && crs_type_is(expected, CRS_TYPE_OPTION) &&
            expected->nargs == 1) {
            expected_elem = expected->args[0];
        }
        const struct crs_type *pt = check_expr_expected(c, payload, expected_elem);
        if (c->failed) {
            return crs_type_of(CRS_TYPE_ERROR);
        }
        if (expected_elem != NULL) {
            check_same_type(c, payload->line, payload->col, pt, expected_elem,
                            "Some payload");
            if (c->failed) {
                return crs_type_of(CRS_TYPE_ERROR);
            }
            return expected;
        }
        return type_option(c, pt);
    }
    if (kind == CRS_CTOR_OK || kind == CRS_CTOR_ERR) {
        if (expected == NULL || !crs_type_is(expected, CRS_TYPE_RESULT) ||
            expected->nargs != 2) {
            checker_fail(c, e->line, e->col,
                         "cannot infer Result type for %s; add a type annotation",
                         kind == CRS_CTOR_OK ? "Ok" : "Err");
            return crs_type_of(CRS_TYPE_ERROR);
        }
        const struct crs_type *payload_expected =
            kind == CRS_CTOR_OK ? expected->args[0] : expected->args[1];
        const struct crs_type *pt = check_expr_expected(c, payload, payload_expected);
        if (c->failed) {
            return crs_type_of(CRS_TYPE_ERROR);
        }
        check_same_type(c, payload->line, payload->col, pt, payload_expected,
                        kind == CRS_CTOR_OK ? "Ok payload" : "Err payload");
        if (c->failed) {
            return crs_type_of(CRS_TYPE_ERROR);
        }
        return expected;
    }
    return crs_type_of(CRS_TYPE_ERROR);
}

static bool pattern_is_catchall(const struct crs_pattern *p)
{
    return p != NULL && (p->kind == CRS_PAT_WILDCARD || p->kind == CRS_PAT_BIND);
}

static bool check_pattern(struct checker *c, struct crs_pattern *pat,
                          const struct crs_type *type)
{
    if (pat == NULL || type == NULL) {
        return false;
    }
    if (pattern_is_catchall(pat)) {
        if (pat->kind == CRS_PAT_BIND) {
            int slot = alloc_slot(c, pat->line, pat->col);
            if (c->failed) {
                return false;
            }
            if (!add_symbol(c, pat->name, type, slot, false, pat->line, pat->col)) {
                return false;
            }
        }
        return true;
    }
    switch (pat->kind) {
    case CRS_PAT_BOOL:
        return check_same_type(c, pat->line, pat->col, crs_type_of(CRS_TYPE_BOOL), type,
                               "match pattern");
    case CRS_PAT_INT:
        return check_same_type(c, pat->line, pat->col, crs_type_of(CRS_TYPE_I32), type,
                               "match pattern");
    case CRS_PAT_FLOAT:
        return check_same_type(c, pat->line, pat->col, crs_type_of(CRS_TYPE_F64), type,
                               "match pattern");
    case CRS_PAT_STRING:
        return check_same_type(c, pat->line, pat->col, crs_type_of(CRS_TYPE_STRING), type,
                               "match pattern");
    case CRS_PAT_CHAR:
        return check_same_type(c, pat->line, pat->col, crs_type_of(CRS_TYPE_CHAR), type,
                               "match pattern");
    case CRS_PAT_OPTION_SOME:
    case CRS_PAT_OPTION_NONE:
        if (!crs_type_is(type, CRS_TYPE_OPTION) || type->nargs != 1) {
            checker_fail(c, pat->line, pat->col, "Option pattern does not match %s",
                         crs_type_describe(type, (char[96]){ 0 }, 96));
            return false;
        }
        if (pat->kind == CRS_PAT_OPTION_NONE) {
            if (pat->nsub != 0) {
                checker_fail(c, pat->line, pat->col, "None pattern takes no payload");
                return false;
            }
            return true;
        }
        if (pat->nsub != 1) {
            checker_fail(c, pat->line, pat->col, "Some pattern expects one payload");
            return false;
        }
        return check_pattern(c, pat->subs->pattern, type->args[0]);
    case CRS_PAT_RESULT_OK:
    case CRS_PAT_RESULT_ERR:
        if (!crs_type_is(type, CRS_TYPE_RESULT) || type->nargs != 2) {
            checker_fail(c, pat->line, pat->col, "Result pattern does not match %s",
                         crs_type_describe(type, (char[96]){ 0 }, 96));
            return false;
        }
        if (pat->nsub != 1) {
            checker_fail(c, pat->line, pat->col, "Result pattern expects one payload");
            return false;
        }
        return check_pattern(c, pat->subs->pattern,
                             pat->kind == CRS_PAT_RESULT_OK ? type->args[0] : type->args[1]);
    case CRS_PAT_TUPLE:
        if (!crs_type_is(type, CRS_TYPE_TUPLE) || pat->nsub != type->nargs) {
            checker_fail(c, pat->line, pat->col,
                         "tuple pattern arity does not match %s",
                         crs_type_describe(type, (char[96]){ 0 }, 96));
            return false;
        }
        {
            const struct crs_pattern_list *sub = pat->subs;
            for (int i = 0; i < pat->nsub; i++, sub = sub->next) {
                if (sub == NULL || !check_pattern(c, sub->pattern, type->args[i])) {
                    return false;
                }
            }
        }
        return true;
    default:
        break;
    }
    return false;
}

#define CRS_PAT_MATRIX_COLS 16
#define CRS_PAT_MATRIX_MAX_DEPTH 12

struct crs_pat_matrix_row {
    const struct crs_pattern *cells[CRS_PAT_MATRIX_COLS];
};

static const struct crs_pattern g_catchall_pattern = { .kind = CRS_PAT_WILDCARD };

static bool matrix_exhaustive(const struct crs_pat_matrix_row *rows, int nrows,
                              int ncols, const struct crs_type *const *types,
                              int depth)
{
    if (depth > CRS_PAT_MATRIX_MAX_DEPTH) {
        return false;
    }
    if (ncols == 0) {
        return nrows > 0;
    }
    if (nrows <= 0) {
        return false;
    }
    const struct crs_type *type = types[0];
    if (type == NULL) {
        return false;
    }
    if (crs_type_is(type, CRS_TYPE_BOOL)) {
        for (int val = 0; val < 2; val++) {
            struct crs_pat_matrix_row next[CRS_MAX_MATCH_PATTERNS];
            int nnext = 0;
            for (int r = 0; r < nrows; r++) {
                const struct crs_pattern *cell = rows[r].cells[0];
                bool matches = pattern_is_catchall(cell) ||
                               (cell != NULL && cell->kind == CRS_PAT_BOOL &&
                                (cell->bool_value ? 1 : 0) == val);
                if (!matches || nnext >= CRS_MAX_MATCH_PATTERNS) {
                    continue;
                }
                dmfm_memset(&next[nnext], 0, sizeof(next[nnext]));
                for (int j = 1; j < ncols; j++) {
                    next[nnext].cells[j - 1] = rows[r].cells[j];
                }
                nnext++;
            }
            if (!matrix_exhaustive(next, nnext, ncols - 1, types + 1, depth + 1)) {
                return false;
            }
        }
        return true;
    }
    if (crs_type_is(type, CRS_TYPE_OPTION) && type->nargs == 1) {
        /* None variant (no payload). */
        {
            struct crs_pat_matrix_row next[CRS_MAX_MATCH_PATTERNS];
            int nnext = 0;
            for (int r = 0; r < nrows; r++) {
                const struct crs_pattern *cell = rows[r].cells[0];
                bool matches = pattern_is_catchall(cell) ||
                               (cell != NULL && cell->kind == CRS_PAT_OPTION_NONE);
                if (!matches || nnext >= CRS_MAX_MATCH_PATTERNS) {
                    continue;
                }
                dmfm_memset(&next[nnext], 0, sizeof(next[nnext]));
                for (int j = 1; j < ncols; j++) {
                    next[nnext].cells[j - 1] = rows[r].cells[j];
                }
                nnext++;
            }
            if (!matrix_exhaustive(next, nnext, ncols - 1, types + 1, depth + 1)) {
                return false;
            }
        }
        /* Some(payload) variant. */
        {
            struct crs_pat_matrix_row next[CRS_MAX_MATCH_PATTERNS];
            int nnext = 0;
            for (int r = 0; r < nrows; r++) {
                const struct crs_pattern *cell = rows[r].cells[0];
                const struct crs_pattern *sub = NULL;
                if (pattern_is_catchall(cell)) {
                    sub = &g_catchall_pattern;
                } else if (cell != NULL && cell->kind == CRS_PAT_OPTION_SOME &&
                           cell->nsub == 1 && cell->subs != NULL) {
                    sub = cell->subs->pattern;
                }
                if (sub == NULL || nnext >= CRS_MAX_MATCH_PATTERNS) {
                    continue;
                }
                dmfm_memset(&next[nnext], 0, sizeof(next[nnext]));
                next[nnext].cells[0] = sub;
                for (int j = 1; j < ncols; j++) {
                    next[nnext].cells[j] = rows[r].cells[j];
                }
                nnext++;
            }
            struct crs_type const *next_types[CRS_PAT_MATRIX_COLS + 1];
            next_types[0] = type->args[0];
            for (int j = 1; j < ncols; j++) {
                next_types[j] = types[j];
            }
            if (!matrix_exhaustive(next, nnext, ncols, next_types, depth + 1)) {
                return false;
            }
        }
        return true;
    }
    if (crs_type_is(type, CRS_TYPE_RESULT) && type->nargs == 2) {
        for (int variant = 0; variant < 2; variant++) {
            struct crs_pat_matrix_row next[CRS_MAX_MATCH_PATTERNS];
            int nnext = 0;
            enum crs_pattern_kind want =
                variant == 0 ? CRS_PAT_RESULT_OK : CRS_PAT_RESULT_ERR;
            for (int r = 0; r < nrows; r++) {
                const struct crs_pattern *cell = rows[r].cells[0];
                const struct crs_pattern *sub = NULL;
                if (pattern_is_catchall(cell)) {
                    sub = &g_catchall_pattern;
                } else if (cell != NULL && cell->kind == want && cell->nsub == 1 &&
                           cell->subs != NULL) {
                    sub = cell->subs->pattern;
                }
                if (sub == NULL || nnext >= CRS_MAX_MATCH_PATTERNS) {
                    continue;
                }
                dmfm_memset(&next[nnext], 0, sizeof(next[nnext]));
                next[nnext].cells[0] = sub;
                for (int j = 1; j < ncols; j++) {
                    next[nnext].cells[j] = rows[r].cells[j];
                }
                nnext++;
            }
            struct crs_type const *next_types[CRS_PAT_MATRIX_COLS + 1];
            next_types[0] = variant == 0 ? type->args[0] : type->args[1];
            for (int j = 1; j < ncols; j++) {
                next_types[j] = types[j];
            }
            if (!matrix_exhaustive(next, nnext, ncols, next_types, depth + 1)) {
                return false;
            }
        }
        return true;
    }
    if (crs_type_is(type, CRS_TYPE_TUPLE) && type->nargs > 0) {
        int arity = type->nargs;
        int newcols = ncols - 1 + arity;
        if (arity > CRS_PAT_MATRIX_COLS || newcols > CRS_PAT_MATRIX_COLS) {
            return false;
        }
        struct crs_pat_matrix_row next[CRS_MAX_MATCH_PATTERNS];
        int nnext = 0;
        for (int r = 0; r < nrows; r++) {
            const struct crs_pattern *cell = rows[r].cells[0];
            const struct crs_pattern *subs[CRS_MAX_TYPE_ARGS];
            bool ok = true;
            if (pattern_is_catchall(cell)) {
                for (int i = 0; i < arity; i++) {
                    subs[i] = &g_catchall_pattern;
                }
            } else if (cell != NULL && cell->kind == CRS_PAT_TUPLE &&
                       cell->nsub == arity) {
                const struct crs_pattern_list *node = cell->subs;
                for (int i = 0; i < arity; i++) {
                    if (node == NULL) {
                        ok = false;
                        break;
                    }
                    subs[i] = node->pattern;
                    node = node->next;
                }
            } else {
                ok = false;
            }
            if (!ok || nnext >= CRS_MAX_MATCH_PATTERNS) {
                continue;
            }
            dmfm_memset(&next[nnext], 0, sizeof(next[nnext]));
            for (int i = 0; i < arity; i++) {
                next[nnext].cells[i] = subs[i];
            }
            for (int j = 1; j < ncols; j++) {
                next[nnext].cells[arity + (j - 1)] = rows[r].cells[j];
            }
            nnext++;
        }
        struct crs_type const *next_types[CRS_PAT_MATRIX_COLS + 1];
        for (int i = 0; i < arity; i++) {
            next_types[i] = type->args[i];
        }
        for (int j = 1; j < ncols; j++) {
            next_types[arity + (j - 1)] = types[j];
        }
        return matrix_exhaustive(next, nnext, newcols, next_types, depth + 1);
    }
    /* Infinite-domain scalar types require a catch-all pattern in this column. */
    struct crs_pat_matrix_row next[CRS_MAX_MATCH_PATTERNS];
    int nnext = 0;
    for (int r = 0; r < nrows; r++) {
        const struct crs_pattern *cell = rows[r].cells[0];
        if (!pattern_is_catchall(cell) || nnext >= CRS_MAX_MATCH_PATTERNS) {
            continue;
        }
        dmfm_memset(&next[nnext], 0, sizeof(next[nnext]));
        for (int j = 1; j < ncols; j++) {
            next[nnext].cells[j - 1] = rows[r].cells[j];
        }
        nnext++;
    }
    if (nnext == 0) {
        return false;
    }
    return matrix_exhaustive(next, nnext, ncols - 1, types + 1, depth + 1);
}

static bool patterns_exhaustive(struct checker *c, const struct crs_type *type,
                                const struct crs_pattern *const *pats, int npats)
{
    (void)c;
    if (type == NULL || pats == NULL || npats <= 0) {
        return false;
    }
    struct crs_pat_matrix_row rows[CRS_MAX_MATCH_PATTERNS];
    dmfm_memset(rows, 0, sizeof(rows));
    int nrows = 0;
    for (int i = 0; i < npats && nrows < CRS_MAX_MATCH_PATTERNS; i++) {
        rows[nrows].cells[0] = pats[i];
        nrows++;
    }
    const struct crs_type *types[CRS_PAT_MATRIX_COLS + 1];
    dmfm_memset(types, 0, sizeof(types));
    types[0] = type;
    return matrix_exhaustive(rows, nrows, 1, types, 0);
}

static bool expr_can_infer_without_expected(const struct crs_expr *e)
{
    if (e == NULL) {
        return true;
    }
    switch (e->kind) {
    case CRS_EXPR_CONSTRUCTOR:
        if (e->as.constructor.kind != CRS_CTOR_SOME) {
            return false;
        }
        return expr_can_infer_without_expected(e->as.constructor.payload);
    case CRS_EXPR_VEC_LITERAL:
    case CRS_EXPR_ARRAY_LITERAL:
        if (e->as.sequence.nitems <= 0 || e->as.sequence.items == NULL) {
            return false;
        }
        return expr_can_infer_without_expected(e->as.sequence.items->expr);
    case CRS_EXPR_TUPLE:
        for (const struct crs_expr_list *node = e->as.sequence.items; node != NULL;
             node = node->next) {
            if (!expr_can_infer_without_expected(node->expr)) {
                return false;
            }
        }
        return true;
    case CRS_EXPR_STATIC_CALL:
    case CRS_EXPR_MATCH:
        return false;
    default:
        return true;
    }
}

static bool arm_can_infer_without_expected(const struct crs_match_arm *arm)
{
    if (arm == NULL) {
        return false;
    }
    if (arm->block != NULL) {
        return arm->block->tail == NULL ||
               expr_can_infer_without_expected(arm->block->tail);
    }
    return arm->expr != NULL && expr_can_infer_without_expected(arm->expr);
}

static bool check_match_arm(struct checker *c, struct crs_match_arm *arm,
                            const struct crs_type *scrutinee,
                            const struct crs_type *expected,
                            const struct crs_type **result)
{
    int saved_nsyms = c->nsyms;
    if (!check_pattern(c, arm->pattern, scrutinee)) {
        c->nsyms = saved_nsyms;
        return false;
    }
    const struct crs_type *arm_type = crs_type_of(CRS_TYPE_ERROR);
    if (arm->block != NULL) {
        const struct crs_type *saved_exp = c->block_expected;
        c->block_expected = expected;
        check_block(c, arm->block, false);
        arm_type = c->block_result_type != NULL ? c->block_result_type
                                                : crs_type_of(CRS_TYPE_UNIT);
        c->block_expected = saved_exp;
    } else {
        arm_type = check_expr_expected(c, arm->expr, expected);
    }
    if (c->failed) {
        c->nsyms = saved_nsyms;
        return false;
    }
    if (*result == NULL) {
        *result = arm_type;
    } else if (!check_same_type(c, arm->line, arm->col, arm_type, *result,
                                "match arm")) {
        c->nsyms = saved_nsyms;
        return false;
    }
    c->nsyms = saved_nsyms;
    return true;
}

static const struct crs_type *check_match(struct checker *c, struct crs_expr *e,
                                          const struct crs_type *expected)
{
    const struct crs_type *scrutinee = check_expr(c, e->as.match.scrutinee);
    if (c->failed) {
        return crs_type_of(CRS_TYPE_ERROR);
    }
    if (e->as.match.arms == NULL) {
        checker_fail(c, e->line, e->col, "match expression has no arms");
        return crs_type_of(CRS_TYPE_ERROR);
    }
    const struct crs_type *result = NULL;
    if (expected != NULL && !crs_type_is(expected, CRS_TYPE_ERROR)) {
        result = expected;
    }
    const struct crs_pattern *pats[CRS_MAX_MATCH_PATTERNS];
    int npats = 0;
    for (struct crs_match_arm *arm = e->as.match.arms; arm != NULL; arm = arm->next) {
        if (npats < CRS_MAX_MATCH_PATTERNS) {
            pats[npats++] = arm->pattern;
        }
    }
    struct crs_match_arm *seed = NULL;
    if (result == NULL) {
        for (struct crs_match_arm *arm = e->as.match.arms; arm != NULL;
             arm = arm->next) {
            if (arm_can_infer_without_expected(arm)) {
                seed = arm;
                break;
            }
        }
    }
    if (seed != NULL) {
        if (!check_match_arm(c, seed, scrutinee, NULL, &result)) {
            return crs_type_of(CRS_TYPE_ERROR);
        }
    }
    for (struct crs_match_arm *arm = e->as.match.arms; arm != NULL; arm = arm->next) {
        if (arm == seed) {
            continue;
        }
        if (!check_match_arm(c, arm, scrutinee, result, &result)) {
            return crs_type_of(CRS_TYPE_ERROR);
        }
    }
    if (!patterns_exhaustive(c, scrutinee, pats, npats)) {
        checker_fail(c, e->line, e->col, "non-exhaustive match expression");
        return crs_type_of(CRS_TYPE_ERROR);
    }
    return result != NULL ? result : crs_type_of(CRS_TYPE_UNIT);
}

static const struct crs_type *check_expr_expected(struct checker *c, struct crs_expr *e,
                                                  const struct crs_type *expected)
{
    if (e != NULL && e->kind == CRS_EXPR_CLOSURE) {
        return check_closure(c, e, expected);
    }
    if (e != NULL && e->kind == CRS_EXPR_MATCH) {
        return check_match(c, e, expected);
    }
    if (e != NULL && e->kind == CRS_EXPR_CONSTRUCTOR) {
        return check_constructor(c, e, expected);
    }
    if (e != NULL && expected != NULL &&
        (e->kind == CRS_EXPR_VEC_LITERAL || e->kind == CRS_EXPR_ARRAY_LITERAL ||
         e->kind == CRS_EXPR_TUPLE || e->kind == CRS_EXPR_STATIC_CALL ||
         e->kind == CRS_EXPR_RANGE)) {
        e->type = expected;
    }
    return check_expr(c, e);
}

static const struct crs_type *check_expr(struct checker *c, struct crs_expr *e)
{
    if (e == NULL || c->failed) {
        return crs_type_of(CRS_TYPE_ERROR);
    }
    const struct crs_type *type = crs_type_of(CRS_TYPE_ERROR);
    switch (e->kind) {
    case CRS_EXPR_INT:
        type = crs_type_of(CRS_TYPE_I32);
        break;
    case CRS_EXPR_FLOAT:
        type = crs_type_of(CRS_TYPE_F64);
        break;
    case CRS_EXPR_STRING:
        type = crs_type_of(CRS_TYPE_STRING);
        break;
    case CRS_EXPR_CHAR:
        type = crs_type_of(CRS_TYPE_CHAR);
        break;
    case CRS_EXPR_BOOL:
        type = crs_type_of(CRS_TYPE_BOOL);
        break;
    case CRS_EXPR_UNIT:
        type = crs_type_of(CRS_TYPE_UNIT);
        break;
    case CRS_EXPR_CLOSURE:
        type = check_closure(c, e, NULL);
        break;
    case CRS_EXPR_MATCH:
        type = check_match(c, e, NULL);
        break;
    case CRS_EXPR_CONSTRUCTOR:
        type = check_constructor(c, e, NULL);
        break;
    case CRS_EXPR_VEC_LITERAL:
    case CRS_EXPR_ARRAY_LITERAL: {
        bool is_vec = e->kind == CRS_EXPR_VEC_LITERAL;
        if (e->as.sequence.nitems == 0) {
            if (is_vec && crs_type_is(e->type, CRS_TYPE_VEC)) {
                type = e->type;
                break;
            }
            checker_fail(c, e->line, e->col,
                         is_vec
                             ? "cannot infer Vec type for empty vec![]; add a type annotation"
                             : "empty array literal is not allowed");
            return crs_type_of(CRS_TYPE_ERROR);
        }
        const struct crs_type *elem_expected = NULL;
        if (is_vec && crs_type_is(e->type, CRS_TYPE_VEC) && e->type->nargs == 1) {
            elem_expected = e->type->args[0];
        } else if (!is_vec && crs_type_is(e->type, CRS_TYPE_ARRAY) &&
                   e->type->nargs == 1) {
            elem_expected = e->type->args[0];
        }
        const struct crs_expr_list *node = e->as.sequence.items;
        const struct crs_type *elem_type = check_expr_expected(c, node->expr, elem_expected);
        if (c->failed) {
            return crs_type_of(CRS_TYPE_ERROR);
        }
        for (node = node->next; node != NULL; node = node->next) {
            if (!check_arg(c, node->expr, elem_type, "collection element")) {
                return crs_type_of(CRS_TYPE_ERROR);
            }
        }
        type = is_vec ? type_vec(c, elem_type)
                      : crs_type_array_of(c->arena, elem_type, e->as.sequence.nitems);
        break;
    }
    case CRS_EXPR_TUPLE: {
        const struct crs_expr_list *node = e->as.sequence.items;
        const struct crs_type *types[CRS_MAX_TYPE_ARGS];
        int n = 0;
        int expected_n = crs_type_is(e->type, CRS_TYPE_TUPLE) ? e->type->nargs : -1;
        for (; node != NULL; node = node->next, n++) {
            if (n >= CRS_MAX_TYPE_ARGS) {
                checker_fail(c, e->line, e->col, "too many tuple elements");
                return crs_type_of(CRS_TYPE_ERROR);
            }
            const struct crs_type *exp = (expected_n == e->as.sequence.nitems && n < expected_n)
                                             ? e->type->args[n]
                                             : NULL;
            types[n] = check_expr_expected(c, node->expr, exp);
            if (c->failed) {
                return crs_type_of(CRS_TYPE_ERROR);
            }
            if (exp != NULL &&
                !check_same_type(c, node->expr->line, node->expr->col, types[n], exp,
                                 "tuple element")) {
                return crs_type_of(CRS_TYPE_ERROR);
            }
        }
        type = crs_type_ctor(c->arena, CRS_TYPE_TUPLE, types, n);
        break;
    }
    case CRS_EXPR_INDEX: {
        const struct crs_type *base = check_expr(c, e->as.index.base);
        if (c->failed) {
            return crs_type_of(CRS_TYPE_ERROR);
        }
        const struct crs_type *idx = check_expr(c, e->as.index.index);
        if (c->failed) {
            return crs_type_of(CRS_TYPE_ERROR);
        }
        check_same_type(c, e->as.index.index->line, e->as.index.index->col, idx,
                        crs_type_of(CRS_TYPE_I32), "index expression");
        if (c->failed) {
            return crs_type_of(CRS_TYPE_ERROR);
        }
        if (!crs_type_is(base, CRS_TYPE_VEC) && !crs_type_is(base, CRS_TYPE_ARRAY)) {
            checker_fail(c, e->line, e->col, "cannot index value of type %s",
                         crs_type_describe(base, (char[96]){ 0 }, 96));
            return crs_type_of(CRS_TYPE_ERROR);
        }
        type = base->nargs > 0 ? base->args[0] : crs_type_of(CRS_TYPE_ERROR);
        break;
    }
    case CRS_EXPR_TUPLE_FIELD: {
        const struct crs_type *base = check_expr(c, e->as.tuple_field.base);
        if (c->failed) {
            return crs_type_of(CRS_TYPE_ERROR);
        }
        if (!crs_type_is(base, CRS_TYPE_TUPLE) || e->as.tuple_field.index < 0 ||
            e->as.tuple_field.index >= base->nargs) {
            checker_fail(c, e->line, e->col, "invalid tuple field .%d",
                         e->as.tuple_field.index);
            return crs_type_of(CRS_TYPE_ERROR);
        }
        type = base->args[e->as.tuple_field.index];
        break;
    }
    case CRS_EXPR_RANGE: {
        const struct crs_type *bound_expected = NULL;
        if (e->type != NULL && crs_type_is(e->type, CRS_TYPE_RANGE) &&
            e->type->nargs == 1) {
            bound_expected = e->type->args[0];
        }
        const struct crs_type *st =
            check_expr_expected(c, e->as.range.start, bound_expected);
        if (c->failed) {
            return crs_type_of(CRS_TYPE_ERROR);
        }
        if (!crs_type_is(st, CRS_TYPE_I32) && !crs_type_is(st, CRS_TYPE_F64)) {
            char buf[80];
            checker_fail(c, e->as.range.start->line, e->as.range.start->col,
                         "range bounds must be i32 or f64, found %s",
                         crs_type_describe(st, buf, sizeof(buf)));
            return crs_type_of(CRS_TYPE_ERROR);
        }
        const struct crs_type *et =
            check_expr_expected(c, e->as.range.end, st);
        if (c->failed) {
            return crs_type_of(CRS_TYPE_ERROR);
        }
        if (!check_same_type(c, e->as.range.end->line, e->as.range.end->col, et, st,
                             "range bound")) {
            return crs_type_of(CRS_TYPE_ERROR);
        }
        const struct crs_type *args[1] = { st };
        type = crs_type_ctor(c->arena, CRS_TYPE_RANGE, args, 1);
        break;
    }
    case CRS_EXPR_STATIC_CALL: {
        if (e->as.static_call.nargs != 0) {
            checker_fail(c, e->line, e->col, "%s::%s takes no arguments",
                         e->as.static_call.type_name, e->as.static_call.name);
            return crs_type_of(CRS_TYPE_ERROR);
        }
        if (strcmp(e->as.static_call.type_name, "Vec") == 0 &&
            strcmp(e->as.static_call.name, "new") == 0) {
            if (e->type != NULL && crs_type_is(e->type, CRS_TYPE_VEC) &&
                e->type->nargs == 1) {
                e->as.static_call.builtin_id = CRS_BM_STATIC_VEC_NEW;
                type = e->type;
                break;
            }
            checker_fail(c, e->line, e->col,
                         "cannot infer Vec type for Vec::new(); add a type annotation");
            return crs_type_of(CRS_TYPE_ERROR);
        }
        if (strcmp(e->as.static_call.type_name, "Map") == 0 &&
            strcmp(e->as.static_call.name, "new") == 0) {
            if (e->type != NULL && crs_type_is(e->type, CRS_TYPE_MAP) &&
                e->type->nargs == 2) {
                if (!map_key_type_ok(e->type->args[0])) {
                    checker_fail(c, e->line, e->col, "Map key type must be a primitive value");
                    return crs_type_of(CRS_TYPE_ERROR);
                }
                e->as.static_call.builtin_id = CRS_BM_STATIC_MAP_NEW;
                type = e->type;
                break;
            }
            checker_fail(c, e->line, e->col,
                         "cannot infer Map type for Map::new(); add a type annotation");
            return crs_type_of(CRS_TYPE_ERROR);
        }
        if (strcmp(e->as.static_call.type_name, "rand") == 0 &&
            strcmp(e->as.static_call.name, "rng") == 0) {
            e->as.static_call.builtin_id = CRS_BM_STATIC_RAND_RNG;
            type = crs_type_of(CRS_TYPE_RNG);
            break;
        }
        checker_fail(c, e->line, e->col, "unknown static method '%s::%s'",
                     e->as.static_call.type_name, e->as.static_call.name);
        return crs_type_of(CRS_TYPE_ERROR);
    }
    case CRS_EXPR_IDENT: {
        const char *name = e->as.ident.name;
        int si = find_symbol(c, name);
        if (si >= 0) {
            e->as.ident.slot = c->syms[si].slot;
            e->as.ident.is_mutable = c->syms[si].is_mut;
            e->as.ident.is_function_ref = false;
            e->as.ident.function_index = -1;
            type = c->syms[si].type;
        } else if (strcmp(name, "document") == 0) {
            e->as.ident.slot = -1;
            e->as.ident.is_mutable = false;
            e->as.ident.is_function_ref = false;
            e->as.ident.function_index = -1;
            type = crs_type_of(CRS_TYPE_DOCUMENT);
        } else {
            struct crs_fn *fn = find_function(c->ast, name);
            if (fn == NULL) {
                checker_fail(c, e->line, e->col, "undefined variable '%s'", name);
                return crs_type_of(CRS_TYPE_ERROR);
            }
            e->as.ident.slot = -1;
            e->as.ident.is_mutable = false;
            e->as.ident.is_function_ref = true;
            e->as.ident.function_index = fn->index;
            type = function_type_of(c, fn);
        }
        break;
    }
    case CRS_EXPR_CALL: {
        struct crs_expr *callee = e->as.call.callee;
        if (callee != NULL && callee->kind == CRS_EXPR_IDENT &&
            strcmp(callee->as.ident.name, "str") == 0 &&
            find_symbol(c, callee->as.ident.name) < 0 &&
            find_function(c->ast, callee->as.ident.name) == NULL) {
            if (e->as.call.nargs != 1 || e->as.call.args == NULL) {
                checker_fail(c, e->line, e->col, "str() expects exactly one argument");
                return crs_type_of(CRS_TYPE_ERROR);
            }
            const struct crs_type *at = check_expr(c, e->as.call.args->expr);
            if (c->failed) {
                return crs_type_of(CRS_TYPE_ERROR);
            }
            if (!crs_type_is(at, CRS_TYPE_BOOL) && !crs_type_is(at, CRS_TYPE_I32) &&
                !crs_type_is(at, CRS_TYPE_F64) && !crs_type_is(at, CRS_TYPE_STRING) &&
                !crs_type_is(at, CRS_TYPE_CHAR)) {
                char buf[80];
                checker_fail(c, e->line, e->col, "str() cannot convert %s",
                             crs_type_describe(at, buf, sizeof(buf)));
                return crs_type_of(CRS_TYPE_ERROR);
            }
            callee->as.ident.intrinsic = CRS_INTRINSIC_STR;
            callee->type = crs_type_of(CRS_TYPE_FUNCTION);
            type = crs_type_of(CRS_TYPE_STRING);
            break;
        }
        if (callee != NULL && callee->kind == CRS_EXPR_IDENT &&
            find_symbol(c, callee->as.ident.name) < 0 &&
            find_function(c->ast, callee->as.ident.name) == NULL) {
            const char *iname = callee->as.ident.name;
            bool is_timeout = strcmp(iname, "set_timeout") == 0;
            bool is_interval = strcmp(iname, "set_interval") == 0;
            if (is_timeout || is_interval) {
                if (e->as.call.nargs != 2 || e->as.call.args == NULL ||
                    e->as.call.args->next == NULL) {
                    checker_fail(c, e->line, e->col,
                                 "%s() expects 2 arguments, got %d", iname,
                                 e->as.call.nargs);
                    return crs_type_of(CRS_TYPE_ERROR);
                }
                if (!check_arg(c, e->as.call.args->expr, crs_type_of(CRS_TYPE_I32),
                               "timer delay")) {
                    return crs_type_of(CRS_TYPE_ERROR);
                }
                const struct crs_type *expected_cb =
                    crs_type_fn(c->arena, NULL, 0, crs_type_of(CRS_TYPE_UNIT));
                if (!check_arg(c, e->as.call.args->next->expr, expected_cb,
                               "timer callback")) {
                    return crs_type_of(CRS_TYPE_ERROR);
                }
                callee->as.ident.slot = -1;
                callee->as.ident.is_mutable = false;
                callee->as.ident.is_function_ref = false;
                callee->as.ident.function_index = -1;
                callee->as.ident.intrinsic =
                    is_timeout ? CRS_INTRINSIC_SET_TIMEOUT
                               : CRS_INTRINSIC_SET_INTERVAL;
                callee->type = crs_type_of(CRS_TYPE_FUNCTION);
                type = crs_type_of(CRS_TYPE_I32);
                break;
            }
            if (strcmp(iname, "clear_timer") == 0) {
                if (e->as.call.nargs != 1 || e->as.call.args == NULL) {
                    checker_fail(c, e->line, e->col,
                                 "clear_timer() expects 1 argument, got %d",
                                 e->as.call.nargs);
                    return crs_type_of(CRS_TYPE_ERROR);
                }
                if (!check_arg(c, e->as.call.args->expr, crs_type_of(CRS_TYPE_I32),
                               "timer id")) {
                    return crs_type_of(CRS_TYPE_ERROR);
                }
                callee->as.ident.slot = -1;
                callee->as.ident.is_mutable = false;
                callee->as.ident.is_function_ref = false;
                callee->as.ident.function_index = -1;
                callee->as.ident.intrinsic = CRS_INTRINSIC_CLEAR_TIMER;
                callee->type = crs_type_of(CRS_TYPE_FUNCTION);
                type = crs_type_of(CRS_TYPE_UNIT);
                break;
            }
        }
        if (callee != NULL && callee->kind == CRS_EXPR_IDENT &&
            find_symbol(c, callee->as.ident.name) < 0 &&
            find_function(c->ast, callee->as.ident.name) == NULL &&
            strcmp(callee->as.ident.name, "document") != 0) {
            checker_fail(c, e->line, e->col, "undefined function '%s'",
                         callee->as.ident.name);
            return crs_type_of(CRS_TYPE_ERROR);
        }
        const struct crs_type *ctype = check_expr(c, callee);
        if (c->failed) {
            return crs_type_of(CRS_TYPE_ERROR);
        }
        if (!crs_type_is(ctype, CRS_TYPE_FUNCTION)) {
            char buf[80];
            checker_fail(c, e->line, e->col, "attempt to call value of type %s",
                         crs_type_describe(ctype, buf, sizeof(buf)));
            return crs_type_of(CRS_TYPE_ERROR);
        }
        if (e->as.call.nargs != ctype->nparams) {
            checker_fail(c, e->line, e->col,
                         "function value expects %d argument%s, got %d", ctype->nparams,
                         ctype->nparams == 1 ? "" : "s", e->as.call.nargs);
            return crs_type_of(CRS_TYPE_ERROR);
        }
        int idx = 0;
        for (struct crs_expr_list *arg = e->as.call.args; arg != NULL;
             arg = arg->next, idx++) {
            const struct crs_type *expected =
                idx < ctype->nparams ? ctype->params[idx] : crs_type_of(CRS_TYPE_ERROR);
            const struct crs_type *at = check_expr_expected(c, arg->expr, expected);
            if (c->failed) {
                return crs_type_of(CRS_TYPE_ERROR);
            }
            check_same_type(c, arg->expr->line, arg->expr->col, at, expected,
                            "function argument");
            if (c->failed) {
                return crs_type_of(CRS_TYPE_ERROR);
            }
        }
        type = ctype->return_type != NULL ? ctype->return_type : crs_type_of(CRS_TYPE_UNIT);
        break;
    }
    case CRS_EXPR_METHOD:
        type = check_method(c, e);
        break;
    case CRS_EXPR_UNARY: {
        const struct crs_type *ot = check_expr(c, e->as.unary.operand);
        if (c->failed) {
            return crs_type_of(CRS_TYPE_ERROR);
        }
        if (e->as.unary.op == CRS_UNOP_NEG) {
            if (!crs_type_is(ot, CRS_TYPE_I32) && !crs_type_is(ot, CRS_TYPE_F64)) {
                char buf[80];
                checker_fail(c, e->line, e->col,
                             "unary '-' requires i32 or f64, found %s",
                             crs_type_describe(ot, buf, sizeof(buf)));
                return crs_type_of(CRS_TYPE_ERROR);
            }
            type = ot;
        } else {
            if (!crs_type_is(ot, CRS_TYPE_BOOL)) {
                char buf[80];
                checker_fail(c, e->line, e->col,
                             "unary '!' requires bool, found %s",
                             crs_type_describe(ot, buf, sizeof(buf)));
                return crs_type_of(CRS_TYPE_ERROR);
            }
            type = crs_type_of(CRS_TYPE_BOOL);
        }
        break;
    }
    case CRS_EXPR_BINARY: {
        const struct crs_type *lt = check_expr(c, e->as.binary.left);
        if (c->failed) {
            return crs_type_of(CRS_TYPE_ERROR);
        }
        const struct crs_type *rt = check_expr(c, e->as.binary.right);
        if (c->failed) {
            return crs_type_of(CRS_TYPE_ERROR);
        }
        enum crs_binop op = e->as.binary.op;
        if (op == CRS_BINOP_AND || op == CRS_BINOP_OR) {
            if (!crs_type_is(lt, CRS_TYPE_BOOL) || !crs_type_is(rt, CRS_TYPE_BOOL)) {
                char lb[80];
                char rb[80];
                checker_fail(c, e->line, e->col,
                             "logical operator requires bool operands, found %s and %s",
                             crs_type_describe(lt, lb, sizeof(lb)),
                             crs_type_describe(rt, rb, sizeof(rb)));
                return crs_type_of(CRS_TYPE_ERROR);
            }
            type = crs_type_of(CRS_TYPE_BOOL);
            break;
        }
        if (op == CRS_BINOP_EQ || op == CRS_BINOP_NE) {
            if (!crs_type_equal(lt, rt) ||
                !(crs_type_is(lt, CRS_TYPE_BOOL) || crs_type_is(lt, CRS_TYPE_I32) ||
                  crs_type_is(lt, CRS_TYPE_F64) || crs_type_is(lt, CRS_TYPE_STRING) ||
                  crs_type_is(lt, CRS_TYPE_CHAR) || crs_type_is(lt, CRS_TYPE_ELEMENT))) {
                char lb[80];
                char rb[80];
                checker_fail(c, e->line, e->col,
                             "cannot compare %s and %s for equality",
                             crs_type_describe(lt, lb, sizeof(lb)),
                             crs_type_describe(rt, rb, sizeof(rb)));
                return crs_type_of(CRS_TYPE_ERROR);
            }
            type = crs_type_of(CRS_TYPE_BOOL);
            break;
        }
        if (op == CRS_BINOP_LT || op == CRS_BINOP_LE || op == CRS_BINOP_GT ||
            op == CRS_BINOP_GE) {
            if (!crs_type_equal(lt, rt) ||
                !(crs_type_is(lt, CRS_TYPE_I32) || crs_type_is(lt, CRS_TYPE_F64))) {
                checker_fail(c, e->line, e->col,
                             "ordering comparison requires matching i32 or f64 operands");
                return crs_type_of(CRS_TYPE_ERROR);
            }
            type = crs_type_of(CRS_TYPE_BOOL);
            break;
        }
        if (op == CRS_BINOP_ADD && crs_type_is(lt, CRS_TYPE_STRING) &&
            crs_type_is(rt, CRS_TYPE_STRING)) {
            type = crs_type_of(CRS_TYPE_STRING);
            break;
        }
        if (!crs_type_equal(lt, rt) ||
            !(crs_type_is(lt, CRS_TYPE_I32) || crs_type_is(lt, CRS_TYPE_F64))) {
            char lb[80];
            char rb[80];
            checker_fail(c, e->line, e->col,
                         "arithmetic requires matching i32/f64 operands, found %s and %s",
                         crs_type_describe(lt, lb, sizeof(lb)),
                         crs_type_describe(rt, rb, sizeof(rb)));
            return crs_type_of(CRS_TYPE_ERROR);
        }
        type = lt;
        break;
    }
    }
    e->type = type;
    return type;
}

static bool block_has_return(const struct crs_block *block)
{
    if (block == NULL) {
        return false;
    }
    for (const struct crs_stmt_list *node = block->stmts; node != NULL;
         node = node->next) {
        const struct crs_stmt *s = node->stmt;
        if (s->kind == CRS_STMT_RETURN) {
            return true;
        }
        if (s->kind == CRS_STMT_IF) {
            if (block_has_return(s->as.ifs.then_block) ||
                block_has_return(s->as.ifs.else_block)) {
                return true;
            }
        } else if (s->kind == CRS_STMT_WHILE) {
            if (block_has_return(s->as.whiles.body)) {
                return true;
            }
        }
    }
    return false;
}

static const struct crs_type *check_block(struct checker *c, struct crs_block *block,
                                          bool function_body)
{
    if (block == NULL || c->failed) {
        return crs_type_of(CRS_TYPE_ERROR);
    }
    int saved_nsyms = c->nsyms;
    for (struct crs_stmt_list *node = block->stmts; node != NULL; node = node->next) {
        if (c->failed) {
            break;
        }
        struct crs_stmt *s = node->stmt;
        switch (s->kind) {
        case CRS_STMT_LET: {
            const struct crs_type *expected =
                s->as.let.has_type ? s->as.let.decl_type : NULL;
            if (expected != NULL && crs_type_is(expected, CRS_TYPE_MAP) &&
                expected->nargs == 2 && !map_key_type_ok(expected->args[0])) {
                checker_fail(c, s->line, s->col, "Map key type must be a primitive value");
                break;
            }
            const struct crs_type *init_type =
                check_expr_expected(c, s->as.let.init, expected);
            if (c->failed) {
                break;
            }
            if (crs_type_is(init_type, CRS_TYPE_DOCUMENT)) {
                checker_fail(c, s->line, s->col, "cannot store document handle in a variable");
                break;
            }
            const struct crs_type *declared =
                s->as.let.has_type ? s->as.let.decl_type : init_type;
            if (s->as.let.has_type) {
                check_same_type(c, s->line, s->col, init_type, declared, "let initializer");
                if (c->failed) {
                    break;
                }
            }
            int slot = alloc_slot(c, s->line, s->col);
            if (c->failed) {
                break;
            }
            if (!add_symbol(c, s->as.let.name, declared, slot, s->as.let.is_mut,
                            s->line, s->col)) {
                break;
            }
            s->as.let.type = declared;
            s->as.let.slot = slot;
            break;
        }
        case CRS_STMT_ASSIGN: {
            struct crs_expr *target = s->as.assign.target;
            if (target->kind == CRS_EXPR_IDENT) {
                int si = find_symbol(c, target->as.ident.name);
                if (si < 0) {
                    checker_fail(c, s->line, s->col, "undefined variable '%s'",
                                 target->as.ident.name);
                    break;
                }
                if (!c->syms[si].is_mut) {
                    checker_fail(c, s->line, s->col,
                                 "cannot assign to immutable binding '%s'",
                                 target->as.ident.name);
                    break;
                }
                const struct crs_type *vt = check_expr_expected(c, s->as.assign.value,
                                                                c->syms[si].type);
                if (c->failed) {
                    break;
                }
                check_same_type(c, s->line, s->col, vt, c->syms[si].type, "assignment");
                if (c->failed) {
                    break;
                }
                target->type = c->syms[si].type;
                target->as.ident.slot = c->syms[si].slot;
                target->as.ident.is_mutable = true;
                s->as.assign.slot = c->syms[si].slot;
                s->as.assign.type = c->syms[si].type;
            } else if (target->kind == CRS_EXPR_INDEX) {
                if (!expr_root_mutable(c, target->as.index.base)) {
                    checker_fail(c, s->line, s->col,
                                 "cannot assign through an immutable binding");
                    break;
                }
                const struct crs_type *vt = check_expr_expected(c, target, NULL);
                if (c->failed) {
                    break;
                }
                if (!crs_type_is(vt, CRS_TYPE_I32) && !crs_type_is(vt, CRS_TYPE_F64) &&
                    !crs_type_is(vt, CRS_TYPE_BOOL) && !crs_type_is(vt, CRS_TYPE_STRING) &&
                    !crs_type_is(vt, CRS_TYPE_CHAR) && !crs_type_is(vt, CRS_TYPE_ELEMENT) &&
                    !crs_type_is(vt, CRS_TYPE_VEC) && !crs_type_is(vt, CRS_TYPE_ARRAY) &&
                    !crs_type_is(vt, CRS_TYPE_TUPLE) && !crs_type_is(vt, CRS_TYPE_MAP) &&
                    !crs_type_is(vt, CRS_TYPE_OPTION) && !crs_type_is(vt, CRS_TYPE_RESULT) &&
                    !crs_type_is(vt, CRS_TYPE_FUNCTION)) {
                    break;
                }
                const struct crs_type *val = check_expr_expected(c, s->as.assign.value, vt);
                if (c->failed) {
                    break;
                }
                check_same_type(c, s->line, s->col, val, vt, "assignment");
                if (c->failed) {
                    break;
                }
                s->as.assign.type = vt;
            } else {
                checker_fail(c, s->line, s->col, "invalid assignment target");
            }
            break;
        }
        case CRS_STMT_RETURN: {
            if (!c->in_function) {
                checker_fail(c, s->line, s->col, "return outside of a function");
                break;
            }
            const struct crs_type *vt =
                s->as.ret.value != NULL
                    ? check_expr_expected(c, s->as.ret.value, c->return_type)
                    : crs_type_of(CRS_TYPE_UNIT);
            if (c->failed) {
                break;
            }
            if (c->infer_return && c->return_type == NULL) {
                c->return_type = vt;
            } else {
                check_same_type(c, s->line, s->col, vt,
                                c->return_type != NULL ? c->return_type
                                                       : crs_type_of(CRS_TYPE_UNIT),
                                "return value");
            }
            break;
        }
        case CRS_STMT_IF: {
            const struct crs_type *ct = check_expr(c, s->as.ifs.cond);
            if (c->failed) {
                break;
            }
            check_same_type(c, s->as.ifs.cond->line, s->as.ifs.cond->col, ct,
                            crs_type_of(CRS_TYPE_BOOL), "if condition");
            if (c->failed) {
                break;
            }
            const struct crs_type *saved_exp = c->block_expected;
            c->block_expected = NULL;
            check_block(c, s->as.ifs.then_block, false);
            if (!c->failed && s->as.ifs.else_block != NULL) {
                check_block(c, s->as.ifs.else_block, false);
            }
            c->block_expected = saved_exp;
            break;
        }
        case CRS_STMT_WHILE: {
            const struct crs_type *ct = check_expr(c, s->as.whiles.cond);
            if (c->failed) {
                break;
            }
            check_same_type(c, s->as.whiles.cond->line, s->as.whiles.cond->col, ct,
                            crs_type_of(CRS_TYPE_BOOL), "while condition");
            if (c->failed) {
                break;
            }
            const struct crs_type *saved_exp = c->block_expected;
            c->block_expected = NULL;
            check_block(c, s->as.whiles.body, false);
            c->block_expected = saved_exp;
            break;
        }
        case CRS_STMT_EXPR:
            check_expr(c, s->as.expr.expr);
            break;
        }
    }
    const struct crs_type *result_type = crs_type_of(CRS_TYPE_UNIT);
    if (!c->failed && block->tail != NULL) {
        const struct crs_type *expected = c->block_expected;
        if (function_body && expected == NULL) {
            expected = c->return_type;
        }
        const struct crs_type *tt = check_expr_expected(c, block->tail, expected);
        if (!c->failed && function_body) {
            if (c->infer_return && c->return_type == NULL) {
                c->return_type = tt;
            } else {
                check_same_type(c, block->tail->line, block->tail->col, tt,
                                c->return_type != NULL ? c->return_type
                                                       : crs_type_of(CRS_TYPE_UNIT),
                                "function result");
            }
        }
        result_type = tt;
    }
    c->nsyms = saved_nsyms;
    c->block_result_type = c->failed ? crs_type_of(CRS_TYPE_ERROR) : result_type;
    return c->block_result_type;
}

static void check_function(struct checker *c, struct crs_fn *fn)
{
    c->nsyms = 0;
    c->next_slot = 0;
    c->in_function = true;
    c->infer_return = false;
    c->return_type = fn->return_type;
    c->block_expected = NULL;
    if (crs_type_is(fn->return_type, CRS_TYPE_ERROR) ||
        crs_type_is(fn->return_type, CRS_TYPE_DOCUMENT)) {
        checker_fail(c, fn->line, fn->col, "invalid function return type");
        return;
    }
    int slot = 0;
    for (struct crs_param *param = fn->params; param != NULL; param = param->next) {
        if (param->type == NULL || crs_type_is(param->type, CRS_TYPE_ERROR)) {
            return;
        }
        if (crs_type_is(param->type, CRS_TYPE_DOCUMENT)) {
            checker_fail(c, fn->line, fn->col, "document cannot be passed as a parameter");
            return;
        }
        if (!add_symbol(c, param->name, param->type, slot, param->is_mut, param->line,
                        param->col)) {
            return;
        }
        param->slot = slot;
        slot++;
        c->next_slot = slot;
    }
    if (!crs_type_is(fn->return_type, CRS_TYPE_UNIT) && fn->body.tail == NULL &&
        !block_has_return(&fn->body)) {
        char buf[96];
        checker_fail(c, fn->line, fn->col, "function '%s' must return %s", fn->name,
                     crs_type_describe(fn->return_type, buf, sizeof(buf)));
        return;
    }
    check_block(c, &fn->body, true);
    fn->local_count = c->next_slot;
}

int crs_check(struct crs_ast *ast, struct dmfm_arena *arena, struct crs_diag *diag)
{
    if (ast == NULL) {
        return -1;
    }
    if (diag != NULL) {
        dmfm_memset(diag, 0, sizeof(*diag));
    }
    struct checker c;
    dmfm_memset(&c, 0, sizeof(c));
    c.ast = ast;
    c.arena = arena;
    c.diag = diag;

    for (struct crs_fn *fn = ast->functions; fn != NULL; fn = fn->next) {
        for (struct crs_fn *other = fn->next; other != NULL; other = other->next) {
            if (strcmp(fn->name, other->name) == 0) {
                checker_fail(&c, other->line, other->col, "duplicate function '%s'",
                             other->name);
                return -1;
            }
        }
    }
    for (struct crs_fn *fn = ast->functions; fn != NULL; fn = fn->next) {
        check_function(&c, fn);
        if (c.failed) {
            return -1;
        }
    }
    c.nsyms = 0;
    c.next_slot = 0;
    c.in_function = false;
    c.infer_return = false;
    c.return_type = crs_type_of(CRS_TYPE_UNIT);
    c.block_expected = NULL;
    check_block(&c, &ast->main_block, false);
    ast->main_local_count = c.next_slot;
    return c.failed ? -1 : 0;
}
