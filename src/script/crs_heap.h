#ifndef NAVINET_SCRIPT_CRS_HEAP_H
#define NAVINET_SCRIPT_CRS_HEAP_H

#include "platform/dmfm.h"
#include "script/crs_value.h"

#include <stdbool.h>

struct crs_promote_state;

/* Deep-copies a runtime value (strings, closures, cells, collections, enums
 * and iterators) into the persistent page arena. Persistent objects are reused
 * so mutable callback captures keep sharing the same cells/collections. */
bool crs_value_promote(struct dmfm_arena *page, const struct crs_value *in,
                       struct crs_value *out);

/* Promotion state shares copies across multiple promote calls in one script
 * run/callback (for example two Element.on callbacks capturing the same vec or
 * mutable local). The caller must clear the state before the scratch arena is
 * reset so stale scratch addresses are never reused. */
struct crs_promote_state *crs_promote_state_new(void);
void crs_promote_state_free(struct crs_promote_state *state);
void crs_promote_state_clear(struct crs_promote_state *state);
bool crs_value_promote_state(struct crs_promote_state *state,
                             struct dmfm_arena *page, const struct crs_value *in,
                             struct crs_value *out);

#endif
