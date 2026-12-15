#include "ui/settings.h"

#include "platform/log.h"
#include "ui/storage.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void settings_read(bool *images, enum text_size_mode *text_size)
{
    *images = true;
    *text_size = TEXT_SIZE_NORMAL;
    char path[512];
    ui_data_path(path, sizeof(path), "settings.txt");
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        return;
    }
    char line[160];
    while (fgets(line, sizeof(line), f) != NULL) {
        if (strncmp(line, "images=", 7) == 0) {
            *images = line[7] != '0';
        } else if (strncmp(line, "text_size=", 10) == 0) {
            int value = atoi(line + 10);
            if (value >= TEXT_SIZE_COMPACT && value <= TEXT_SIZE_LARGE) {
                *text_size = (enum text_size_mode)value;
            }
        }
    }
    fclose(f);
}

static void settings_write(bool images, enum text_size_mode text_size)
{
    if (ui_data_ensure_dir() != 0) {
        log_error("cannot create data dir %s: %s", ui_data_dir(), strerror(errno));
        return;
    }
    if (text_size < TEXT_SIZE_COMPACT || text_size > TEXT_SIZE_LARGE) {
        text_size = TEXT_SIZE_NORMAL;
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
    fprintf(f, "images=%d\n", images ? 1 : 0);
    fprintf(f, "text_size=%d\n", (int)text_size);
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
    bool images;
    enum text_size_mode text_size;
    settings_read(&images, &text_size);
    return images;
}

enum text_size_mode settings_text_size(void)
{
    bool images;
    enum text_size_mode text_size;
    settings_read(&images, &text_size);
    return text_size;
}

void settings_set_images_enabled(bool enabled)
{
    enum text_size_mode text_size = settings_text_size();
    settings_write(enabled, text_size);
}

void settings_set_text_size(enum text_size_mode size)
{
    bool images = settings_images_enabled();
    settings_write(images, size);
}
