#ifndef NAVINET_FORM_FORM_H
#define NAVINET_FORM_FORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum form_control_kind {
    FC_TEXT = 0,
    FC_PASSWORD,
    FC_HIDDEN,
    FC_CHECKBOX,
    FC_RADIO,
    FC_SUBMIT,
    FC_RESET,
    FC_BUTTON,
    FC_IMAGE,
    FC_TEXTAREA,
    FC_SELECT,
};

struct form;
struct form_control;
struct doc_arena;

struct form_option {
    char *text;
    char *value;
    bool selected;
    bool default_selected;
};

struct form_control {
    enum form_control_kind kind;
    char *name;
    char *value;
    char *default_value;
    char *label;
    bool checked;
    bool default_checked;
    bool disabled;
    struct form_option *options;
    int noptions;
    int options_capacity;
    int size; /* text input size in characters */
    int rows;
    int cols;
    struct form *form;
    uint32_t element_id;
};

struct form {
    char *action;
    char *name;
    char *method; /* "get" or "post" */
    struct form_control **controls;
    int ncontrols;
    int controls_capacity;
    uint32_t element_id;
    struct doc_arena *arena;
};

struct form *form_create(void);
struct form *form_create_in_arena(struct doc_arena *arena);
void form_free(struct form *form);
struct form_control *form_add_control(struct form *form, enum form_control_kind kind);
void form_control_set_name(struct form_control *control, const char *name);
void form_control_set_value(struct form_control *control, const char *value);
void form_control_set_default_value(struct form_control *control, const char *value);
void form_control_set_label(struct form_control *control, const char *label);
void form_control_set_checked(struct form_control *control, bool checked);
struct form_option *form_control_add_option(struct form_control *control,
                                             const char *text, const char *value);
void form_control_select_option(struct form_control *control, int index);
void form_set_action(struct form *form, const char *action);
void form_set_name(struct form *form, const char *name);
void form_set_method(struct form *form, const char *method);

/* Display/value helpers. */
const char *form_control_label(const struct form_control *control);
const char *form_control_selected_text(const struct form_control *control);
const char *form_control_selected_value(const struct form_control *control);

/* Restores values/checked/selected flags from defaults. */
void form_reset(struct form *form);

/* Build the application/x-www-form-urlencoded query for a GET submission.
 * submit is the activated submit/image button (its name/value is included) or
 * NULL. Returns 0 on success, -1 if out is too small. */
int form_build_query(const struct form *form, const struct form_control *submit,
                     char *out, size_t outlen);

#endif
