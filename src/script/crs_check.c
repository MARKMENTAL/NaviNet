#include "script/crs_check.h"

#include "script/crs_host.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define CRS_MAX_SYMBOLS 256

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

static const struct crs_type *check_method(struct checker *c, struct crs_expr *e)
{
    struct crs_expr *receiver = e->as.method.receiver;
    const struct crs_type *rtype = check_expr(c, receiver);
    if (c->failed) {
        return crs_type_of(CRS_TYPE_ERROR);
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
            const struct crs_type *none[1];
            (void)none;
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
    int saved_nsyms = c->nsyms;
    int saved_slot = c->next_slot;
    bool saved_in_function = c->in_function;
    bool saved_infer = c->infer_return;
    const struct crs_type *saved_return = c->return_type;

    c->in_function = true;
    c->infer_return = expected_fn == NULL;
    c->return_type = expected_fn != NULL ? expected_fn->return_type : NULL;
    c->next_slot = 0;

    int idx = 0;
    for (struct crs_param *param = e->as.closure.params; param != NULL;
         param = param->next, idx++) {
        const struct crs_type *ptype = param->type;
        if (ptype == NULL) {
            if (expected_fn != NULL && idx < expected_fn->nparams) {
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
        if (!add_symbol(c, param->name, ptype, slot, false, param->line, param->col)) {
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

static const struct crs_type *check_expr_expected(struct checker *c, struct crs_expr *e,
                                                  const struct crs_type *expected)
{
    if (e != NULL && e->kind == CRS_EXPR_CLOSURE) {
        return check_closure(c, e, expected);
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
            find_symbol(c, callee->as.ident.name) < 0) {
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
            callee->as.ident.intrinsic = 1;
            callee->type = crs_type_of(CRS_TYPE_FUNCTION);
            type = crs_type_of(CRS_TYPE_STRING);
            break;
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
            int si = find_symbol(c, s->as.assign.name);
            if (si < 0) {
                checker_fail(c, s->line, s->col, "undefined variable '%s'",
                             s->as.assign.name);
                break;
            }
            if (!c->syms[si].is_mut) {
                checker_fail(c, s->line, s->col,
                             "cannot assign to immutable binding '%s'", s->as.assign.name);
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
            s->as.assign.slot = c->syms[si].slot;
            s->as.assign.type = c->syms[si].type;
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
            check_block(c, s->as.ifs.then_block, false);
            if (!c->failed && s->as.ifs.else_block != NULL) {
                check_block(c, s->as.ifs.else_block, false);
            }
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
            check_block(c, s->as.whiles.body, false);
            break;
        }
        case CRS_STMT_EXPR:
            check_expr(c, s->as.expr.expr);
            break;
        }
    }
    if (!c->failed && block->tail != NULL) {
        const struct crs_type *tt = check_expr(c, block->tail);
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
    }
    c->nsyms = saved_nsyms;
    return crs_type_of(CRS_TYPE_ERROR);
}

static void check_function(struct checker *c, struct crs_fn *fn)
{
    c->nsyms = 0;
    c->next_slot = 0;
    c->in_function = true;
    c->infer_return = false;
    c->return_type = fn->return_type;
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
        if (!add_symbol(c, param->name, param->type, slot, false, param->line, param->col)) {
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
    check_block(&c, &ast->main_block, false);
    ast->main_local_count = c.next_slot;
    return c.failed ? -1 : 0;
}
