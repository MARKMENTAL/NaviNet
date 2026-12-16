#include "platform/dmfm.h"
#include "canvas/ppm.h"

#include "platform/log.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int ppm_write(const char *path, const uint32_t *pixels, int width, int height)
{
    if (path == NULL || pixels == NULL || width <= 0 || height <= 0) {
        return -1;
    }

    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        log_error("cannot write screenshot %s: %s", path, strerror(errno));
        return -1;
    }
    if (fprintf(f, "P6\n%d %d\n255\n", width, height) < 0) {
        fclose(f);
        return -1;
    }

    unsigned char *row = dmfm_malloc((size_t)width * 3u);
    if (row == NULL) {
        fclose(f);
        return -1;
    }
    for (int y = 0; y < height; y++) {
        const uint32_t *src = pixels + (size_t)y * (size_t)width;
        for (int x = 0; x < width; x++) {
            uint32_t p = src[x];
            row[x * 3 + 0] = (unsigned char)((p >> 16) & 0xffu);
            row[x * 3 + 1] = (unsigned char)((p >> 8) & 0xffu);
            row[x * 3 + 2] = (unsigned char)(p & 0xffu);
        }
        if (fwrite(row, 3u, (size_t)width, f) != (size_t)width) {
            DMFM_FREE(row);
            fclose(f);
            return -1;
        }
    }
    DMFM_FREE(row);
    if (fclose(f) != 0) {
        return -1;
    }
    log_info("screenshot written: %s (%dx%d)", path, width, height);
    return 0;
}
