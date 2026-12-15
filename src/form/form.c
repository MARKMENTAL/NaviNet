#include "form/form.h"

#include <stdlib.h>
#include <string.h>

static char *dup_str(const char *s)
{
    return s != NULL ? strdup(s) : NULL;
}

struct form *form_create(void)
{
    return calloc(1, sizeof(struct form));
}

static void control_free(struct form_control *control)
{
    if (control == NULL) {
        return;
    }
    free(control->name);
    free(control->value);
    free(control->default_value);
    for (int i = 0; i < control->noptions; i++) {
        free(control->options[i].text);
        free(control->options[i].value);
    }
    free(control->options);
    free(control);
}

void form_free(struct form *form)
{
    if (form == NULL) {
        return;
    }
    free(form->action);
    free(form->method);
    for (int i = 0; i < form->ncontrols; i++) {
        control_free(form->controls[i]);
    }
    free(form->controls);
    free(form);
}

struct form_control *form_add_control(struct form *form, enum form_control_kind kind)
{
    if (form == NULL) {
        return NULL;
    }
    if (form->ncontrols >= form->controls_capacity) {
        int cap = form->controls_capacity == 0 ? 8 : form->controls_capacity * 2;
        struct form_control **p = realloc(form->controls, (size_t)cap * sizeof(*p));
        if (p == NULL) {
            return NULL;
        }
        form->controls = p;
        form->controls_capacity = cap;
    }
    struct form_control *control = calloc(1, sizeof(*control));
    if (control == NULL) {
        return NULL;
    }
    control->kind = kind;
    control->form = form;
    form->controls[form->ncontrols++] = control;
    return control;
}

void form_control_set_name(struct form_control *control, const char *name)
{
    if (control == NULL) {
        return;
    }
    char *copy = dup_str(name);
    free(control->name);
    control->name = copy;
}

void form_control_set_value(struct form_control *control, const char *value)
{
    if (control == NULL) {
        return;
    }
    char *copy = dup_str(value);
    free(control->value);
    control->value = copy;
}

void form_control_set_default_value(struct form_control *control, const char *value)
{
    if (control == NULL) {
        return;
    }
    char *copy = dup_str(value);
    free(control->default_value);
    control->default_value = copy;
}

struct form_option *form_control_add_option(struct form_control *control,
                                             const char *text, const char *value)
{
    if (control == NULL) {
        return NULL;
    }
    if (control->noptions >= control->options_capacity) {
        int cap = control->options_capacity == 0 ? 8 : control->options_capacity * 2;
        struct form_option *p = realloc(control->options, (size_t)cap * sizeof(*p));
        if (p == NULL) {
            return NULL;
        }
        control->options = p;
        control->options_capacity = cap;
    }
    struct form_option *opt = &control->options[control->noptions++];
    memset(opt, 0, sizeof(*opt));
    opt->text = dup_str(text != NULL ? text : "");
    opt->value = dup_str(value != NULL ? value : (text != NULL ? text : ""));
    if (opt->text == NULL || opt->value == NULL) {
        free(opt->text);
        free(opt->value);
        control->noptions--;
        return NULL;
    }
    return opt;
}
