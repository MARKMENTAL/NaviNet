#ifndef NAVINET_SCRIPT_CRS_HEAP_H
#define NAVINET_SCRIPT_CRS_HEAP_H

#include "platform/dmfm.h"
#include "script/crs_value.h"

#include <stdbool.h>

/* Deep-copies a runtime value (strings/closures/upvalue cells) into the
 * persistent page arena. Persistent closures/cells are reused so mutable
 * callback captures keep sharing the same cell. */
bool crs_value_promote(struct dmfm_arena *page, const struct crs_value *in,
                       struct crs_value *out);

#endif
