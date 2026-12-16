#ifndef NAVINET_SCRIPT_CRS_VALUE_H
#define NAVINET_SCRIPT_CRS_VALUE_H

#include "platform/dmfm.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct crs_program;
struct crs_closure;
struct crs_cell;
struct crs_seq;
struct crs_tuple;
struct crs_map;
struct crs_enum;
struct crs_iterator;
struct crs_rng;
struct crs_range;

enum crs_value_type {
    CRS_VAL_UNIT = 0,
    CRS_VAL_BOOL,
    CRS_VAL_I32,
    CRS_VAL_F64,
    CRS_VAL_STRING,
    CRS_VAL_CHAR,
    CRS_VAL_ELEMENT,
    CRS_VAL_FUNCTION,
    CRS_VAL_VEC,
    CRS_VAL_ARRAY,
    CRS_VAL_TUPLE,
    CRS_VAL_MAP,
    CRS_VAL_ENUM,
    CRS_VAL_ITERATOR,
    CRS_VAL_RNG,
    CRS_VAL_RANGE,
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
        struct crs_seq *seq;
        struct crs_tuple *tuple;
        struct crs_map *map;
        struct crs_enum *enum_val;
        struct crs_iterator *iter;
        struct crs_rng *rng;
        struct crs_range *range;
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

struct crs_seq {
    struct crs_value *items;
    int len;
    int cap;
    int elem_kind;
    bool fixed;
    bool persistent;
};

struct crs_tuple {
    struct crs_value *items;
    int len;
    bool persistent;
};

struct crs_map_entry {
    struct crs_value key;
    struct crs_value value;
};

struct crs_map {
    struct crs_map_entry *entries;
    int len;
    int cap;
    bool persistent;
};

struct crs_enum {
    int tag;
    bool has_payload;
    bool persistent;
    struct crs_value payload;
};

enum crs_iter_kind {
    CRS_ITER_SOURCE_SEQ = 0,
    CRS_ITER_SOURCE_MAP,
    CRS_ITER_MAP,
    CRS_ITER_FILTER,
    CRS_ITER_TAKE,
    CRS_ITER_SKIP,
};

struct crs_iterator {
    enum crs_iter_kind kind;
    struct crs_seq *seq;
    struct crs_map *map;
    int index;
    int remaining;
    int elem_kind;
    struct crs_iterator *upstream;
    struct crs_value closure;
    bool has_closure;
    bool persistent;
};

struct crs_rng {
    uint64_t state;
    bool persistent;
};

struct crs_range {
    bool inclusive;
    bool is_f64;
    int32_t start_i32;
    int32_t end_i32;
    double start_f64;
    double end_f64;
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

static inline struct crs_value crs_value_vec(struct crs_seq *seq)
{
    struct crs_value v;
    v.type = CRS_VAL_VEC;
    v.as.seq = seq;
    return v;
}

static inline struct crs_value crs_value_array(struct crs_seq *seq)
{
    struct crs_value v;
    v.type = CRS_VAL_ARRAY;
    v.as.seq = seq;
    return v;
}

static inline struct crs_value crs_value_tuple(struct crs_tuple *tuple)
{
    struct crs_value v;
    v.type = CRS_VAL_TUPLE;
    v.as.tuple = tuple;
    return v;
}

static inline struct crs_value crs_value_map(struct crs_map *map)
{
    struct crs_value v;
    v.type = CRS_VAL_MAP;
    v.as.map = map;
    return v;
}

static inline struct crs_value crs_value_enum(struct crs_enum *enum_val)
{
    struct crs_value v;
    v.type = CRS_VAL_ENUM;
    v.as.enum_val = enum_val;
    return v;
}

static inline struct crs_value crs_value_iterator(struct crs_iterator *iter)
{
    struct crs_value v;
    v.type = CRS_VAL_ITERATOR;
    v.as.iter = iter;
    return v;
}

static inline struct crs_value crs_value_rng(struct crs_rng *rng)
{
    struct crs_value v;
    v.type = CRS_VAL_RNG;
    v.as.rng = rng;
    return v;
}

static inline struct crs_value crs_value_range(struct crs_range *range)
{
    struct crs_value v;
    v.type = CRS_VAL_RANGE;
    v.as.range = range;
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
