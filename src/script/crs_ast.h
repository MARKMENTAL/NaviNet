#ifndef NAVINET_SCRIPT_CRS_AST_H
#define NAVINET_SCRIPT_CRS_AST_H

#include "script/crs_types.h"

#include <stdbool.h>
#include <stdint.h>

enum crs_unop {
    CRS_UNOP_NEG = 0,
    CRS_UNOP_NOT,
};

enum crs_binop {
    CRS_BINOP_ADD = 0,
    CRS_BINOP_SUB,
    CRS_BINOP_MUL,
    CRS_BINOP_DIV,
    CRS_BINOP_MOD,
    CRS_BINOP_EQ,
    CRS_BINOP_NE,
    CRS_BINOP_LT,
    CRS_BINOP_LE,
    CRS_BINOP_GT,
    CRS_BINOP_GE,
    CRS_BINOP_AND,
    CRS_BINOP_OR,
};

enum crs_constructor_kind {
    CRS_CTOR_SOME = 0,
    CRS_CTOR_NONE,
    CRS_CTOR_OK,
    CRS_CTOR_ERR,
};

enum crs_pattern_kind {
    CRS_PAT_WILDCARD = 0,
    CRS_PAT_BIND,
    CRS_PAT_BOOL,
    CRS_PAT_INT,
    CRS_PAT_FLOAT,
    CRS_PAT_STRING,
    CRS_PAT_CHAR,
    CRS_PAT_OPTION_SOME,
    CRS_PAT_OPTION_NONE,
    CRS_PAT_RESULT_OK,
    CRS_PAT_RESULT_ERR,
    CRS_PAT_TUPLE,
};

struct crs_pattern;

struct crs_pattern_list {
    struct crs_pattern *pattern;
    struct crs_pattern_list *next;
};

struct crs_pattern {
    enum crs_pattern_kind kind;
    int line;
    int col;
    char *name;
    bool bool_value;
    int32_t int_value;
    double float_value;
    char *string_value;
    uint32_t char_value;
    struct crs_pattern_list *subs;
    int nsub;
};

enum crs_intrinsic {
    CRS_INTRINSIC_NONE = 0,
    CRS_INTRINSIC_STR,
    CRS_INTRINSIC_SET_TIMEOUT,
    CRS_INTRINSIC_SET_INTERVAL,
    CRS_INTRINSIC_CLEAR_TIMER,
};

enum crs_expr_kind {
    CRS_EXPR_INT = 0,
    CRS_EXPR_FLOAT,
    CRS_EXPR_STRING,
    CRS_EXPR_CHAR,
    CRS_EXPR_BOOL,
    CRS_EXPR_UNIT,
    CRS_EXPR_IDENT,
    CRS_EXPR_CALL,
    CRS_EXPR_METHOD,
    CRS_EXPR_UNARY,
    CRS_EXPR_BINARY,
    CRS_EXPR_CLOSURE,
    CRS_EXPR_VEC_LITERAL,
    CRS_EXPR_ARRAY_LITERAL,
    CRS_EXPR_TUPLE,
    CRS_EXPR_INDEX,
    CRS_EXPR_TUPLE_FIELD,
    CRS_EXPR_CONSTRUCTOR,
    CRS_EXPR_STATIC_CALL,
    CRS_EXPR_RANGE,
    CRS_EXPR_MATCH,
};

struct crs_expr;
struct crs_stmt;
struct crs_block;

struct crs_expr_list {
    struct crs_expr *expr;
    struct crs_expr_list *next;
};

struct crs_stmt_list {
    struct crs_stmt *stmt;
    struct crs_stmt_list *next;
};

struct crs_block {
    struct crs_stmt_list *stmts;
    struct crs_expr *tail;
};

struct crs_match_arm {
    struct crs_pattern *pattern;
    struct crs_expr *expr;
    struct crs_block *block;
    int line;
    int col;
    struct crs_match_arm *next;
};

struct crs_param {
    char *name;
    const struct crs_type *type;
    bool has_type;
    bool is_mut;
    int slot;
    int line;
    int col;
    struct crs_param *next;
};

struct crs_expr {
    enum crs_expr_kind kind;
    int line;
    int col;
    const struct crs_type *type;
    union {
        int32_t int_value;
        double float_value;
        char *string_value;
        uint32_t char_value;
        bool bool_value;
        struct {
            char *name;
            int slot;
            bool is_mutable;
            bool is_function_ref;
            int function_index;
            int intrinsic;
        } ident;
        struct {
            struct crs_expr *callee;
            struct crs_expr_list *args;
            int nargs;
        } call;
        struct {
            struct crs_expr *receiver;
            char *name;
            struct crs_expr_list *args;
            int nargs;
            int host_method;
            bool document_receiver;
            bool is_builtin;
        } method;
        struct {
            enum crs_unop op;
            struct crs_expr *operand;
        } unary;
        struct {
            enum crs_binop op;
            struct crs_expr *left;
            struct crs_expr *right;
        } binary;
        struct {
            struct crs_param *params;
            int nparams;
            struct crs_block *body;
            int function_index;
        } closure;
        struct {
            struct crs_expr_list *items;
            int nitems;
        } sequence;
        struct {
            struct crs_expr *base;
            struct crs_expr *index;
        } index;
        struct {
            struct crs_expr *base;
            int index;
        } tuple_field;
        struct {
            enum crs_constructor_kind kind;
            struct crs_expr *payload;
        } constructor;
        struct {
            char *type_name;
            char *name;
            struct crs_expr_list *args;
            int nargs;
            int builtin_id;
        } static_call;
        struct {
            struct crs_expr *start;
            struct crs_expr *end;
            bool inclusive;
        } range;
        struct {
            struct crs_expr *scrutinee;
            struct crs_match_arm *arms;
            int narms;
        } match;
    } as;
};

enum crs_stmt_kind {
    CRS_STMT_LET = 0,
    CRS_STMT_ASSIGN,
    CRS_STMT_RETURN,
    CRS_STMT_IF,
    CRS_STMT_WHILE,
    CRS_STMT_EXPR,
};

struct crs_stmt {
    enum crs_stmt_kind kind;
    int line;
    int col;
    union {
        struct {
            char *name;
            bool is_mut;
            bool has_type;
            const struct crs_type *decl_type;
            const struct crs_type *type;
            int slot;
            struct crs_expr *init;
        } let;
        struct {
            struct crs_expr *target;
            struct crs_expr *value;
            int slot;
            const struct crs_type *type;
        } assign;
        struct {
            struct crs_expr *value;
        } ret;
        struct {
            struct crs_expr *cond;
            struct crs_block *then_block;
            struct crs_block *else_block;
        } ifs;
        struct {
            struct crs_expr *cond;
            struct crs_block *body;
        } whiles;
        struct {
            struct crs_expr *expr;
        } expr;
    } as;
};

struct crs_fn {
    char *name;
    struct crs_param *params;
    int nparams;
    bool has_return_type;
    const struct crs_type *return_type;
    struct crs_block body;
    int local_count;
    int index;
    int line;
    int col;
    struct crs_fn *next;
};

struct crs_ast {
    struct crs_fn *functions;
    int nfunctions;
    struct crs_block main_block;
    int main_local_count;
};

#endif
