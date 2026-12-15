#include "ui/storage.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>

const char *ui_data_dir(void)
{
    const char *env = getenv("NAVINET_DATA_DIR");
    if (env != NULL && env[0] != '\0') {
        return env;
    }
    return "data";
}

void ui_data_path(char *out, size_t cap, const char *name)
{
    if (out == NULL || cap == 0) {
        return;
    }
    snprintf(out, cap, "%s/%s", ui_data_dir(), name != NULL ? name : "");
}

int ui_data_ensure_dir(void)
{
    const char *dir = ui_data_dir();
    if (mkdir(dir, 0755) != 0 && errno != EEXIST) {
        return -1;
    }
    return 0;
}
