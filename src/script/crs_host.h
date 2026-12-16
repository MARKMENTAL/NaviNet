#ifndef NAVINET_SCRIPT_CRS_HOST_H
#define NAVINET_SCRIPT_CRS_HOST_H

#include "script/crs_types.h"
#include "script/crs_value.h"

#include <stdbool.h>
#include <stddef.h>

struct document;
struct dmfm_arena;

enum crs_host_method {
    CRS_HOST_DOC_WRITE = 0,
    CRS_HOST_DOC_GET_ELEMENT_BY_ID,
    CRS_HOST_DOC_CREATE_ELEMENT,
    CRS_HOST_ELEM_SET_TEXT,
    CRS_HOST_ELEM_GET_TEXT,
    CRS_HOST_ELEM_SET_ATTRIBUTE,
    CRS_HOST_ELEM_GET_ATTRIBUTE,
    CRS_HOST_ELEM_REMOVE_ATTRIBUTE,
    CRS_HOST_ELEM_SET_VISIBLE,
    CRS_HOST_ELEM_APPEND_CHILD,
    CRS_HOST_ELEM_REMOVE_CHILD,
    CRS_HOST_ELEM_ON,
    CRS_HOST_TIMER_SET_TIMEOUT,
    CRS_HOST_TIMER_SET_INTERVAL,
    CRS_HOST_TIMER_CLEAR,
    CRS_HOST_METHOD_COUNT,
};

#define CRS_HOST_TIMER_MAX 32

struct crs_host_method_desc {
    enum crs_host_method id;
    const char *name;
    bool document_receiver;
    bool has_receiver;
    int nargs;
    enum crs_type_kind arg_types[3];
    enum crs_type_kind return_type;
    int callback_arg_index;
    bool free_function;
};

const struct crs_host_method_desc *crs_host_method_find(const char *name,
                                                       bool document_receiver);
const struct crs_host_method_desc *crs_host_method_by_id(enum crs_host_method id);

struct crs_event_handler {
    uint32_t element_id;
    char *event_name;
    struct crs_value callback;
    struct crs_event_handler *next;
};

struct crs_timer {
    int32_t id;
    bool interval;
    bool firing;
    double interval_seconds;
    double due;
    struct crs_value callback;
    struct crs_timer *next;
};

struct crs_promote_state;

struct crs_host {
    struct document *doc;
    struct dmfm_arena *page_arena;
    struct crs_promote_state *promote_state;
    bool capture_writes;
    bool mutated;
    char *output;
    size_t output_len;
    size_t output_cap;
    struct crs_event_handler *events;
    struct crs_event_handler *events_tail;
    double now;
    int32_t next_timer_id;
    int timer_count;
    struct crs_timer *timers;
    struct crs_timer *timers_tail;
};

void crs_host_init(struct crs_host *host, struct document *doc);
void crs_host_free(struct crs_host *host);
void crs_host_set_now(struct crs_host *host, double now);
struct crs_timer *crs_host_find_timer(struct crs_host *host, int32_t id);
int crs_host_clear_timer(struct crs_host *host, int32_t id);
void crs_host_set_capture(struct crs_host *host, bool capture);
void crs_host_clear_capture(struct crs_host *host);
const char *crs_host_output(const struct crs_host *host);
bool crs_host_promote(struct crs_host *host, const struct crs_value *in,
                      struct crs_value *out);
void crs_host_clear_promotions(struct crs_host *host);

int crs_host_call(struct crs_host *host, struct dmfm_arena *scratch,
                  enum crs_host_method method, const struct crs_value *args,
                  int nargs, struct crs_value *out, char *err, size_t errlen);

#endif
