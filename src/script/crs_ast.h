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
};

struct crs_expr;
struct crs_stmt;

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

struct crs_expr {
    enum crs_expr_kind kind;
    int line;
    int col;
    enum crs_type_kind type;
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
        } ident;
        struct {
            char *name;
            struct crs_expr_list *args;
            int nargs;
            int function_index;
        } call;
        struct {
            struct crs_expr *receiver;
            char *name;
            struct crs_expr_list *args;
            int nargs;
            int host_method;
            bool document_receiver;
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
            enum crs_type_kind decl_type;
            enum crs_type_kind type;
            int slot;
            struct crs_expr *init;
        } let;
        struct {
            char *name;
            struct crs_expr *value;
            int slot;
            enum crs_type_kind type;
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

struct crs_param {
    char *name;
    enum crs_type_kind type;
    int slot;
    int line;
    int col;
    struct crs_param *next;
};

struct crs_fn {
    char *name;
    struct crs_param *params;
    int nparams;
    bool has_return_type;
    enum crs_type_kind return_type;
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
