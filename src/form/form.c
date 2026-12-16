#include "platform/dmfm.h"
#include "form/form.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *dup_str(const char *s)
{
    return s != NULL ? dmfm_strdup(s) : NULL;
}

struct form *form_create(void)
{
    return dmfm_calloc(1, sizeof(struct form));
}

static void control_free(struct form_control *control)
{
    if (control == NULL) {
        return;
    }
    DMFM_FREE(control->name);
    DMFM_FREE(control->value);
    DMFM_FREE(control->default_value);
    DMFM_FREE(control->label);
    for (int i = 0; i < control->noptions; i++) {
        DMFM_FREE(control->options[i].text);
        DMFM_FREE(control->options[i].value);
    }
    DMFM_FREE(control->options);
    DMFM_FREE(control);
}

void form_free(struct form *form)
{
    if (form == NULL) {
        return;
    }
    DMFM_FREE(form->action);
    DMFM_FREE(form->name);
    DMFM_FREE(form->method);
    for (int i = 0; i < form->ncontrols; i++) {
        control_free(form->controls[i]);
    }
    DMFM_FREE(form->controls);
    DMFM_FREE(form);
}

void form_set_action(struct form *form, const char *action)
{
    if (form == NULL) {
        return;
    }
    char *copy = dup_str(action);
    DMFM_FREE(form->action);
    form->action = copy;
}

void form_set_name(struct form *form, const char *name)
{
    if (form == NULL) {
        return;
    }
    char *copy = dup_str(name);
    DMFM_FREE(form->name);
    form->name = copy;
}

void form_set_method(struct form *form, const char *method)
{
    if (form == NULL) {
        return;
    }
    char *copy = dup_str(method != NULL && method[0] != '\0' ? method : "get");
    if (copy != NULL) {
        for (char *p = copy; *p != '\0'; p++) {
            if (*p >= 'A' && *p <= 'Z') {
                *p = (char)(*p - 'A' + 'a');
            }
        }
    }
    DMFM_FREE(form->method);
    form->method = copy;
}

struct form_control *form_add_control(struct form *form, enum form_control_kind kind)
{
    if (form == NULL) {
        return NULL;
    }
    if (form->ncontrols >= form->controls_capacity) {
        int cap = form->controls_capacity == 0 ? 8 : form->controls_capacity * 2;
        struct form_control **p = dmfm_realloc(form->controls, (size_t)cap * sizeof(*p));
        if (p == NULL) {
            return NULL;
        }
        form->controls = p;
        form->controls_capacity = cap;
    }
    struct form_control *control = dmfm_calloc(1, sizeof(*control));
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
    DMFM_FREE(control->name);
    control->name = copy;
}

void form_control_set_value(struct form_control *control, const char *value)
{
    if (control == NULL) {
        return;
    }
    char *copy = dup_str(value);
    DMFM_FREE(control->value);
    control->value = copy;
}

void form_control_set_default_value(struct form_control *control, const char *value)
{
    if (control == NULL) {
        return;
    }
    char *copy = dup_str(value);
    DMFM_FREE(control->default_value);
    control->default_value = copy;
}

void form_control_set_label(struct form_control *control, const char *label)
{
    if (control == NULL) {
        return;
    }
    char *copy = dup_str(label);
    DMFM_FREE(control->label);
    control->label = copy;
}

void form_control_set_checked(struct form_control *control, bool checked)
{
    if (control == NULL) {
        return;
    }
    control->checked = checked;
}

void form_control_select_option(struct form_control *control, int index)
{
    if (control == NULL || index < 0 || index >= control->noptions) {
        return;
    }
    for (int i = 0; i < control->noptions; i++) {
        control->options[i].selected = (i == index);
    }
}

const char *form_control_label(const struct form_control *control)
{
    if (control == NULL) {
        return "";
    }
    if (control->label != NULL && control->label[0] != '\0') {
        return control->label;
    }
    if (control->value != NULL && control->value[0] != '\0') {
        return control->value;
    }
    switch (control->kind) {
    case FC_SUBMIT:
        return "Submit";
    case FC_RESET:
        return "Reset";
    case FC_BUTTON:
        return "Button";
    case FC_IMAGE:
        return "[image]";
    default:
        return "";
    }
}

const char *form_control_selected_text(const struct form_control *control)
{
    if (control == NULL) {
        return "";
    }
    if (control->kind == FC_SELECT && control->noptions > 0) {
        for (int i = 0; i < control->noptions; i++) {
            if (control->options[i].selected) {
                return control->options[i].text != NULL ? control->options[i].text : "";
            }
        }
        const char *text = control->options[0].text;
        return text != NULL ? text : "";
    }
    if (control->value != NULL) {
        return control->value;
    }
    return "";
}

const char *form_control_selected_value(const struct form_control *control)
{
    if (control == NULL) {
        return "";
    }
    if (control->kind == FC_SELECT && control->noptions > 0) {
        for (int i = 0; i < control->noptions; i++) {
            if (control->options[i].selected) {
                return control->options[i].value != NULL ? control->options[i].value : "";
            }
        }
        const char *value = control->options[0].value;
        return value != NULL ? value : "";
    }
    if (control->value != NULL && control->value[0] != '\0') {
        return control->value;
    }
    if ((control->kind == FC_CHECKBOX || control->kind == FC_RADIO)) {
        return "on";
    }
    return control->value != NULL ? control->value : "";
}

void form_reset(struct form *form)
{
    if (form == NULL) {
        return;
    }
    for (int i = 0; i < form->ncontrols; i++) {
        struct form_control *control = form->controls[i];
        form_control_set_value(control, control->default_value);
        control->checked = control->default_checked;
        for (int k = 0; k < control->noptions; k++) {
            control->options[k].selected = control->options[k].default_selected;
        }
    }
}

struct form_option *form_control_add_option(struct form_control *control,
                                             const char *text, const char *value)
{
    if (control == NULL) {
        return NULL;
    }
    if (control->noptions >= control->options_capacity) {
        int cap = control->options_capacity == 0 ? 8 : control->options_capacity * 2;
        struct form_option *p = dmfm_realloc(control->options, (size_t)cap * sizeof(*p));
        if (p == NULL) {
            return NULL;
        }
        control->options = p;
        control->options_capacity = cap;
    }
    struct form_option *opt = &control->options[control->noptions++];
    dmfm_memset(opt, 0, sizeof(*opt));
    opt->text = dup_str(text != NULL ? text : "");
    opt->value = dup_str(value != NULL ? value : (text != NULL ? text : ""));
    if (opt->text == NULL || opt->value == NULL) {
        DMFM_FREE(opt->text);
        DMFM_FREE(opt->value);
        control->noptions--;
        return NULL;
    }
    return opt;
}

static int query_put(char *out, size_t outlen, size_t *len, char c)
{
    if (out == NULL || outlen == 0) {
        return -1;
    }
    if (*len + 1 >= outlen) {
        return -1;
    }
    out[(*len)++] = c;
    out[*len] = '\0';
    return 0;
}

static int query_encode(const char *text, char *out, size_t outlen, size_t *len)
{
    static const char hex[] = "0123456789ABCDEF";
    if (text == NULL) {
        return 0;
    }
    for (const unsigned char *p = (const unsigned char *)text; *p != '\0'; p++) {
        unsigned char c = *p;
        bool safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                    (c >= '0' && c <= '9') || c == '*' || c == '-' || c == '.' ||
                    c == '_';
        if (safe) {
            if (query_put(out, outlen, len, (char)c) != 0) {
                return -1;
            }
        } else if (c == ' ') {
            if (query_put(out, outlen, len, '+') != 0) {
                return -1;
            }
        } else {
            if (query_put(out, outlen, len, '%') != 0 ||
                query_put(out, outlen, len, hex[c >> 4]) != 0 ||
                query_put(out, outlen, len, hex[c & 0x0f]) != 0) {
                return -1;
            }
        }
    }
    return 0;
}

static const char *query_control_value(const struct form_control *control)
{
    switch (control->kind) {
    case FC_CHECKBOX:
    case FC_RADIO:
        if (control->value != NULL && control->value[0] != '\0') {
            return control->value;
        }
        return "on";
    case FC_SELECT:
        return form_control_selected_value(control);
    case FC_SUBMIT:
    case FC_IMAGE:
    case FC_RESET:
    case FC_BUTTON:
        if (control->value != NULL && control->value[0] != '\0') {
            return control->value;
        }
        return form_control_label(control);
    default:
        return control->value != NULL ? control->value : "";
    }
}

int form_build_query(const struct form *form, const struct form_control *submit,
                     char *out, size_t outlen)
{
    if (out == NULL || outlen == 0) {
        return -1;
    }
    out[0] = '\0';
    if (form == NULL) {
        return 0;
    }
    size_t len = 0;
    bool first = true;
    for (int i = 0; i < form->ncontrols; i++) {
        const struct form_control *control = form->controls[i];
        if (control == NULL || control->disabled) {
            continue;
        }
        if (control->name == NULL || control->name[0] == '\0') {
            continue;
        }
        switch (control->kind) {
        case FC_RESET:
        case FC_BUTTON:
            continue;
        case FC_SUBMIT:
        case FC_IMAGE:
            if (control != submit) {
                continue;
            }
            break;
        case FC_CHECKBOX:
        case FC_RADIO:
            if (!control->checked) {
                continue;
            }
            break;
        default:
            break;
        }
        if (!first) {
            if (query_put(out, outlen, &len, '&') != 0) {
                return -1;
            }
        }
        first = false;
        if (query_encode(control->name, out, outlen, &len) != 0 ||
            query_put(out, outlen, &len, '=') != 0 ||
            query_encode(query_control_value(control), out, outlen, &len) != 0) {
            return -1;
        }
    }
    return 0;
}
