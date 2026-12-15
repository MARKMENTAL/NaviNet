#ifndef NAVINET_UI_SETTINGS_H
#define NAVINET_UI_SETTINGS_H

#include "text/text_size.h"

#include <stdbool.h>

/* Reads images=0/1 and text_size=0/1/2 from <data_dir>/settings.txt.
 * Defaults: images enabled, normal text size. */
bool settings_images_enabled(void);
enum text_size_mode settings_text_size(void);

/* Atomically updates settings.txt while preserving the other setting. */
void settings_set_images_enabled(bool enabled);
void settings_set_text_size(enum text_size_mode size);

#endif
