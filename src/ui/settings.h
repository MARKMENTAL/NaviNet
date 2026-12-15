#ifndef NAVINET_UI_SETTINGS_H
#define NAVINET_UI_SETTINGS_H

#include "text/font_family.h"
#include "text/text_size.h"

#include <stdbool.h>

struct navinet_settings {
    bool images_enabled;
    enum text_size_mode text_size;
    enum font_family font_family;
    int theme_index;
};

/* Reads all settings from <data_dir>/settings.txt, applying defaults. */
void settings_load(struct navinet_settings *settings);

/* Atomically writes all settings to settings.txt. */
void settings_save(const struct navinet_settings *settings);

/* Existing convenience accessors (preserve all other settings). */
bool settings_images_enabled(void);
enum text_size_mode settings_text_size(void);
enum font_family settings_font_family(void);
int settings_theme_index(void);

void settings_set_images_enabled(bool enabled);
void settings_set_text_size(enum text_size_mode size);
void settings_set_font_family(enum font_family family);
void settings_set_theme_index(int theme_index);

#endif
