#include "ui/settings.h"

#include "platform/log.h"
#include "ui/storage.h"
#include "ui/theme.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void settings_defaults(struct navinet_settings *s)
{
    s->images_enabled = true;
    s->text_size = TEXT_SIZE_NORMAL;
    s->font_family = FONT_FAMILY_TERMINUS;
    s->theme_index = 0;
}

void settings_load(struct navinet_settings *s)
{
    if (s == NULL) {
        return;
    }
    settings_defaults(s);
    char path[512];
    ui_data_path(path, sizeof(path), "settings.txt");
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        return;
    }
    char line[256];
    while (fgets(line, sizeof(line), f) != NULL) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
            line[--len] = '\0';
        }
        if (strncmp(line, "images=", 7) == 0) {
            s->images_enabled = line[7] != '0';
        } else if (strncmp(line, "text_size=", 10) == 0) {
            int value = atoi(line + 10);
            if (value >= TEXT_SIZE_COMPACT && value <= TEXT_SIZE_LARGE) {
                s->text_size = (enum text_size_mode)value;
            }
        } else if (strncmp(line, "font=", 5) == 0) {
            int value = atoi(line + 5);
            if (value >= FONT_FAMILY_TERMINUS && value <= FONT_FAMILY_DEPARTURE_MONO) {
                s->font_family = (enum font_family)value;
            }
        } else if (strncmp(line, "theme=", 6) == 0) {
            s->theme_index = ui_theme_find(line + 6);
        }
    }
    fclose(f);
}

void settings_save(const struct navinet_settings *s)
{
    if (s == NULL) {
        return;
    }
    struct navinet_settings clean = *s;
    if (clean.text_size < TEXT_SIZE_COMPACT || clean.text_size > TEXT_SIZE_LARGE) {
        clean.text_size = TEXT_SIZE_NORMAL;
    }
    if (clean.font_family < FONT_FAMILY_TERMINUS ||
        clean.font_family > FONT_FAMILY_DEPARTURE_MONO) {
        clean.font_family = FONT_FAMILY_TERMINUS;
    }
    if (clean.theme_index < 0 || clean.theme_index >= ui_theme_count()) {
        clean.theme_index = 0;
    }
    if (ui_data_ensure_dir() != 0) {
        log_error("cannot create data dir %s: %s", ui_data_dir(), strerror(errno));
        return;
    }
    char tmp_path[520];
    char path[512];
    ui_data_path(path, sizeof(path), "settings.txt");
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    FILE *f = fopen(tmp_path, "w");
    if (f == NULL) {
        log_error("cannot write settings %s: %s", tmp_path, strerror(errno));
        return;
    }
    fprintf(f, "images=%d\n", clean.images_enabled ? 1 : 0);
    fprintf(f, "text_size=%d\n", (int)clean.text_size);
    fprintf(f, "font=%d\n", (int)clean.font_family);
    fprintf(f, "theme=%s\n", ui_theme_name(clean.theme_index));
    if (fclose(f) != 0) {
        log_error("cannot finish settings %s", tmp_path);
        remove(tmp_path);
        return;
    }
    if (rename(tmp_path, path) != 0) {
        log_error("cannot replace settings %s: %s", path, strerror(errno));
        remove(tmp_path);
    }
}

bool settings_images_enabled(void)
{
    struct navinet_settings s;
    settings_load(&s);
    return s.images_enabled;
}

enum text_size_mode settings_text_size(void)
{
    struct navinet_settings s;
    settings_load(&s);
    return s.text_size;
}

enum font_family settings_font_family(void)
{
    struct navinet_settings s;
    settings_load(&s);
    return s.font_family;
}

int settings_theme_index(void)
{
    struct navinet_settings s;
    settings_load(&s);
    return s.theme_index;
}

void settings_set_images_enabled(bool enabled)
{
    struct navinet_settings s;
    settings_load(&s);
    s.images_enabled = enabled;
    settings_save(&s);
}

void settings_set_text_size(enum text_size_mode size)
{
    struct navinet_settings s;
    settings_load(&s);
    s.text_size = size;
    settings_save(&s);
}

void settings_set_font_family(enum font_family family)
{
    struct navinet_settings s;
    settings_load(&s);
    s.font_family = family;
    settings_save(&s);
}

void settings_set_theme_index(int theme_index)
{
    struct navinet_settings s;
    settings_load(&s);
    s.theme_index = theme_index;
    settings_save(&s);
}
