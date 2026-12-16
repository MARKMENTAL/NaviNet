#include "script/crs_check.h"

#include "script/crs_host.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define CRS_MAX_SYMBOLS 128

struct crs_symbol {
    const char *name;
    enum crs_type_kind type;
    int slot;
    bool is_mut;
};

struct checker {
    struct crs_ast *ast;
    struct crs_diag *diag;
    bool failed;
    struct crs_symbol syms[CRS_MAX_SYMBOLS];
    int nsyms;
    int next_slot;
    bool in_function;
    enum crs_type_kind return_type;
    struct crs_fn *current_fn;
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

static bool add_symbol(struct checker *c, const char *name, enum crs_type_kind type,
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

static enum crs_type_kind check_expr(struct checker *c, struct crs_expr *e);
static enum crs_type_kind check_block(struct checker *c, struct crs_block *block,
                                      bool function_body);

static bool check_same_type(struct checker *c, int line, int col,
                            enum crs_type_kind actual, enum crs_type_kind expected,
                            const char *context)
{
    if (actual == CRS_TYPE_ERROR || expected == CRS_TYPE_ERROR) {
        return false;
    }
    if (actual != expected) {
        checker_fail(c, line, col, "%s: expected %s, found %s", context,
                     crs_type_name(expected), crs_type_name(actual));
        return false;
    }
    return true;
}

static enum crs_type_kind check_method(struct checker *c, struct crs_expr *e)
{
    struct crs_expr *receiver = e->as.method.receiver;
    enum crs_type_kind rtype = check_expr(c, receiver);
    if (c->failed) {
        return CRS_TYPE_ERROR;
    }
    if (rtype != CRS_TYPE_DOCUMENT && rtype != CRS_TYPE_ELEMENT) {
        checker_fail(c, e->line, e->col, "method '%s' is not available on %s",
                     e->as.method.name, crs_type_name(rtype));
        return CRS_TYPE_ERROR;
    }
    bool document_receiver = rtype == CRS_TYPE_DOCUMENT;
    const struct crs_host_method_desc *desc =
        crs_host_method_find(e->as.method.name, document_receiver);
    if (desc == NULL) {
        checker_fail(c, e->line, e->col, "unknown %s method '%s'",
                     document_receiver ? "document" : "Element", e->as.method.name);
        return CRS_TYPE_ERROR;
    }
    e->as.method.document_receiver = document_receiver;
    e->as.method.host_method = (int)desc->id;
    if (e->as.method.nargs != desc->nargs) {
        checker_fail(c, e->line, e->col,
                     "method '%s' expects %d argument%s, got %d", desc->name,
                     desc->nargs, desc->nargs == 1 ? "" : "s", e->as.method.nargs);
        return CRS_TYPE_ERROR;
    }
    int idx = 0;
    for (struct crs_expr_list *arg = e->as.method.args; arg != NULL; arg = arg->next, idx++) {
        enum crs_type_kind at = check_expr(c, arg->expr);
        if (c->failed) {
            return CRS_TYPE_ERROR;
        }
        if (idx < 3) {
            check_same_type(c, arg->expr->line, arg->expr->col, at, desc->arg_types[idx],
                            "method argument");
            if (c->failed) {
                return CRS_TYPE_ERROR;
            }
        }
    }
    return desc->return_type;
}

static enum crs_type_kind check_expr(struct checker *c, struct crs_expr *e)
{
    if (e == NULL || c->failed) {
        return CRS_TYPE_ERROR;
    }
    enum crs_type_kind type = CRS_TYPE_ERROR;
    switch (e->kind) {
    case CRS_EXPR_INT:
        type = CRS_TYPE_I32;
        break;
    case CRS_EXPR_FLOAT:
        type = CRS_TYPE_F64;
        break;
    case CRS_EXPR_STRING:
        type = CRS_TYPE_STRING;
        break;
    case CRS_EXPR_CHAR:
        type = CRS_TYPE_CHAR;
        break;
    case CRS_EXPR_BOOL:
        type = CRS_TYPE_BOOL;
        break;
    case CRS_EXPR_UNIT:
        type = CRS_TYPE_UNIT;
        break;
    case CRS_EXPR_IDENT: {
        const char *name = e->as.ident.name;
        int si = find_symbol(c, name);
        if (si >= 0) {
            e->as.ident.slot = c->syms[si].slot;
            e->as.ident.is_mutable = c->syms[si].is_mut;
            type = c->syms[si].type;
        } else if (strcmp(name, "document") == 0) {
            e->as.ident.slot = -1;
            e->as.ident.is_mutable = false;
            type = CRS_TYPE_DOCUMENT;
        } else {
            checker_fail(c, e->line, e->col, "undefined variable '%s'", name);
            return CRS_TYPE_ERROR;
        }
        break;
    }
    case CRS_EXPR_CALL: {
        if (strcmp(e->as.call.name, "str") == 0) {
            if (e->as.call.nargs != 1 || e->as.call.args == NULL) {
                checker_fail(c, e->line, e->col, "str() expects exactly one argument");
                return CRS_TYPE_ERROR;
            }
            enum crs_type_kind at = check_expr(c, e->as.call.args->expr);
            if (c->failed) {
                return CRS_TYPE_ERROR;
            }
            if (at != CRS_TYPE_BOOL && at != CRS_TYPE_I32 && at != CRS_TYPE_F64 &&
                at != CRS_TYPE_STRING && at != CRS_TYPE_CHAR) {
                checker_fail(c, e->line, e->col, "str() cannot convert %s",
                             crs_type_name(at));
                return CRS_TYPE_ERROR;
            }
            e->as.call.function_index = -1;
            type = CRS_TYPE_STRING;
            break;
        }
        struct crs_fn *fn = find_function(c->ast, e->as.call.name);
        if (fn == NULL) {
            checker_fail(c, e->line, e->col, "undefined function '%s'", e->as.call.name);
            return CRS_TYPE_ERROR;
        }
        e->as.call.function_index = fn->index;
        if (e->as.call.nargs != fn->nparams) {
            checker_fail(c, e->line, e->col,
                         "function '%s' expects %d argument%s, got %d", fn->name,
                         fn->nparams, fn->nparams == 1 ? "" : "s", e->as.call.nargs);
            return CRS_TYPE_ERROR;
        }
        int idx = 0;
        for (struct crs_expr_list *arg = e->as.call.args; arg != NULL;
             arg = arg->next, idx++) {
            enum crs_type_kind at = check_expr(c, arg->expr);
            if (c->failed) {
                return CRS_TYPE_ERROR;
            }
            struct crs_param *param = fn->params;
            for (int k = 0; k < idx && param != NULL; k++) {
                param = param->next;
            }
            if (param == NULL) {
                checker_fail(c, e->line, e->col, "too many arguments to '%s'", fn->name);
                return CRS_TYPE_ERROR;
            }
            check_same_type(c, arg->expr->line, arg->expr->col, at, param->type,
                            "function argument");
            if (c->failed) {
                return CRS_TYPE_ERROR;
            }
        }
        type = fn->return_type;
        break;
    }
    case CRS_EXPR_METHOD:
        type = check_method(c, e);
        break;
    case CRS_EXPR_UNARY: {
        enum crs_type_kind ot = check_expr(c, e->as.unary.operand);
        if (c->failed) {
            return CRS_TYPE_ERROR;
        }
        if (e->as.unary.op == CRS_UNOP_NEG) {
            if (ot != CRS_TYPE_I32 && ot != CRS_TYPE_F64) {
                checker_fail(c, e->line, e->col, "unary '-' requires i32 or f64, found %s",
                             crs_type_name(ot));
                return CRS_TYPE_ERROR;
            }
            type = ot;
        } else {
            if (ot != CRS_TYPE_BOOL) {
                checker_fail(c, e->line, e->col, "unary '!' requires bool, found %s",
                             crs_type_name(ot));
                return CRS_TYPE_ERROR;
            }
            type = CRS_TYPE_BOOL;
        }
        break;
    }
    case CRS_EXPR_BINARY: {
        enum crs_type_kind lt = check_expr(c, e->as.binary.left);
        if (c->failed) {
            return CRS_TYPE_ERROR;
        }
        enum crs_type_kind rt = check_expr(c, e->as.binary.right);
        if (c->failed) {
            return CRS_TYPE_ERROR;
        }
        enum crs_binop op = e->as.binary.op;
        if (op == CRS_BINOP_AND || op == CRS_BINOP_OR) {
            if (lt != CRS_TYPE_BOOL || rt != CRS_TYPE_BOOL) {
                checker_fail(c, e->line, e->col,
                             "logical operator requires bool operands, found %s and %s",
                             crs_type_name(lt), crs_type_name(rt));
                return CRS_TYPE_ERROR;
            }
            type = CRS_TYPE_BOOL;
            break;
        }
        if (op == CRS_BINOP_EQ || op == CRS_BINOP_NE) {
            if (lt != rt ||
                (lt != CRS_TYPE_BOOL && lt != CRS_TYPE_I32 && lt != CRS_TYPE_F64 &&
                 lt != CRS_TYPE_STRING && lt != CRS_TYPE_CHAR &&
                 lt != CRS_TYPE_ELEMENT)) {
                checker_fail(c, e->line, e->col,
                             "cannot compare %s and %s for equality",
                             crs_type_name(lt), crs_type_name(rt));
                return CRS_TYPE_ERROR;
            }
            type = CRS_TYPE_BOOL;
            break;
        }
        if (op == CRS_BINOP_LT || op == CRS_BINOP_LE || op == CRS_BINOP_GT ||
            op == CRS_BINOP_GE) {
            if (lt != rt || (lt != CRS_TYPE_I32 && lt != CRS_TYPE_F64)) {
                checker_fail(c, e->line, e->col,
                             "ordering comparison requires matching i32 or f64 operands");
                return CRS_TYPE_ERROR;
            }
            type = CRS_TYPE_BOOL;
            break;
        }
        if (op == CRS_BINOP_ADD && lt == CRS_TYPE_STRING && rt == CRS_TYPE_STRING) {
            type = CRS_TYPE_STRING;
            break;
        }
        if (lt != rt || (lt != CRS_TYPE_I32 && lt != CRS_TYPE_F64)) {
            checker_fail(c, e->line, e->col,
                         "arithmetic requires matching i32/f64 operands, found %s and %s",
                         crs_type_name(lt), crs_type_name(rt));
            return CRS_TYPE_ERROR;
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
    for (const struct crs_stmt_list *node = block->stmts; node != NULL; node = node->next) {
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

static enum crs_type_kind check_block(struct checker *c, struct crs_block *block,
                                      bool function_body)
{
    if (block == NULL || c->failed) {
        return CRS_TYPE_ERROR;
    }
    int saved_nsyms = c->nsyms;
    for (struct crs_stmt_list *node = block->stmts; node != NULL; node = node->next) {
        if (c->failed) {
            break;
        }
        struct crs_stmt *s = node->stmt;
        switch (s->kind) {
        case CRS_STMT_LET: {
            enum crs_type_kind init_type = check_expr(c, s->as.let.init);
            if (c->failed) {
                break;
            }
            if (init_type == CRS_TYPE_DOCUMENT) {
                checker_fail(c, s->line, s->col, "cannot store document handle in a variable");
                break;
            }
            enum crs_type_kind declared = s->as.let.has_type ? s->as.let.decl_type : init_type;
            if (s->as.let.has_type) {
                check_same_type(c, s->line, s->col, init_type, declared,
                                "let initializer");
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
            enum crs_type_kind vt = check_expr(c, s->as.assign.value);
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
            enum crs_type_kind vt = s->as.ret.value != NULL
                                        ? check_expr(c, s->as.ret.value)
                                        : CRS_TYPE_UNIT;
            if (c->failed) {
                break;
            }
            check_same_type(c, s->line, s->col, vt, c->return_type, "return value");
            break;
        }
        case CRS_STMT_IF: {
            enum crs_type_kind ct = check_expr(c, s->as.ifs.cond);
            if (c->failed) {
                break;
            }
            check_same_type(c, s->as.ifs.cond->line, s->as.ifs.cond->col, ct,
                            CRS_TYPE_BOOL, "if condition");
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
            enum crs_type_kind ct = check_expr(c, s->as.whiles.cond);
            if (c->failed) {
                break;
            }
            check_same_type(c, s->as.whiles.cond->line, s->as.whiles.cond->col, ct,
                            CRS_TYPE_BOOL, "while condition");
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
        enum crs_type_kind tt = check_expr(c, block->tail);
        if (!c->failed && function_body) {
            check_same_type(c, block->tail->line, block->tail->col, tt, c->return_type,
                            "function result");
        }
    }
    c->nsyms = saved_nsyms;
    return c->failed ? CRS_TYPE_ERROR : CRS_TYPE_UNIT;
}

static void check_function(struct checker *c, struct crs_fn *fn)
{
    c->nsyms = 0;
    c->next_slot = 0;
    c->in_function = true;
    c->return_type = fn->return_type;
    c->current_fn = fn;
    int slot = 0;
    for (struct crs_param *param = fn->params; param != NULL; param = param->next) {
        if (param->type == CRS_TYPE_ERROR) {
            return;
        }
        if (param->type == CRS_TYPE_DOCUMENT) {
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
    if (!fn->has_return_type && fn->body.tail != NULL) {
        /* unit-returning function with tail expression is validated in check_block */
    }
    if (fn->return_type == CRS_TYPE_ERROR) {
        return;
    }
    if (fn->return_type != CRS_TYPE_UNIT && fn->body.tail == NULL &&
        !block_has_return(&fn->body)) {
        checker_fail(c, fn->line, fn->col,
                     "function '%s' must return %s", fn->name,
                     crs_type_name(fn->return_type));
        return;
    }
    check_block(c, &fn->body, true);
    fn->local_count = c->next_slot;
    c->current_fn = NULL;
}

int crs_check(struct crs_ast *ast, struct crs_diag *diag)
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
    c.diag = diag;

    /* Duplicate function names. */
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

    /* Main script body. */
    c.nsyms = 0;
    c.next_slot = 0;
    c.in_function = false;
    c.return_type = CRS_TYPE_UNIT;
    c.current_fn = NULL;
    check_block(&c, &ast->main_block, false);
    ast->main_local_count = c.next_slot;
    return c.failed ? -1 : 0;
}
