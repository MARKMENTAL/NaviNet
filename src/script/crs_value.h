#ifndef NAVINET_SCRIPT_CRS_VALUE_H
#define NAVINET_SCRIPT_CRS_VALUE_H

#include "platform/dmfm.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct crs_program;
struct crs_closure;
struct crs_cell;

enum crs_value_type {
    CRS_VAL_UNIT = 0,
    CRS_VAL_BOOL,
    CRS_VAL_I32,
    CRS_VAL_F64,
    CRS_VAL_STRING,
    CRS_VAL_CHAR,
    CRS_VAL_ELEMENT,
    CRS_VAL_FUNCTION,
};

struct crs_value {
    enum crs_value_type type;
    union {
        int boolean;
        int32_t i32;
        double f64;
        char *string;
        uint32_t character;
        uint32_t element_id;
        struct crs_closure *closure;
    } as;
};

struct crs_cell {
    struct crs_value value;
    bool persistent;
};

struct crs_closure {
    const struct crs_program *program;
    int function_index;
    int nupvalues;
    struct crs_cell **upvalues;
    bool persistent;
};

static inline struct crs_value crs_value_unit(void)
{
    struct crs_value v;
    v.type = CRS_VAL_UNIT;
    v.as.i32 = 0;
    return v;
}

static inline struct crs_value crs_value_bool(bool b)
{
    struct crs_value v;
    v.type = CRS_VAL_BOOL;
    v.as.boolean = b ? 1 : 0;
    return v;
}

static inline struct crs_value crs_value_i32(int32_t i)
{
    struct crs_value v;
    v.type = CRS_VAL_I32;
    v.as.i32 = i;
    return v;
}

static inline struct crs_value crs_value_f64(double f)
{
    struct crs_value v;
    v.type = CRS_VAL_F64;
    v.as.f64 = f;
    return v;
}

static inline struct crs_value crs_value_string(char *s)
{
    struct crs_value v;
    v.type = CRS_VAL_STRING;
    v.as.string = s;
    return v;
}

static inline struct crs_value crs_value_char(uint32_t c)
{
    struct crs_value v;
    v.type = CRS_VAL_CHAR;
    v.as.character = c;
    return v;
}

static inline struct crs_value crs_value_element(uint32_t id)
{
    struct crs_value v;
    v.type = CRS_VAL_ELEMENT;
    v.as.element_id = id;
    return v;
}

static inline struct crs_value crs_value_function(struct crs_closure *closure)
{
    struct crs_value v;
    v.type = CRS_VAL_FUNCTION;
    v.as.closure = closure;
    return v;
}

const char *crs_value_type_name(enum crs_value_type type);
char *crs_arena_strdup_len(struct dmfm_arena *arena, const char *text, size_t len);
char *crs_value_format(const struct crs_value *value, char *out, size_t cap);
char *crs_value_to_string(struct dmfm_arena *arena, const struct crs_value *value);
bool crs_value_equal(const struct crs_value *a, const struct crs_value *b);

bool crs_value_i32_add(int32_t a, int32_t b, int32_t *out);
bool crs_value_i32_sub(int32_t a, int32_t b, int32_t *out);
bool crs_value_i32_mul(int32_t a, int32_t b, int32_t *out);
bool crs_value_i32_div(int32_t a, int32_t b, int32_t *out);
bool crs_value_i32_rem(int32_t a, int32_t b, int32_t *out);

#endif
