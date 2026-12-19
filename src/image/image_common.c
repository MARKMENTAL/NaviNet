#include "image/image_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

void image_codec_error(char *err, size_t errlen, const char *message)
{
    if (err != NULL && errlen > 0) {
        snprintf(err, errlen, "%s",
                 message != NULL && message[0] != '\0' ? message : "image decode error");
    }
}

uint32_t image_pack_rgba(unsigned r, unsigned g, unsigned b, unsigned a)
{
    return ((uint32_t)(a & 0xFFu) << 24) | ((uint32_t)(r & 0xFFu) << 16) |
           ((uint32_t)(g & 0xFFu) << 8) | (uint32_t)(b & 0xFFu);
}

int image_plan_size(int natural_w, int natural_h, int max_w, int max_h,
                    size_t max_pixels, int *out_w, int *out_h)
{
    if (natural_w <= 0 || natural_h <= 0 || natural_w > IMAGE_MAX_DIMENSION ||
        natural_h > IMAGE_MAX_DIMENSION || out_w == NULL || out_h == NULL) {
        return -1;
    }
    if (max_w <= 0 || max_w > natural_w) {
        max_w = natural_w;
    }
    if (max_h <= 0 || max_h > natural_h) {
        max_h = natural_h;
    }
    long long w = natural_w;
    long long h = natural_h;
    if (w > max_w || h > max_h) {
        if ((long long)max_w * natural_h < (long long)max_h * natural_w) {
            /* Width is the tighter fit. */
            w = max_w;
            h = ((long long)natural_h * max_w) / natural_w;
        } else {
            /* Height is the tighter fit. */
            h = max_h;
            w = ((long long)natural_w * max_h) / natural_h;
        }
    }
    if (w < 1) {
        w = 1;
    }
    if (h < 1) {
        h = 1;
    }
    if (max_pixels > 0 && (uint64_t)w * (uint64_t)h > (uint64_t)max_pixels) {
        double ratio = sqrt((double)max_pixels / ((double)w * (double)h));
        int nw = (int)((double)w * ratio);
        int nh = (int)((double)h * ratio);
        if (nw < 1) {
            nw = 1;
        }
        if (nh < 1) {
            nh = 1;
        }
        while ((uint64_t)nw * (uint64_t)nh > (uint64_t)max_pixels) {
            if (nw >= nh && nw > 1) {
                nw--;
            } else if (nh > 1) {
                nh--;
            } else {
                break;
            }
        }
        w = nw;
        h = nh;
    }
    if (w < 1) {
        w = 1;
    }
    if (h < 1) {
        h = 1;
    }
    *out_w = (int)w;
    *out_h = (int)h;
    return 0;
}

bool image_source_to_dest(int source_index, int source_count, int dest_count,
                          int *dest_index)
{
    if (source_index < 0 || source_index >= source_count || source_count <= 0 ||
        dest_count <= 0 || dest_index == NULL) {
        return false;
    }
    long long num = (long long)source_index * dest_count;
    long long d = (num + source_count - 1) / source_count;
    if (d < 0 || d >= dest_count) {
        return false;
    }
    if (((long long)d * source_count) / dest_count != source_index) {
        return false;
    }
    *dest_index = (int)d;
    return true;
}

void image_store_row(const struct image_decoded *out, int src_width, int src_height,
                     int y, const uint32_t *row)
{
    if (out == NULL || out->pixels == NULL || row == NULL || src_width <= 0 ||
        src_height <= 0 || out->pixel_width <= 0 || out->pixel_height <= 0) {
        return;
    }
    int dy = 0;
    if (!image_source_to_dest(y, src_height, out->pixel_height, &dy)) {
        return;
    }
    uint32_t *dst = out->pixels + (size_t)dy * (size_t)out->pixel_width;
    for (int dx = 0; dx < out->pixel_width; dx++) {
        int sx = (int)(((long long)dx * src_width) / out->pixel_width);
        dst[dx] = row[sx];
    }
}
