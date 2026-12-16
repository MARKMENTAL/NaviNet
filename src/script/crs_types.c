#include "script/crs_types.h"

#include <stdarg.h>
#include <stdio.h>

const char *crs_type_name(enum crs_type_kind type)
{
    switch (type) {
    case CRS_TYPE_UNIT:
        return "()";
    case CRS_TYPE_BOOL:
        return "bool";
    case CRS_TYPE_I32:
        return "i32";
    case CRS_TYPE_F64:
        return "f64";
    case CRS_TYPE_STRING:
        return "String";
    case CRS_TYPE_CHAR:
        return "char";
    case CRS_TYPE_ELEMENT:
        return "Element";
    case CRS_TYPE_DOCUMENT:
        return "Document";
    case CRS_TYPE_ERROR:
        return "<error>";
    }
    return "<unknown>";
}

void crs_diag_set(struct crs_diag *diag, int line, int col, const char *fmt, ...)
{
    if (diag == NULL) {
        return;
    }
    diag->line = line;
    diag->col = col;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(diag->message, sizeof(diag->message), fmt, ap);
    va_end(ap);
}
