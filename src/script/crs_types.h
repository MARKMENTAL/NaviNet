#ifndef NAVINET_SCRIPT_CRS_TYPES_H
#define NAVINET_SCRIPT_CRS_TYPES_H

#include "platform/dmfm.h"

#include <stdbool.h>
#include <stddef.h>

#define CRS_MAX_FN_PARAMS 16
#define CRS_MAX_TYPE_ARGS 4

enum crs_type_kind {
    CRS_TYPE_UNIT = 0,
    CRS_TYPE_BOOL,
    CRS_TYPE_I32,
    CRS_TYPE_F64,
    CRS_TYPE_STRING,
    CRS_TYPE_CHAR,
    CRS_TYPE_ELEMENT,
    CRS_TYPE_DOCUMENT,
    CRS_TYPE_FUNCTION,
    CRS_TYPE_VEC,
    CRS_TYPE_ARRAY,
    CRS_TYPE_TUPLE,
    CRS_TYPE_MAP,
    CRS_TYPE_OPTION,
    CRS_TYPE_RESULT,
    CRS_TYPE_ITERATOR,
    CRS_TYPE_RNG,
    CRS_TYPE_RANGE,
    CRS_TYPE_ERROR,
};

struct crs_type {
    enum crs_type_kind kind;
    int nparams;
    const struct crs_type *params[CRS_MAX_FN_PARAMS];
    const struct crs_type *return_type;
    int nargs;
    const struct crs_type *args[CRS_MAX_TYPE_ARGS];
    int array_len;
};

struct crs_diag {
    int line;
    int col;
    char message[200];
};

const struct crs_type *crs_type_of(enum crs_type_kind kind);
const struct crs_type *crs_type_fn(struct dmfm_arena *arena,
                                   const struct crs_type *const *params, int nparams,
                                   const struct crs_type *return_type);
const struct crs_type *crs_type_fn_infer(struct dmfm_arena *arena,
                                         const struct crs_type *const *params,
                                         int nparams);
const struct crs_type *crs_type_ctor(struct dmfm_arena *arena,
                                     enum crs_type_kind kind,
                                     const struct crs_type *const *args, int nargs);
const struct crs_type *crs_type_array_of(struct dmfm_arena *arena,
                                         const struct crs_type *elem, int len);
bool crs_type_equal(const struct crs_type *a, const struct crs_type *b);
bool crs_type_is(const struct crs_type *type, enum crs_type_kind kind);
const char *crs_type_describe(const struct crs_type *type, char *out, size_t cap);
const char *crs_type_name(enum crs_type_kind type);
void crs_diag_set(struct crs_diag *diag, int line, int col, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));

#endif
