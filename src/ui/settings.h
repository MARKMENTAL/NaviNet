#ifndef NAVINET_UI_SETTINGS_H
#define NAVINET_UI_SETTINGS_H

#include <stdbool.h>

/* Reads images=0/1 from <data_dir>/settings.txt (default true). */
bool settings_images_enabled(void);

/* Writes images=0/1 atomically to <data_dir>/settings.txt. */
void settings_set_images_enabled(bool enabled);

#endif
