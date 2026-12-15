#include "ui/settings.h"

#include "platform/log.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

static const char *data_dir(void)
{
    const char *env = getenv("NAVINET_DATA_DIR");
    if (env != NULL && env[0] != '\0') {
        return env;
    }
    return "data";
}

static void settings_path(char *out, size_t cap, const char *suffix)
{
    snprintf(out, cap, "%s/%s", data_dir(), suffix);
}

bool settings_images_enabled(void)
{
    char path[512];
    settings_path(path, sizeof(path), "settings.txt");
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        return true;
    }
    bool enabled = true;
    char line[160];
    while (fgets(line, sizeof(line), f) != NULL) {
        if (strncmp(line, "images=", 7) == 0) {
            enabled = line[7] != '0';
        }
    }
    fclose(f);
    return enabled;
}

void settings_set_images_enabled(bool enabled)
{
    const char *dir = data_dir();
    if (mkdir(dir, 0755) != 0 && errno != EEXIST) {
        log_error("cannot create data dir %s: %s", dir, strerror(errno));
        return;
    }
    char tmp_path[520];
    char path[512];
    settings_path(path, sizeof(path), "settings.txt");
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    FILE *f = fopen(tmp_path, "w");
    if (f == NULL) {
        log_error("cannot write settings %s: %s", tmp_path, strerror(errno));
        return;
    }
    fprintf(f, "images=%d\n", enabled ? 1 : 0);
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
