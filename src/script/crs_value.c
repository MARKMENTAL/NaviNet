#include "script/crs_value.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

const char *crs_value_type_name(enum crs_value_type type)
{
    switch (type) {
    case CRS_VAL_UNIT:
        return "()";
    case CRS_VAL_BOOL:
        return "bool";
    case CRS_VAL_I32:
        return "i32";
    case CRS_VAL_F64:
        return "f64";
    case CRS_VAL_STRING:
        return "String";
    case CRS_VAL_CHAR:
        return "char";
    case CRS_VAL_ELEMENT:
        return "Element";
    case CRS_VAL_FUNCTION:
        return "fn";
    case CRS_VAL_VEC:
        return "Vec";
    case CRS_VAL_ARRAY:
        return "array";
    case CRS_VAL_TUPLE:
        return "tuple";
    case CRS_VAL_MAP:
        return "Map";
    case CRS_VAL_ENUM:
        return "enum";
    case CRS_VAL_ITERATOR:
        return "Iterator";
    case CRS_VAL_RNG:
        return "Rng";
    case CRS_VAL_RANGE:
        return "Range";
    }
    return "?";
}

char *crs_arena_strdup_len(struct dmfm_arena *arena, const char *text, size_t len)
{
    if (arena == NULL || text == NULL) {
        return NULL;
    }
    char *copy = dmfm_arena_alloc(arena, len + 1);
    if (copy == NULL) {
        return NULL;
    }
    if (len > 0) {
        dmfm_memcpy(copy, text, len);
    }
    copy[len] = '\0';
    return copy;
}

char *crs_value_format(const struct crs_value *value, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return out;
    }
    if (value == NULL) {
        snprintf(out, cap, "<none>");
        return out;
    }
    switch (value->type) {
    case CRS_VAL_UNIT:
        snprintf(out, cap, "()");
        break;
    case CRS_VAL_BOOL:
        snprintf(out, cap, "%s", value->as.boolean ? "true" : "false");
        break;
    case CRS_VAL_I32:
        snprintf(out, cap, "%d", (int)value->as.i32);
        break;
    case CRS_VAL_F64:
        snprintf(out, cap, "%.12g", value->as.f64);
        break;
    case CRS_VAL_STRING:
        snprintf(out, cap, "%s", value->as.string != NULL ? value->as.string : "");
        break;
    case CRS_VAL_CHAR:
        if (value->as.character >= 32 && value->as.character < 127) {
            snprintf(out, cap, "%c", (int)value->as.character);
        } else {
            snprintf(out, cap, "U+%04X", (unsigned)value->as.character);
        }
        break;
    case CRS_VAL_ELEMENT:
        snprintf(out, cap, "<element#%u>", (unsigned)value->as.element_id);
        break;
    case CRS_VAL_FUNCTION:
        snprintf(out, cap, "<function>");
        break;
    case CRS_VAL_VEC:
        snprintf(out, cap, "<vec>");
        break;
    case CRS_VAL_ARRAY:
        snprintf(out, cap, "<array>");
        break;
    case CRS_VAL_TUPLE:
        snprintf(out, cap, "<tuple>");
        break;
    case CRS_VAL_MAP:
        snprintf(out, cap, "<map>");
        break;
    case CRS_VAL_ENUM:
        snprintf(out, cap, "<enum>");
        break;
    case CRS_VAL_ITERATOR:
        snprintf(out, cap, "<iterator>");
        break;
    case CRS_VAL_RNG:
        snprintf(out, cap, "<rng>");
        break;
    case CRS_VAL_RANGE:
        snprintf(out, cap, "<range>");
        break;
    }
    return out;
}

char *crs_value_to_string(struct dmfm_arena *arena, const struct crs_value *value)
{
    if (arena == NULL || value == NULL) {
        return NULL;
    }
    if (value->type == CRS_VAL_STRING) {
        const char *s = value->as.string != NULL ? value->as.string : "";
        return crs_arena_strdup_len(arena, s, strlen(s));
    }
    char buf[64];
    crs_value_format(value, buf, sizeof(buf));
    return crs_arena_strdup_len(arena, buf, strlen(buf));
}

bool crs_value_equal(const struct crs_value *a, const struct crs_value *b)
{
    if (a == NULL || b == NULL || a->type != b->type) {
        return false;
    }
    switch (a->type) {
    case CRS_VAL_UNIT:
        return true;
    case CRS_VAL_BOOL:
        return (a->as.boolean != 0) == (b->as.boolean != 0);
    case CRS_VAL_I32:
        return a->as.i32 == b->as.i32;
    case CRS_VAL_F64:
        return a->as.f64 == b->as.f64;
    case CRS_VAL_STRING: {
        const char *as = a->as.string != NULL ? a->as.string : "";
        const char *bs = b->as.string != NULL ? b->as.string : "";
        return strcmp(as, bs) == 0;
    }
    case CRS_VAL_CHAR:
        return a->as.character == b->as.character;
    case CRS_VAL_ELEMENT:
        return a->as.element_id == b->as.element_id;
    case CRS_VAL_FUNCTION:
        return a->as.closure == b->as.closure;
    case CRS_VAL_VEC:
    case CRS_VAL_ARRAY:
        return a->as.seq == b->as.seq;
    case CRS_VAL_TUPLE:
        return a->as.tuple == b->as.tuple;
    case CRS_VAL_MAP:
        return a->as.map == b->as.map;
    case CRS_VAL_ENUM:
        return a->as.enum_val == b->as.enum_val;
    case CRS_VAL_ITERATOR:
        return a->as.iter == b->as.iter;
    case CRS_VAL_RNG:
        return a->as.rng == b->as.rng;
    case CRS_VAL_RANGE:
        return a->as.range == b->as.range;
    }
    return false;
}

bool crs_value_i32_add(int32_t a, int32_t b, int32_t *out)
{
    int64_t r = (int64_t)a + (int64_t)b;
    if (r < INT32_MIN || r > INT32_MAX) {
        return false;
    }
    *out = (int32_t)r;
    return true;
}

bool crs_value_i32_sub(int32_t a, int32_t b, int32_t *out)
{
    int64_t r = (int64_t)a - (int64_t)b;
    if (r < INT32_MIN || r > INT32_MAX) {
        return false;
    }
    *out = (int32_t)r;
    return true;
}

bool crs_value_i32_mul(int32_t a, int32_t b, int32_t *out)
{
    int64_t r = (int64_t)a * (int64_t)b;
    if (r < INT32_MIN || r > INT32_MAX) {
        return false;
    }
    *out = (int32_t)r;
    return true;
}

bool crs_value_i32_div(int32_t a, int32_t b, int32_t *out)
{
    if (b == 0 || (a == INT32_MIN && b == -1)) {
        return false;
    }
    *out = a / b;
    return true;
}

bool crs_value_i32_rem(int32_t a, int32_t b, int32_t *out)
{
    if (b == 0 || (a == INT32_MIN && b == -1)) {
        return false;
    }
    *out = a % b;
    return true;
}
