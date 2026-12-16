#ifndef NAVINET_SCRIPT_CRS_TYPES_H
#define NAVINET_SCRIPT_CRS_TYPES_H

#include <stddef.h>

enum crs_type_kind {
    CRS_TYPE_UNIT = 0,
    CRS_TYPE_BOOL,
    CRS_TYPE_I32,
    CRS_TYPE_F64,
    CRS_TYPE_STRING,
    CRS_TYPE_CHAR,
    CRS_TYPE_ELEMENT,
    CRS_TYPE_DOCUMENT,
    CRS_TYPE_ERROR,
};

struct crs_diag {
    int line;
    int col;
    char message[200];
};

const char *crs_type_name(enum crs_type_kind type);
void crs_diag_set(struct crs_diag *diag, int line, int col, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));

#endif
