#include "script/crs_host.h"

#include "doc/document.h"
#include "form/form.h"
#include "platform/dmfm.h"
#include "script/crs_heap.h"

#include <stdio.h>
#include <string.h>

static const struct crs_host_method_desc g_methods[] = {
    { CRS_HOST_DOC_WRITE, "write", true, false, 1, { CRS_TYPE_STRING }, CRS_TYPE_UNIT, -1, false },
    { CRS_HOST_DOC_GET_ELEMENT_BY_ID, "get_element_by_id", true, false, 1,
      { CRS_TYPE_STRING }, CRS_TYPE_ELEMENT, -1, false },
    { CRS_HOST_DOC_CREATE_ELEMENT, "create_element", true, false, 1,
      { CRS_TYPE_STRING }, CRS_TYPE_ELEMENT, -1, false },
    { CRS_HOST_ELEM_SET_TEXT, "set_text", false, true, 1,
      { CRS_TYPE_STRING }, CRS_TYPE_UNIT, -1, false },
    { CRS_HOST_ELEM_GET_TEXT, "get_text", false, true, 0, { CRS_TYPE_UNIT },
      CRS_TYPE_STRING, -1, false },
    { CRS_HOST_ELEM_SET_ATTRIBUTE, "set_attribute", false, true, 2,
      { CRS_TYPE_STRING, CRS_TYPE_STRING }, CRS_TYPE_UNIT, -1, false },
    { CRS_HOST_ELEM_GET_ATTRIBUTE, "get_attribute", false, true, 1,
      { CRS_TYPE_STRING }, CRS_TYPE_STRING, -1, false },
    { CRS_HOST_ELEM_REMOVE_ATTRIBUTE, "remove_attribute", false, true, 1,
      { CRS_TYPE_STRING }, CRS_TYPE_UNIT, -1, false },
    { CRS_HOST_ELEM_SET_VISIBLE, "set_visible", false, true, 1,
      { CRS_TYPE_BOOL }, CRS_TYPE_UNIT, -1, false },
    { CRS_HOST_ELEM_APPEND_CHILD, "append_child", false, true, 1,
      { CRS_TYPE_ELEMENT }, CRS_TYPE_UNIT, -1, false },
    { CRS_HOST_ELEM_REMOVE_CHILD, "remove_child", false, true, 1,
      { CRS_TYPE_ELEMENT }, CRS_TYPE_UNIT, -1, false },
    { CRS_HOST_ELEM_ON, "on", false, true, 2,
      { CRS_TYPE_STRING, CRS_TYPE_UNIT }, CRS_TYPE_UNIT, 1, false },
    { CRS_HOST_TIMER_SET_TIMEOUT, "set_timeout", false, false, 2,
      { CRS_TYPE_I32, CRS_TYPE_UNIT }, CRS_TYPE_I32, 1, true },
    { CRS_HOST_TIMER_SET_INTERVAL, "set_interval", false, false, 2,
      { CRS_TYPE_I32, CRS_TYPE_UNIT }, CRS_TYPE_I32, 1, true },
    { CRS_HOST_TIMER_CLEAR, "clear_timer", false, false, 1,
      { CRS_TYPE_I32 }, CRS_TYPE_UNIT, -1, true },
};

const struct crs_host_method_desc *crs_host_method_find(const char *name,
                                                       bool document_receiver)
{
    if (name == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < sizeof(g_methods) / sizeof(g_methods[0]); i++) {
        if (!g_methods[i].free_function &&
            g_methods[i].document_receiver == document_receiver &&
            strcmp(g_methods[i].name, name) == 0) {
            return &g_methods[i];
        }
    }
    return NULL;
}

const struct crs_host_method_desc *crs_host_method_by_id(enum crs_host_method id)
{
    for (size_t i = 0; i < sizeof(g_methods) / sizeof(g_methods[0]); i++) {
        if (g_methods[i].id == id) {
            return &g_methods[i];
        }
    }
    return NULL;
}

void crs_host_init(struct crs_host *host, struct document *doc)
{
    if (host != NULL) {
        dmfm_memset(host, 0, sizeof(*host));
        host->doc = doc;
    }
}

void crs_host_free(struct crs_host *host)
{
    if (host == NULL) {
        return;
    }
    crs_promote_state_free(host->promote_state);
    host->promote_state = NULL;
    struct crs_event_handler *ev = host->events;
    while (ev != NULL) {
        struct crs_event_handler *next = ev->next;
        DMFM_FREE(ev->event_name);
        DMFM_FREE(ev);
        ev = next;
    }
    struct crs_timer *timer = host->timers;
    while (timer != NULL) {
        struct crs_timer *next = timer->next;
        DMFM_FREE(timer);
        timer = next;
    }
    DMFM_FREE(host->output);
    dmfm_memset(host, 0, sizeof(*host));
}

void crs_host_set_now(struct crs_host *host, double now)
{
    if (host != NULL) {
        host->now = now;
    }
}

struct crs_timer *crs_host_find_timer(struct crs_host *host, int32_t id)
{
    if (host == NULL) {
        return NULL;
    }
    for (struct crs_timer *timer = host->timers; timer != NULL;
         timer = timer->next) {
        if (timer->id == id) {
            return timer;
        }
    }
    return NULL;
}

int crs_host_clear_timer(struct crs_host *host, int32_t id)
{
    if (host == NULL) {
        return 0;
    }
    struct crs_timer *prev = NULL;
    struct crs_timer *timer = host->timers;
    while (timer != NULL) {
        if (timer->id == id) {
            if (prev != NULL) {
                prev->next = timer->next;
            } else {
                host->timers = timer->next;
            }
            if (host->timers_tail == timer) {
                host->timers_tail = prev;
            }
            DMFM_FREE(timer);
            if (host->timer_count > 0) {
                host->timer_count--;
            }
            return 1;
        }
        prev = timer;
        timer = timer->next;
    }
    return 0;
}

void crs_host_set_capture(struct crs_host *host, bool capture)
{
    if (host != NULL) {
        host->capture_writes = capture;
    }
}

void crs_host_clear_capture(struct crs_host *host)
{
    if (host == NULL) {
        return;
    }
    host->output_len = 0;
    if (host->output != NULL) {
        host->output[0] = '\0';
    }
}

const char *crs_host_output(const struct crs_host *host)
{
    if (host == NULL || host->output == NULL) {
        return "";
    }
    return host->output;
}

bool crs_host_promote(struct crs_host *host, const struct crs_value *in,
                      struct crs_value *out)
{
    if (host == NULL || host->page_arena == NULL || in == NULL || out == NULL) {
        return false;
    }
    if (host->promote_state == NULL) {
        host->promote_state = crs_promote_state_new();
        if (host->promote_state == NULL) {
            return false;
        }
    }
    return crs_value_promote_state(host->promote_state, host->page_arena, in, out);
}

void crs_host_clear_promotions(struct crs_host *host)
{
    if (host != NULL && host->promote_state != NULL) {
        crs_promote_state_clear(host->promote_state);
    }
}

static bool host_append_output(struct crs_host *host, const char *text)
{
    if (host == NULL || text == NULL) {
        return false;
    }
    size_t len = strlen(text);
    if (host->output_len + len + 2 > host->output_cap) {
        size_t cap = host->output_cap == 0 ? 256 : host->output_cap;
        while (cap < host->output_len + len + 2) {
            cap *= 2;
        }
        char *buf = dmfm_realloc(host->output, cap);
        if (buf == NULL) {
            return false;
        }
        host->output = buf;
        host->output_cap = cap;
    }
    if (len > 0) {
        dmfm_memcpy(host->output + host->output_len, text, len);
        host->output_len += len;
    }
    host->output[host->output_len++] = '\n';
    host->output[host->output_len] = '\0';
    return true;
}

static const char *val_string(const struct crs_value *v)
{
    if (v == NULL || v->type != CRS_VAL_STRING) {
        return NULL;
    }
    return v->as.string != NULL ? v->as.string : "";
}

static int host_error(char *err, size_t errlen, const char *msg)
{
    if (err != NULL && errlen > 0) {
        snprintf(err, errlen, "%s", msg);
    }
    return 1;
}

static int32_t host_alloc_timer_id(struct crs_host *host)
{
    for (int attempt = 0; attempt < CRS_HOST_TIMER_MAX + 1; attempt++) {
        if (host->next_timer_id < 1 || host->next_timer_id >= 0x7fffffff) {
            host->next_timer_id = 1;
        }
        int32_t candidate = host->next_timer_id++;
        if (crs_host_find_timer(host, candidate) == NULL) {
            return candidate;
        }
    }
    return 0;
}

static int host_register_timer(struct crs_host *host, const struct crs_value *args,
                               bool interval, struct crs_value *out, char *err,
                               size_t errlen)
{
    if (args[0].type != CRS_VAL_I32) {
        return host_error(err, errlen, "timer delay must be an i32");
    }
    if (args[1].type != CRS_VAL_FUNCTION || args[1].as.closure == NULL) {
        return host_error(err, errlen, "timer callback must be a function");
    }
    if (host->timer_count >= CRS_HOST_TIMER_MAX) {
        char msg[80];
        snprintf(msg, sizeof(msg), "too many timers (limit %d)", CRS_HOST_TIMER_MAX);
        return host_error(err, errlen, msg);
    }
    if (host->page_arena == NULL) {
        return host_error(err, errlen, "timer runtime is not available");
    }
    int32_t delay_ms = args[0].as.i32;
    if (delay_ms < 0) {
        delay_ms = 0;
    }
    if (interval && delay_ms < 1) {
        delay_ms = 1;
    }
    struct crs_value promoted;
    dmfm_memset(&promoted, 0, sizeof(promoted));
    if (!crs_host_promote(host, &args[1], &promoted)) {
        return host_error(err, errlen, "out of script page memory");
    }
    struct crs_timer *timer = dmfm_calloc(1, sizeof(*timer));
    if (timer == NULL) {
        return host_error(err, errlen, "out of timer memory");
    }
    int32_t id = host_alloc_timer_id(host);
    if (id == 0) {
        DMFM_FREE(timer);
        return host_error(err, errlen, "cannot allocate timer id");
    }
    timer->id = id;
    timer->interval = interval;
    timer->interval_seconds = (double)delay_ms / 1000.0;
    timer->due = host->now + timer->interval_seconds;
    timer->callback = promoted;
    if (host->timers_tail != NULL) {
        host->timers_tail->next = timer;
    } else {
        host->timers = timer;
    }
    host->timers_tail = timer;
    host->timer_count++;
    *out = crs_value_i32(id);
    return 0;
}

static int host_element_from_arg(struct crs_host *host, const struct crs_value *arg,
                                 struct dom_element **out, char *err, size_t errlen)
{
    if (arg == NULL || arg->type != CRS_VAL_ELEMENT) {
        return host_error(err, errlen, "expected Element handle");
    }
    struct dom_element *el = doc_get_element(host->doc, arg->as.element_id);
    if (el == NULL) {
        return host_error(err, errlen, "stale or unknown Element handle");
    }
    *out = el;
    return 0;
}

static char *host_get_text(struct dmfm_arena *scratch, struct document *doc,
                           struct dom_element *el)
{
    struct block *block = doc_element_block(doc, el);
    if (block == NULL) {
        return crs_arena_strdup_len(scratch, "", 0);
    }
    if (block->kind == BLOCK_TERMINAL) {
        const char *title = block->terminal_title != NULL ? block->terminal_title : "";
        return crs_arena_strdup_len(scratch, title, strlen(title));
    }
    size_t total = 0;
    for (int i = 0; i < block->nruns; i++) {
        if (block->runs[i].text != NULL) {
            total += strlen(block->runs[i].text);
        }
    }
    char *out = dmfm_arena_alloc(scratch, total + 1);
    if (out == NULL) {
        return NULL;
    }
    size_t at = 0;
    for (int i = 0; i < block->nruns; i++) {
        const char *text = block->runs[i].text;
        if (text == NULL) {
            continue;
        }
        size_t len = strlen(text);
        if (len > 0) {
            dmfm_memcpy(out + at, text, len);
            at += len;
        }
    }
    out[at] = '\0';
    return out;
}

int crs_host_call(struct crs_host *host, struct dmfm_arena *scratch,
                  enum crs_host_method method, const struct crs_value *args,
                  int nargs, struct crs_value *out, char *err, size_t errlen)
{
    if (host == NULL || host->doc == NULL || scratch == NULL || out == NULL) {
        return host_error(err, errlen, "script host is not available");
    }
    if (err != NULL && errlen > 0) {
        err[0] = '\0';
    }
    const struct crs_host_method_desc *desc = crs_host_method_by_id(method);
    if (desc == NULL) {
        return host_error(err, errlen, "unknown host method");
    }
    int expected = desc->nargs + (desc->has_receiver ? 1 : 0);
    if (nargs != expected) {
        return host_error(err, errlen, "host method argument count mismatch");
    }
    *out = crs_value_unit();

    switch (method) {
    case CRS_HOST_DOC_WRITE: {
        const char *text = val_string(&args[0]);
        if (text == NULL) {
            return host_error(err, errlen, "document.write expects String");
        }
        if (host->capture_writes) {
            if (!host_append_output(host, text)) {
                return host_error(err, errlen, "out of script output memory");
            }
        } else {
            const char *copy = doc_strdup_len(host->doc, text, strlen(text));
            if (copy == NULL) {
                return host_error(err, errlen, "out of document memory");
            }
            if (doc_add_text(host->doc, BLOCK_P, STYLE_BODY, copy) == NULL) {
                return host_error(err, errlen, "cannot append document output");
            }
            host->mutated = true;
        }
        return 0;
    }
    case CRS_HOST_DOC_GET_ELEMENT_BY_ID: {
        const char *id = val_string(&args[0]);
        if (id == NULL) {
            return host_error(err, errlen, "get_element_by_id expects String");
        }
        struct dom_element *el = doc_get_element_by_dom_id(host->doc, id);
        if (el == NULL) {
            char msg[140];
            snprintf(msg, sizeof(msg), "element not found: %s", id);
            return host_error(err, errlen, msg);
        }
        *out = crs_value_element(el->element_id);
        return 0;
    }
    case CRS_HOST_DOC_CREATE_ELEMENT: {
        const char *tag = val_string(&args[0]);
        if (tag == NULL) {
            return host_error(err, errlen, "create_element expects String tag");
        }
        struct dom_element *el = doc_add_element(host->doc, tag, NULL, 0);
        if (el == NULL) {
            return host_error(err, errlen, "out of document memory");
        }
        *out = crs_value_element(el->element_id);
        host->mutated = true;
        return 0;
    }
    case CRS_HOST_ELEM_SET_TEXT: {
        struct dom_element *el = NULL;
        if (host_element_from_arg(host, &args[0], &el, err, errlen) != 0) {
            return 1;
        }
        const char *text = val_string(&args[1]);
        if (text == NULL) {
            return host_error(err, errlen, "set_text expects String");
        }
        if (el->control != NULL) {
            struct form_control *control = (struct form_control *)el->control;
            form_control_set_value(control, text);
            if (control->kind == FC_SUBMIT || control->kind == FC_RESET ||
                control->kind == FC_BUTTON) {
                form_control_set_label(control, text);
            }
            if (el->attached) {
                host->mutated = true;
            }
            return 0;
        }
        if (el->form != NULL) {
            return host_error(err, errlen, "form elements have no direct text");
        }
        if (!doc_element_set_text(host->doc, el, text)) {
            return host_error(err, errlen, "element has no text block");
        }
        if (el->attached) {
            host->mutated = true;
        }
        return 0;
    }
    case CRS_HOST_ELEM_GET_TEXT: {
        struct dom_element *el = NULL;
        if (host_element_from_arg(host, &args[0], &el, err, errlen) != 0) {
            return 1;
        }
        if (el->control != NULL) {
            const struct form_control *control = el->control;
            const char *text = form_control_label(control);
            if (text == NULL || text[0] == '\0') {
                text = form_control_selected_text(control);
            }
            if (text == NULL || text[0] == '\0') {
                text = control->value != NULL ? control->value : "";
            }
            char *copy = crs_arena_strdup_len(scratch, text, strlen(text));
            if (copy == NULL) {
                return host_error(err, errlen, "out of script scratch memory");
            }
            *out = crs_value_string(copy);
            return 0;
        }
        if (el->form != NULL) {
            char *copy = crs_arena_strdup_len(scratch, "", 0);
            if (copy == NULL) {
                return host_error(err, errlen, "out of script scratch memory");
            }
            *out = crs_value_string(copy);
            return 0;
        }
        char *text = host_get_text(scratch, host->doc, el);
        if (text == NULL) {
            return host_error(err, errlen, "out of script scratch memory");
        }
        *out = crs_value_string(text);
        return 0;
    }
    case CRS_HOST_ELEM_SET_ATTRIBUTE: {
        struct dom_element *el = NULL;
        if (host_element_from_arg(host, &args[0], &el, err, errlen) != 0) {
            return 1;
        }
        const char *name = val_string(&args[1]);
        const char *value = val_string(&args[2]);
        if (name == NULL || value == NULL) {
            return host_error(err, errlen, "set_attribute expects two Strings");
        }
        doc_element_set_attribute(el, name, value);
        doc_element_sync_terminal(host->doc, el);
        host->mutated = true;
        return 0;
    }
    case CRS_HOST_ELEM_GET_ATTRIBUTE: {
        struct dom_element *el = NULL;
        if (host_element_from_arg(host, &args[0], &el, err, errlen) != 0) {
            return 1;
        }
        const char *name = val_string(&args[1]);
        if (name == NULL) {
            return host_error(err, errlen, "get_attribute expects String");
        }
        const char *value = doc_element_get_attribute(el, name);
        if (value == NULL) {
            value = "";
        }
        char *copy = crs_arena_strdup_len(scratch, value, strlen(value));
        if (copy == NULL) {
            return host_error(err, errlen, "out of script scratch memory");
        }
        *out = crs_value_string(copy);
        return 0;
    }
    case CRS_HOST_ELEM_REMOVE_ATTRIBUTE: {
        struct dom_element *el = NULL;
        if (host_element_from_arg(host, &args[0], &el, err, errlen) != 0) {
            return 1;
        }
        const char *name = val_string(&args[1]);
        if (name == NULL) {
            return host_error(err, errlen, "remove_attribute expects String");
        }
        doc_element_remove_attribute(el, name);
        host->mutated = true;
        return 0;
    }
    case CRS_HOST_ELEM_SET_VISIBLE: {
        struct dom_element *el = NULL;
        if (host_element_from_arg(host, &args[0], &el, err, errlen) != 0) {
            return 1;
        }
        if (args[1].type != CRS_VAL_BOOL) {
            return host_error(err, errlen, "set_visible expects bool");
        }
        el->visible = args[1].as.boolean != 0;
        struct block *block = doc_element_block(host->doc, el);
        if (block != NULL) {
            block->hidden = !el->visible;
        }
        if (el->attached) {
            host->mutated = true;
        }
        return 0;
    }
    case CRS_HOST_ELEM_APPEND_CHILD: {
        struct dom_element *parent = NULL;
        struct dom_element *child = NULL;
        if (host_element_from_arg(host, &args[0], &parent, err, errlen) != 0) {
            return 1;
        }
        if (host_element_from_arg(host, &args[1], &child, err, errlen) != 0) {
            return 1;
        }
        if (!doc_element_attach_child(host->doc, parent, child)) {
            return host_error(err, errlen, "cannot append child to element");
        }
        host->mutated = true;
        return 0;
    }
    case CRS_HOST_ELEM_REMOVE_CHILD: {
        struct dom_element *parent = NULL;
        struct dom_element *child = NULL;
        if (host_element_from_arg(host, &args[0], &parent, err, errlen) != 0) {
            return 1;
        }
        if (host_element_from_arg(host, &args[1], &child, err, errlen) != 0) {
            return 1;
        }
        if (!doc_element_remove_child(host->doc, parent, child)) {
            return host_error(err, errlen, "cannot remove child from element");
        }
        host->mutated = true;
        return 0;
    }
    case CRS_HOST_ELEM_ON: {
        struct dom_element *el = NULL;
        if (host_element_from_arg(host, &args[0], &el, err, errlen) != 0) {
            return 1;
        }
        const char *event_name = val_string(&args[1]);
        if (event_name == NULL) {
            return host_error(err, errlen, "on() expects an event name String");
        }
        if (strcmp(event_name, "click") != 0 && strcmp(event_name, "change") != 0 &&
            strcmp(event_name, "submit") != 0 && strcmp(event_name, "focus") != 0 &&
            strcmp(event_name, "blur") != 0 && strcmp(event_name, "mouseover") != 0 &&
            strcmp(event_name, "mouseout") != 0 && strcmp(event_name, "load") != 0) {
            char msg[120];
            snprintf(msg, sizeof(msg), "unsupported event '%s'", event_name);
            return host_error(err, errlen, msg);
        }
        if (args[2].type != CRS_VAL_FUNCTION || args[2].as.closure == NULL) {
            return host_error(err, errlen, "on() callback must be a function");
        }
        if (host->page_arena == NULL) {
            return host_error(err, errlen, "event runtime is not available");
        }
        struct crs_value promoted;
        dmfm_memset(&promoted, 0, sizeof(promoted));
        if (!crs_host_promote(host, &args[2], &promoted)) {
            return host_error(err, errlen, "out of script page memory");
        }
        struct crs_event_handler *handler = dmfm_calloc(1, sizeof(*handler));
        if (handler == NULL) {
            return host_error(err, errlen, "out of event memory");
        }
        handler->element_id = el->element_id;
        handler->event_name = dmfm_strdup(event_name);
        if (handler->event_name == NULL) {
            DMFM_FREE(handler);
            return host_error(err, errlen, "out of event memory");
        }
        handler->callback = promoted;
        if (host->events_tail != NULL) {
            host->events_tail->next = handler;
        } else {
            host->events = handler;
        }
        host->events_tail = handler;
        return 0;
    }
    case CRS_HOST_TIMER_SET_TIMEOUT:
        return host_register_timer(host, args, false, out, err, errlen);
    case CRS_HOST_TIMER_SET_INTERVAL:
        return host_register_timer(host, args, true, out, err, errlen);
    case CRS_HOST_TIMER_CLEAR: {
        if (args[0].type != CRS_VAL_I32) {
            return host_error(err, errlen, "clear_timer expects an i32 id");
        }
        (void)crs_host_clear_timer(host, args[0].as.i32);
        *out = crs_value_unit();
        return 0;
    }
    case CRS_HOST_METHOD_COUNT:
        break;
    }
    return host_error(err, errlen, "unsupported host method");
}
