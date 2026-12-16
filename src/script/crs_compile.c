#include "script/crs_compile.h"

#include "platform/dmfm.h"

#include <stdio.h>
#include <string.h>

struct compiler {
    const struct crs_ast *ast;
    struct crs_program *program;
    struct crs_function *fn;
    struct crs_diag *diag;
    bool failed;
};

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
    if (c->fn->code_len >= c->fn->code_cap) {
        int cap = c->fn->code_cap == 0 ? 64 : c->fn->code_cap * 2;
        struct crs_instr *code =
            dmfm_realloc(c->fn->code, (size_t)cap * sizeof(*code));
        if (code == NULL) {
            compile_fail(c, line, col, "out of memory compiling bytecode");
            return -1;
        }
        c->fn->code = code;
        c->fn->code_cap = cap;
    }
    int idx = c->fn->code_len++;
    struct crs_instr *ins = &c->fn->code[idx];
    ins->op = op;
    ins->a = a;
    ins->b = b;
    ins->line = line;
    ins->col = col;
    return idx;
}

static void patch_jump(struct compiler *c, int at, int target)
{
    if (!c->failed && at >= 0 && at < c->fn->code_len) {
        c->fn->code[at].a = target;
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

static void compile_expr(struct compiler *c, const struct crs_expr *e);
static void compile_block_body(struct compiler *c, const struct crs_block *block,
                               bool function_body);

static void compile_expr(struct compiler *c, const struct crs_expr *e)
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
    case CRS_EXPR_IDENT:
        if (e->type == CRS_TYPE_DOCUMENT || e->as.ident.slot < 0) {
            compile_fail(c, e->line, e->col, "invalid use of document handle");
            break;
        }
        emit(c, CRS_OP_LOAD_LOCAL, e->as.ident.slot, 0, e->line, e->col);
        break;
    case CRS_EXPR_CALL:
        for (const struct crs_expr_list *arg = e->as.call.args; arg != NULL;
             arg = arg->next) {
            compile_expr(c, arg->expr);
        }
        if (e->as.call.function_index < 0) {
            if (strcmp(e->as.call.name, "str") == 0) {
                emit(c, CRS_OP_TO_STRING, 0, 0, e->line, e->col);
            } else {
                compile_fail(c, e->line, e->col, "unresolved function call");
            }
        } else {
            emit(c, CRS_OP_CALL, e->as.call.function_index, e->as.call.nargs, e->line,
                 e->col);
        }
        break;
    case CRS_EXPR_METHOD: {
        if (!e->as.method.document_receiver) {
            compile_expr(c, e->as.method.receiver);
        }
        for (const struct crs_expr_list *arg = e->as.method.args; arg != NULL;
             arg = arg->next) {
            compile_expr(c, arg->expr);
        }
        int total_args = e->as.method.nargs + (e->as.method.document_receiver ? 0 : 1);
        emit(c, CRS_OP_HOST_CALL, e->as.method.host_method, total_args, e->line, e->col);
        break;
    }
    case CRS_EXPR_UNARY:
        compile_expr(c, e->as.unary.operand);
        if (e->as.unary.op == CRS_UNOP_NEG) {
            emit(c, CRS_OP_NEG, 0, 0, e->line, e->col);
        } else {
            emit(c, CRS_OP_NOT, 0, 0, e->line, e->col);
        }
        break;
    case CRS_EXPR_BINARY: {
        enum crs_binop op = e->as.binary.op;
        if (op == CRS_BINOP_AND || op == CRS_BINOP_OR) {
            compile_expr(c, e->as.binary.left);
            emit(c, CRS_OP_DUP, 0, 0, e->line, e->col);
            int jump = emit(c, op == CRS_BINOP_AND ? CRS_OP_JUMP_IF_FALSE
                                                   : CRS_OP_JUMP_IF_TRUE,
                            0, 0, e->line, e->col);
            emit(c, CRS_OP_POP, 0, 0, e->line, e->col);
            compile_expr(c, e->as.binary.right);
            patch_jump(c, jump, c->fn->code_len);
            break;
        }
        compile_expr(c, e->as.binary.left);
        compile_expr(c, e->as.binary.right);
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

static void compile_stmt(struct compiler *c, const struct crs_stmt *s)
{
    if (c->failed || s == NULL) {
        return;
    }
    switch (s->kind) {
    case CRS_STMT_LET:
        compile_expr(c, s->as.let.init);
        emit(c, CRS_OP_STORE_LOCAL, s->as.let.slot, 0, s->line, s->col);
        break;
    case CRS_STMT_ASSIGN:
        compile_expr(c, s->as.assign.value);
        emit(c, CRS_OP_STORE_LOCAL, s->as.assign.slot, 0, s->line, s->col);
        break;
    case CRS_STMT_RETURN:
        if (s->as.ret.value != NULL) {
            compile_expr(c, s->as.ret.value);
        } else {
            emit(c, CRS_OP_UNIT, 0, 0, s->line, s->col);
        }
        emit(c, CRS_OP_RETURN, 0, 0, s->line, s->col);
        break;
    case CRS_STMT_IF: {
        compile_expr(c, s->as.ifs.cond);
        int false_jump = emit(c, CRS_OP_JUMP_IF_FALSE, 0, 0, s->line, s->col);
        compile_block_body(c, s->as.ifs.then_block, false);
        if (s->as.ifs.else_block != NULL) {
            int end_jump = emit(c, CRS_OP_JUMP, 0, 0, s->line, s->col);
            patch_jump(c, false_jump, c->fn->code_len);
            compile_block_body(c, s->as.ifs.else_block, false);
            patch_jump(c, end_jump, c->fn->code_len);
        } else {
            patch_jump(c, false_jump, c->fn->code_len);
        }
        break;
    }
    case CRS_STMT_WHILE: {
        int loop_start = c->fn->code_len;
        compile_expr(c, s->as.whiles.cond);
        int exit_jump = emit(c, CRS_OP_JUMP_IF_FALSE, 0, 0, s->line, s->col);
        compile_block_body(c, s->as.whiles.body, false);
        emit(c, CRS_OP_JUMP, loop_start, 0, s->line, s->col);
        patch_jump(c, exit_jump, c->fn->code_len);
        break;
    }
    case CRS_STMT_EXPR:
        compile_expr(c, s->as.expr.expr);
        emit(c, CRS_OP_POP, 0, 0, s->line, s->col);
        break;
    }
}

static void compile_block_body(struct compiler *c, const struct crs_block *block,
                               bool function_body)
{
    if (c->failed || block == NULL) {
        return;
    }
    for (const struct crs_stmt_list *node = block->stmts; node != NULL; node = node->next) {
        compile_stmt(c, node->stmt);
        if (c->failed) {
            return;
        }
    }
    if (block->tail != NULL) {
        compile_expr(c, block->tail);
        if (function_body) {
            emit(c, CRS_OP_RETURN, 0, 0, block->tail->line, block->tail->col);
        } else {
            emit(c, CRS_OP_POP, 0, 0, block->tail->line, block->tail->col);
        }
    } else if (function_body) {
        emit(c, CRS_OP_UNIT, 0, 0, 0, 0);
        emit(c, CRS_OP_RETURN, 0, 0, 0, 0);
    }
}

static int compile_function(struct compiler *c, const struct crs_fn *ast_fn,
                            struct crs_function *fn)
{
    dmfm_memset(fn, 0, sizeof(*fn));
    fn->name = ast_fn->name != NULL ? dmfm_strdup(ast_fn->name) : NULL;
    if (ast_fn->name != NULL && fn->name == NULL) {
        compile_fail(c, ast_fn->line, ast_fn->col, "out of memory");
        return -1;
    }
    fn->nparams = ast_fn->nparams;
    fn->nlocals = ast_fn->local_count;
    fn->return_type = ast_fn->return_type;
    c->fn = fn;
    compile_block_body(c, &ast_fn->body, true);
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
    struct compiler c;
    dmfm_memset(&c, 0, sizeof(c));
    c.ast = ast;
    c.program = program;
    c.diag = diag;
    program->nfunctions = ast->nfunctions;
    if (ast->nfunctions > 0) {
        program->functions =
            dmfm_calloc((size_t)ast->nfunctions, sizeof(*program->functions));
        if (program->functions == NULL) {
            compile_fail(&c, 0, 0, "out of memory");
        }
    }
    int idx = 0;
    for (const struct crs_fn *fn = ast->functions; !c.failed && fn != NULL;
         fn = fn->next, idx++) {
        if (compile_function(&c, fn, &program->functions[idx]) != 0) {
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
            main_fn->nlocals = ast->main_local_count;
            main_fn->return_type = CRS_TYPE_UNIT;
            c.fn = main_fn;
            compile_block_body(&c, &ast->main_block, false);
            emit(&c, CRS_OP_HALT, 0, 0, 0, 0);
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
            DMFM_FREE(program->functions[i].code);
        }
        DMFM_FREE(program->functions);
    }
    DMFM_FREE(program->main_func.name);
    DMFM_FREE(program->main_func.code);
    for (int i = 0; i < program->nconstants; i++) {
        if (program->constants[i].type == CRS_VAL_STRING) {
            DMFM_FREE(program->constants[i].as.string);
        }
    }
    DMFM_FREE(program->constants);
    DMFM_FREE(program);
}
