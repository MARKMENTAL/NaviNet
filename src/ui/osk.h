#ifndef NAVINET_UI_OSK_H
#define NAVINET_UI_OSK_H

#include <stdbool.h>
#include <stddef.h>

#define OSK_ROWS 5
#define OSK_COLS 11 /* maximum row width: row 0 has 11 keys, rows 1-4 have 10 */
#define OSK_LAYERS 2

struct osk_key {
    const char *label;
    const char *text;
    const char *shift_label;
    const char *shift_text;
    bool shift; /* SHIFT modifier key */
    bool backspace; /* DEL/backspace action key */
};

extern const struct osk_key osk_layers[OSK_LAYERS][OSK_ROWS][OSK_COLS];

/* Number of active keys in an OSK row (row 0 includes the DEL key). */
int osk_row_cols(int row);

void osk_key_label(const struct osk_key *key, bool shift, char *out, size_t cap);
void osk_key_text(const struct osk_key *key, bool shift, char *out, size_t cap);

#endif
