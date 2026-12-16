#ifndef NAVINET_SCRIPT_CRS_COMPILE_H
#define NAVINET_SCRIPT_CRS_COMPILE_H

#include "script/crs_ast.h"
#include "script/crs_value.h"

#include <stdint.h>

enum crs_opcode {
    CRS_OP_CONST = 0,
    CRS_OP_UNIT,
    CRS_OP_LOAD_LOCAL,
    CRS_OP_STORE_LOCAL,
    CRS_OP_LOAD_UPVALUE,
    CRS_OP_STORE_UPVALUE,
    CRS_OP_CLOSURE,
    CRS_OP_POP,
    CRS_OP_DUP,
    CRS_OP_ADD,
    CRS_OP_SUB,
    CRS_OP_MUL,
    CRS_OP_DIV,
    CRS_OP_MOD,
    CRS_OP_NEG,
    CRS_OP_NOT,
    CRS_OP_EQ,
    CRS_OP_NE,
    CRS_OP_LT,
    CRS_OP_LE,
    CRS_OP_GT,
    CRS_OP_GE,
    CRS_OP_TO_STRING,
    CRS_OP_MAKE_VEC,
    CRS_OP_MAKE_ARRAY,
    CRS_OP_MAKE_TUPLE,
    CRS_OP_MAKE_RANGE,
    CRS_OP_MAKE_ENUM,
    CRS_OP_ENUM_TAG,
    CRS_OP_ENUM_PAYLOAD,
    CRS_OP_INDEX_GET,
    CRS_OP_INDEX_SET,
    CRS_OP_TUPLE_GET,
    CRS_OP_BUILTIN_STATIC,
    CRS_OP_BUILTIN_CALL,
    CRS_OP_MATCH_FAIL,
    CRS_OP_JUMP,
    CRS_OP_JUMP_IF_FALSE,
    CRS_OP_JUMP_IF_TRUE,
    CRS_OP_CALL,
    CRS_OP_CALL_VALUE,
    CRS_OP_HOST_CALL,
    CRS_OP_RETURN,
    CRS_OP_HALT,
};

struct crs_instr {
    enum crs_opcode op;
    int32_t a;
    int32_t b;
    int line;
    int col;
};

struct crs_upvalue_desc {
    bool is_local;
    int index;
};

struct crs_function {
    char *name;
    int nparams;
    int nlocals;
    enum crs_type_kind return_type;
    bool is_closure;
    int nupvalues;
    struct crs_upvalue_desc *upvalues;
    struct crs_instr *code;
    int code_len;
    int code_cap;
};

struct crs_program {
    struct crs_function *functions;
    int nfunctions;
    int functions_cap;
    struct crs_function main_func;
    struct crs_value *constants;
    int nconstants;
    int const_cap;
};

int crs_compile(const struct crs_ast *ast, struct crs_program **out,
                struct crs_diag *diag);
void crs_program_free(struct crs_program *program);

#endif
