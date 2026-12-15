#ifndef NAVINET_UI_STORAGE_H
#define NAVINET_UI_STORAGE_H

#include <stddef.h>

/* Returns NAVINET_DATA_DIR when set, otherwise "data". */
const char *ui_data_dir(void);

/* Formats "<data_dir>/<name>" into out. */
void ui_data_path(char *out, size_t cap, const char *name);

/* Creates the data directory if needed. Returns 0 on success. */
int ui_data_ensure_dir(void);

#endif
