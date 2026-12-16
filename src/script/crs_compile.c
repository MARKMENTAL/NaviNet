#include "script/crs_compile.h"

#include "platform/dmfm.h"

#include <stdio.h>
#include <string.h>

#define CRS_MAX_LOCALS 128
#define CRS_MAX_BINDING_DEPTH 128

struct compile_binding {
    const char *name;
    int slot;
};

struct compile_fn_ctx {
    int fn_index;
    struct compile_fn_ctx *parent;
    struct compile_binding bindings[CRS_MAX_LOCALS];
    int nbindings;
    int next_slot;
};

struct compiler {
    const struct crs_ast *ast;
    struct crs_program *program;
    int fn_index;
    struct crs_function *detached_fn;
    struct crs_diag *diag;
    bool failed;
};

static struct crs_function *current_fn(struct compiler *c)
{
    if (c->detached_fn != NULL) {
        return c->detached_fn;
    }
    if (c->fn_index < 0 || c->fn_index >= c->program->nfunctions) {
        return NULL;
    }
    return &c->program->functions[c->fn_index];
}

static void compile_fail(struct compiler *c, int line, int col, const char *msg)
{
    if (!c->failed) {
        c->failed = true;
        crs_diag_set(c->diag, line, col, "%s", msg);
    }
}

static int emit(struct compiler *c, enum crs_opcode op, int a, int b, int line, int col)
{
    if (c->failed) {
        return -1;
    }
    struct crs_function *fn = current_fn(c);
    if (fn == NULL) {
        compile_fail(c, line, col, "internal compiler error: missing function");
        return -1;
    }
    if (fn->code_len >= fn->code_cap) {
        int cap = fn->code_cap == 0 ? 64 : fn->code_cap * 2;
        struct crs_instr *code =
            dmfm_realloc(fn->code, (size_t)cap * sizeof(*code));
        if (code == NULL) {
            compile_fail(c, line, col, "out of memory compiling bytecode");
            return -1;
        }
        fn->code = code;
        fn->code_cap = cap;
    }
    int idx = fn->code_len++;
    struct crs_instr *ins = &fn->code[idx];
    ins->op = op;
    ins->a = a;
    ins->b = b;
    ins->line = line;
    ins->col = col;
    return idx;
}

static void patch_jump(struct compiler *c, int at, int target)
{
    struct crs_function *fn = current_fn(c);
    if (!c->failed && fn != NULL && at >= 0 && at < fn->code_len) {
        fn->code[at].a = target;
    }
}

static int add_const(struct compiler *c, struct crs_value value, int line, int col)
{
    if (c->failed) {
        return 0;
    }
    if (c->program->nconstants >= c->program->const_cap) {
        int cap = c->program->const_cap == 0 ? 32 : c->program->const_cap * 2;
        struct crs_value *consts =
            dmfm_realloc(c->program->constants, (size_t)cap * sizeof(*consts));
        if (consts == NULL) {
            compile_fail(c, line, col, "out of memory compiling constants");
            return 0;
        }
        c->program->constants = consts;
        c->program->const_cap = cap;
    }
    int idx = c->program->nconstants++;
    c->program->constants[idx] = value;
    return idx;
}

static int add_string_const(struct compiler *c, const char *text, int line, int col)
{
    if (text == NULL) {
        text = "";
    }
    for (int i = 0; i < c->program->nconstants; i++) {
        struct crs_value *v = &c->program->constants[i];
        if (v->type == CRS_VAL_STRING &&
            strcmp(v->as.string != NULL ? v->as.string : "", text) == 0) {
            return i;
        }
    }
    char *copy = dmfm_strdup(text);
    if (copy == NULL) {
        compile_fail(c, line, col, "out of memory compiling string constant");
        return 0;
    }
    return add_const(c, crs_value_string(copy), line, col);
}

static int add_function_slot(struct compiler *c, int line, int col)
{
    if (c->program->nfunctions >= c->program->functions_cap) {
        int cap = c->program->functions_cap == 0 ? 8 : c->program->functions_cap * 2;
        struct crs_function *funcs =
            dmfm_realloc(c->program->functions, (size_t)cap * sizeof(*funcs));
        if (funcs == NULL) {
            compile_fail(c, line, col, "out of memory compiling functions");
            return -1;
        }
        c->program->functions = funcs;
        c->program->functions_cap = cap;
    }
    int idx = c->program->nfunctions++;
    dmfm_memset(&c->program->functions[idx], 0, sizeof(c->program->functions[idx]));
    return idx;
}

static int find_local(const struct compile_fn_ctx *ctx, const char *name)
{
    for (int i = ctx->nbindings - 1; i >= 0; i--) {
        if (strcmp(ctx->bindings[i].name, name) == 0) {
            return ctx->bindings[i].slot;
        }
    }
    return -1;
}

static int add_upvalue(struct compiler *c, struct compile_fn_ctx *ctx, bool is_local,
                       int index, int line, int col)
{
    struct crs_function *fn = NULL;
    if (ctx->fn_index >= 0 && ctx->fn_index < c->program->nfunctions) {
        fn = &c->program->functions[ctx->fn_index];
    }
    if (fn == NULL) {
        compile_fail(c, line, col, "internal compiler error: closure context missing");
        return -1;
    }
    for (int i = 0; i < fn->nupvalues; i++) {
        if (fn->upvalues[i].is_local == is_local && fn->upvalues[i].index == index) {
            return i;
        }
    }
    struct crs_upvalue_desc *desc =
        dmfm_realloc(fn->upvalues, (size_t)(fn->nupvalues + 1) * sizeof(*desc));
    if (desc == NULL) {
        compile_fail(c, line, col, "out of memory compiling closure");
        return -1;
    }
    fn->upvalues = desc;
    int idx = fn->nupvalues++;
    desc[idx].is_local = is_local;
    desc[idx].index = index;
    (void)ctx;
    return idx;
}

static int resolve_upvalue(struct compiler *c, struct compile_fn_ctx *ctx,
                           const char *name, int line, int col)
{
    if (ctx->parent == NULL) {
        return -1;
    }
    int slot = find_local(ctx->parent, name);
    if (slot >= 0) {
        return add_upvalue(c, ctx, true, slot, line, col);
    }
    int parent_up = resolve_upvalue(c, ctx->parent, name, line, col);
    if (parent_up >= 0) {
        return add_upvalue(c, ctx, false, parent_up, line, col);
    }
    return -1;
}

static bool add_binding(struct compiler *c, struct compile_fn_ctx *ctx,
                        const char *name, int line, int col, int *out_slot)
{
    if (ctx->next_slot >= CRS_MAX_LOCALS) {
        compile_fail(c, line, col, "too many local variables");
        return false;
    }
    if (ctx->nbindings >= CRS_MAX_BINDING_DEPTH) {
        compile_fail(c, line, col, "local scope is too deep");
        return false;
    }
    int slot = ctx->next_slot++;
    ctx->bindings[ctx->nbindings].name = name;
    ctx->bindings[ctx->nbindings].slot = slot;
    ctx->nbindings++;
    if (out_slot != NULL) {
        *out_slot = slot;
    }
    return true;
}

static void compile_expr(struct compiler *c, struct compile_fn_ctx *ctx,
                         const struct crs_expr *e);
static void compile_block_body(struct compiler *c, struct compile_fn_ctx *ctx,
                               const struct crs_block *block, bool function_body);

static enum crs_type_kind function_return_kind(const struct crs_expr *e)
{
    if (e != NULL && e->type != NULL && crs_type_is(e->type, CRS_TYPE_FUNCTION) &&
        e->type->return_type != NULL) {
        return e->type->return_type->kind;
    }
    return CRS_TYPE_UNIT;
}

static void compile_closure_expr(struct compiler *c, struct compile_fn_ctx *parent_ctx,
                                 const struct crs_expr *e)
{
    int idx = add_function_slot(c, e->line, e->col);
    if (idx < 0) {
        return;
    }
    struct crs_function *desc = &c->program->functions[idx];
    desc->is_closure = true;
    desc->nparams = e->as.closure.nparams;
    desc->return_type = function_return_kind(e);

    struct compile_fn_ctx child;
    dmfm_memset(&child, 0, sizeof(child));
    child.fn_index = idx;
    child.parent = parent_ctx;
    int saved_fn_index = c->fn_index;
    struct crs_function *saved_detached = c->detached_fn;
    c->detached_fn = NULL;
    c->fn_index = idx;
    for (const struct crs_param *param = e->as.closure.params; param != NULL;
         param = param->next) {
        int slot = 0;
        if (!add_binding(c, &child, param->name, param->line, param->col, &slot)) {
            break;
        }
    }
    if (!c->failed) {
        compile_block_body(c, &child, e->as.closure.body, true);
    }
    desc = &c->program->functions[idx];
    desc->nlocals = child.next_slot;
    c->fn_index = saved_fn_index;
    c->detached_fn = saved_detached;
    if (c->failed) {
        return;
    }
    ((struct crs_expr *)e)->as.closure.function_index = idx;
    emit(c, CRS_OP_CLOSURE, idx, 0, e->line, e->col);
}

static void compile_expr(struct compiler *c, struct compile_fn_ctx *ctx,
                         const struct crs_expr *e)
{
    if (c->failed || e == NULL) {
        return;
    }
    switch (e->kind) {
    case CRS_EXPR_INT: {
        int idx = add_const(c, crs_value_i32(e->as.int_value), e->line, e->col);
        emit(c, CRS_OP_CONST, idx, 0, e->line, e->col);
        break;
    }
    case CRS_EXPR_FLOAT: {
        int idx = add_const(c, crs_value_f64(e->as.float_value), e->line, e->col);
        emit(c, CRS_OP_CONST, idx, 0, e->line, e->col);
        break;
    }
    case CRS_EXPR_STRING: {
        int idx = add_string_const(c, e->as.string_value, e->line, e->col);
        emit(c, CRS_OP_CONST, idx, 0, e->line, e->col);
        break;
    }
    case CRS_EXPR_CHAR: {
        int idx = add_const(c, crs_value_char(e->as.char_value), e->line, e->col);
        emit(c, CRS_OP_CONST, idx, 0, e->line, e->col);
        break;
    }
    case CRS_EXPR_BOOL: {
        int idx = add_const(c, crs_value_bool(e->as.bool_value), e->line, e->col);
        emit(c, CRS_OP_CONST, idx, 0, e->line, e->col);
        break;
    }
    case CRS_EXPR_UNIT:
        emit(c, CRS_OP_UNIT, 0, 0, e->line, e->col);
        break;
    case CRS_EXPR_IDENT: {
        if (e->as.ident.is_function_ref) {
            int fidx = e->as.ident.function_index;
            if (fidx < 0 || fidx >= c->program->nfunctions) {
                compile_fail(c, e->line, e->col, "function reference out of range");
                break;
            }
            emit(c, CRS_OP_CLOSURE, fidx, 0, e->line, e->col);
            break;
        }
        int slot = find_local(ctx, e->as.ident.name);
        if (slot >= 0) {
            emit(c, CRS_OP_LOAD_LOCAL, slot, 0, e->line, e->col);
            break;
        }
        int up = resolve_upvalue(c, ctx, e->as.ident.name, e->line, e->col);
        if (up >= 0) {
            emit(c, CRS_OP_LOAD_UPVALUE, up, 0, e->line, e->col);
            break;
        }
        compile_fail(c, e->line, e->col, "unresolved variable");
        break;
    }
    case CRS_EXPR_CLOSURE:
        compile_closure_expr(c, ctx, e);
        break;
    case CRS_EXPR_CALL: {
        struct crs_expr *callee = e->as.call.callee;
        if (callee != NULL && callee->kind == CRS_EXPR_IDENT &&
            callee->as.ident.intrinsic == 1) {
            if (e->as.call.args != NULL) {
                compile_expr(c, ctx, e->as.call.args->expr);
            }
            emit(c, CRS_OP_TO_STRING, 0, 0, e->line, e->col);
            break;
        }
        bool direct = callee != NULL && callee->kind == CRS_EXPR_IDENT &&
                      callee->as.ident.is_function_ref;
        int fidx = direct ? callee->as.ident.function_index : -1;
        if (direct) {
            if (fidx < 0 || fidx >= c->program->nfunctions) {
                compile_fail(c, e->line, e->col, "function reference out of range");
                break;
            }
            if (!c->program->functions[fidx].is_closure) {
                for (const struct crs_expr_list *arg = e->as.call.args; arg != NULL;
                     arg = arg->next) {
                    compile_expr(c, ctx, arg->expr);
                }
                emit(c, CRS_OP_CALL, fidx, e->as.call.nargs, e->line, e->col);
                break;
            }
        }
        compile_expr(c, ctx, callee);
        for (const struct crs_expr_list *arg = e->as.call.args; arg != NULL;
             arg = arg->next) {
            compile_expr(c, ctx, arg->expr);
        }
        emit(c, CRS_OP_CALL_VALUE, e->as.call.nargs, 0, e->line, e->col);
        break;
    }
    case CRS_EXPR_METHOD: {
        if (!e->as.method.document_receiver) {
            compile_expr(c, ctx, e->as.method.receiver);
        }
        for (const struct crs_expr_list *arg = e->as.method.args; arg != NULL;
             arg = arg->next) {
            compile_expr(c, ctx, arg->expr);
        }
        int total_args = e->as.method.nargs + (e->as.method.document_receiver ? 0 : 1);
        emit(c, CRS_OP_HOST_CALL, e->as.method.host_method, total_args, e->line, e->col);
        break;
    }
    case CRS_EXPR_UNARY:
        compile_expr(c, ctx, e->as.unary.operand);
        if (e->as.unary.op == CRS_UNOP_NEG) {
            emit(c, CRS_OP_NEG, 0, 0, e->line, e->col);
        } else {
            emit(c, CRS_OP_NOT, 0, 0, e->line, e->col);
        }
        break;
    case CRS_EXPR_BINARY: {
        enum crs_binop op = e->as.binary.op;
        if (op == CRS_BINOP_AND || op == CRS_BINOP_OR) {
            compile_expr(c, ctx, e->as.binary.left);
            emit(c, CRS_OP_DUP, 0, 0, e->line, e->col);
            int jump = emit(c, op == CRS_BINOP_AND ? CRS_OP_JUMP_IF_FALSE
                                                   : CRS_OP_JUMP_IF_TRUE,
                            0, 0, e->line, e->col);
            emit(c, CRS_OP_POP, 0, 0, e->line, e->col);
            compile_expr(c, ctx, e->as.binary.right);
            patch_jump(c, jump, current_fn(c) != NULL ? current_fn(c)->code_len : 0);
            break;
        }
        compile_expr(c, ctx, e->as.binary.left);
        compile_expr(c, ctx, e->as.binary.right);
        enum crs_opcode bop = CRS_OP_ADD;
        switch (op) {
        case CRS_BINOP_ADD:
            bop = CRS_OP_ADD;
            break;
        case CRS_BINOP_SUB:
            bop = CRS_OP_SUB;
            break;
        case CRS_BINOP_MUL:
            bop = CRS_OP_MUL;
            break;
        case CRS_BINOP_DIV:
            bop = CRS_OP_DIV;
            break;
        case CRS_BINOP_MOD:
            bop = CRS_OP_MOD;
            break;
        case CRS_BINOP_EQ:
            bop = CRS_OP_EQ;
            break;
        case CRS_BINOP_NE:
            bop = CRS_OP_NE;
            break;
        case CRS_BINOP_LT:
            bop = CRS_OP_LT;
            break;
        case CRS_BINOP_LE:
            bop = CRS_OP_LE;
            break;
        case CRS_BINOP_GT:
            bop = CRS_OP_GT;
            break;
        case CRS_BINOP_GE:
            bop = CRS_OP_GE;
            break;
        default:
            break;
        }
        emit(c, bop, 0, 0, e->line, e->col);
        break;
    }
    }
}

static void compile_stmt(struct compiler *c, struct compile_fn_ctx *ctx,
                         const struct crs_stmt *s)
{
    if (c->failed || s == NULL) {
        return;
    }
    switch (s->kind) {
    case CRS_STMT_LET: {
        compile_expr(c, ctx, s->as.let.init);
        int slot = 0;
        if (!add_binding(c, ctx, s->as.let.name, s->line, s->col, &slot)) {
            break;
        }
        emit(c, CRS_OP_STORE_LOCAL, slot, 0, s->line, s->col);
        break;
    }
    case CRS_STMT_ASSIGN: {
        compile_expr(c, ctx, s->as.assign.value);
        int slot = find_local(ctx, s->as.assign.name);
        if (slot >= 0) {
            emit(c, CRS_OP_STORE_LOCAL, slot, 0, s->line, s->col);
        } else {
            int up = resolve_upvalue(c, ctx, s->as.assign.name, s->line, s->col);
            if (up < 0) {
                compile_fail(c, s->line, s->col, "unresolved assignment target");
                break;
            }
            emit(c, CRS_OP_STORE_UPVALUE, up, 0, s->line, s->col);
        }
        break;
    }
    case CRS_STMT_RETURN:
        if (s->as.ret.value != NULL) {
            compile_expr(c, ctx, s->as.ret.value);
        } else {
            emit(c, CRS_OP_UNIT, 0, 0, s->line, s->col);
        }
        emit(c, CRS_OP_RETURN, 0, 0, s->line, s->col);
        break;
    case CRS_STMT_IF: {
        compile_expr(c, ctx, s->as.ifs.cond);
        int false_jump = emit(c, CRS_OP_JUMP_IF_FALSE, 0, 0, s->line, s->col);
        compile_block_body(c, ctx, s->as.ifs.then_block, false);
        if (s->as.ifs.else_block != NULL) {
            int end_jump = emit(c, CRS_OP_JUMP, 0, 0, s->line, s->col);
            patch_jump(c, false_jump, current_fn(c) != NULL ? current_fn(c)->code_len : 0);
            compile_block_body(c, ctx, s->as.ifs.else_block, false);
            patch_jump(c, end_jump, current_fn(c) != NULL ? current_fn(c)->code_len : 0);
        } else {
            patch_jump(c, false_jump, current_fn(c) != NULL ? current_fn(c)->code_len : 0);
        }
        break;
    }
    case CRS_STMT_WHILE: {
        int loop_start = current_fn(c) != NULL ? current_fn(c)->code_len : 0;
        compile_expr(c, ctx, s->as.whiles.cond);
        int exit_jump = emit(c, CRS_OP_JUMP_IF_FALSE, 0, 0, s->line, s->col);
        compile_block_body(c, ctx, s->as.whiles.body, false);
        emit(c, CRS_OP_JUMP, loop_start, 0, s->line, s->col);
        patch_jump(c, exit_jump, current_fn(c) != NULL ? current_fn(c)->code_len : 0);
        break;
    }
    case CRS_STMT_EXPR:
        compile_expr(c, ctx, s->as.expr.expr);
        emit(c, CRS_OP_POP, 0, 0, s->line, s->col);
        break;
    }
}

static void compile_block_body(struct compiler *c, struct compile_fn_ctx *ctx,
                               const struct crs_block *block, bool function_body)
{
    if (c->failed || block == NULL) {
        return;
    }
    int saved_bindings = ctx->nbindings;
    for (const struct crs_stmt_list *node = block->stmts; node != NULL;
         node = node->next) {
        compile_stmt(c, ctx, node->stmt);
        if (c->failed) {
            return;
        }
    }
    if (block->tail != NULL) {
        compile_expr(c, ctx, block->tail);
        if (function_body) {
            emit(c, CRS_OP_RETURN, 0, 0, block->tail->line, block->tail->col);
        } else {
            emit(c, CRS_OP_POP, 0, 0, block->tail->line, block->tail->col);
        }
    } else if (function_body) {
        emit(c, CRS_OP_UNIT, 0, 0, 0, 0);
        emit(c, CRS_OP_RETURN, 0, 0, 0, 0);
    }
    ctx->nbindings = saved_bindings;
}

static int compile_named_function(struct compiler *c, const struct crs_fn *ast_fn,
                                  int idx)
{
    struct crs_function *fn = &c->program->functions[idx];
    fn->name = ast_fn->name != NULL ? dmfm_strdup(ast_fn->name) : NULL;
    if (ast_fn->name != NULL && fn->name == NULL) {
        compile_fail(c, ast_fn->line, ast_fn->col, "out of memory");
        return -1;
    }
    fn->nparams = ast_fn->nparams;
    fn->return_type = ast_fn->return_type != NULL ? ast_fn->return_type->kind
                                                  : CRS_TYPE_UNIT;
    fn->is_closure = false;
    struct compile_fn_ctx ctx;
    dmfm_memset(&ctx, 0, sizeof(ctx));
    ctx.fn_index = idx;
    ctx.parent = NULL;
    c->detached_fn = NULL;
    c->fn_index = idx;
    for (const struct crs_param *param = ast_fn->params; param != NULL;
         param = param->next) {
        if (!add_binding(c, &ctx, param->name, param->line, param->col, NULL)) {
            return -1;
        }
    }
    compile_block_body(c, &ctx, &ast_fn->body, true);
    fn = &c->program->functions[idx];
    fn->nlocals = ctx.next_slot;
    return c->failed ? -1 : 0;
}

int crs_compile(const struct crs_ast *ast, struct crs_program **out,
                struct crs_diag *diag)
{
    if (ast == NULL || out == NULL) {
        return -1;
    }
    *out = NULL;
    if (diag != NULL) {
        dmfm_memset(diag, 0, sizeof(*diag));
    }
    struct crs_program *program = dmfm_calloc(1, sizeof(*program));
    if (program == NULL) {
        crs_diag_set(diag, 0, 0, "out of memory");
        return -1;
    }
    if (ast->nfunctions > 0) {
        program->functions =
            dmfm_calloc((size_t)ast->nfunctions, sizeof(*program->functions));
        if (program->functions == NULL) {
            DMFM_FREE(program);
            crs_diag_set(diag, 0, 0, "out of memory");
            return -1;
        }
        program->functions_cap = ast->nfunctions;
        program->nfunctions = ast->nfunctions;
    }
    struct compiler c;
    dmfm_memset(&c, 0, sizeof(c));
    c.ast = ast;
    c.program = program;
    c.diag = diag;
    c.fn_index = -1;
    int idx = 0;
    for (const struct crs_fn *fn = ast->functions; !c.failed && fn != NULL;
         fn = fn->next, idx++) {
        if (compile_named_function(&c, fn, idx) != 0) {
            break;
        }
    }
    if (!c.failed) {
        struct crs_function *main_fn = &program->main_func;
        main_fn->name = dmfm_strdup("<main>");
        if (main_fn->name == NULL) {
            compile_fail(&c, 0, 0, "out of memory");
        } else {
            main_fn->nparams = 0;
            main_fn->return_type = CRS_TYPE_UNIT;
            main_fn->is_closure = false;
            struct compile_fn_ctx main_ctx;
            dmfm_memset(&main_ctx, 0, sizeof(main_ctx));
            main_ctx.fn_index = -1;
            c.fn_index = -1;
            c.detached_fn = main_fn;
            compile_block_body(&c, &main_ctx, &ast->main_block, false);
            emit(&c, CRS_OP_HALT, 0, 0, 0, 0);
            main_fn->nlocals = main_ctx.next_slot;
            c.detached_fn = NULL;
        }
    }
    if (c.failed) {
        crs_program_free(program);
        return -1;
    }
    *out = program;
    return 0;
}

void crs_program_free(struct crs_program *program)
{
    if (program == NULL) {
        return;
    }
    if (program->functions != NULL) {
        for (int i = 0; i < program->nfunctions; i++) {
            DMFM_FREE(program->functions[i].name);
            DMFM_FREE(program->functions[i].upvalues);
            DMFM_FREE(program->functions[i].code);
        }
        DMFM_FREE(program->functions);
    }
    DMFM_FREE(program->main_func.name);
    DMFM_FREE(program->main_func.upvalues);
    DMFM_FREE(program->main_func.code);
    for (int i = 0; i < program->nconstants; i++) {
        if (program->constants[i].type == CRS_VAL_STRING) {
            DMFM_FREE(program->constants[i].as.string);
        }
    }
    DMFM_FREE(program->constants);
    DMFM_FREE(program);
}
