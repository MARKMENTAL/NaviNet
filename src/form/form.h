#ifndef NAVINET_FORM_FORM_H
#define NAVINET_FORM_FORM_H

#include <stdbool.h>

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
    bool checked;
    bool default_checked;
    struct form_option *options;
    int noptions;
    int options_capacity;
    int size; /* text input size in characters */
    int rows;
    int cols;
    struct form *form;
};

struct form {
    char *action;
    char *method; /* "get" or "post" */
    struct form_control **controls;
    int ncontrols;
    int controls_capacity;
};

struct form *form_create(void);
void form_free(struct form *form);
struct form_control *form_add_control(struct form *form, enum form_control_kind kind);
void form_control_set_name(struct form_control *control, const char *name);
void form_control_set_value(struct form_control *control, const char *value);
void form_control_set_default_value(struct form_control *control, const char *value);
struct form_option *form_control_add_option(struct form_control *control,
                                             const char *text, const char *value);

#endif
