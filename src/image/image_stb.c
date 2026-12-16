#include "platform/dmfm.h"
#include "image/image.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define STBI_NO_STDIO
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_MAX_DIMENSIONS 4096
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wtype-limits"
#include "stb_image.h"
#pragma GCC diagnostic pop

static void set_err(char *err, size_t errlen, const char *msg)
{
    if (err != NULL && errlen > 0) {
        snprintf(err, errlen, "%s", msg != NULL ? msg : "image decode error");
    }
}

static int check_limits(int w, int h)
{
    if (w <= 0 || h <= 0 || w > IMAGE_MAX_DIMENSION || h > IMAGE_MAX_DIMENSION) {
        return -1;
    }
    if ((uint64_t)w * (uint64_t)h > IMAGE_MAX_PIXELS) {
        return -1;
    }
    return 0;
}

int image_probe(const unsigned char *data, size_t len, int *width, int *height)
{
    if (data == NULL || len == 0 || len > INT_MAX) {
        return -1;
    }
    int w = 0;
    int h = 0;
    int comp = 0;
    if (!stbi_info_from_memory(data, (int)len, &w, &h, &comp)) {
        return -1;
    }
    if (check_limits(w, h) != 0) {
        return -1;
    }
    if (width != NULL) {
        *width = w;
    }
    if (height != NULL) {
        *height = h;
    }
    return 0;
}

int image_decode(struct image *img, const unsigned char *data, size_t len,
                 char *err, size_t errlen)
{
    if (img == NULL || data == NULL || len == 0 || len > INT_MAX) {
        set_err(err, errlen, "invalid image data");
        return -1;
    }
    int w = 0;
    int h = 0;
    int comp = 0;
    if (!stbi_info_from_memory(data, (int)len, &w, &h, &comp)) {
        set_err(err, errlen, stbi_failure_reason());
        img->failed = true;
        return -1;
    }
    if (check_limits(w, h) != 0) {
        set_err(err, errlen, "image is too large");
        img->failed = true;
        return -1;
    }
    unsigned char *rgba = stbi_load_from_memory(data, (int)len, &w, &h, &comp, 4);
    if (rgba == NULL) {
        set_err(err, errlen, stbi_failure_reason());
        img->failed = true;
        return -1;
    }
    if (check_limits(w, h) != 0) {
        stbi_image_free(rgba);
        set_err(err, errlen, "image is too large");
        img->failed = true;
        return -1;
    }
    size_t count = (size_t)w * (size_t)h;
    uint32_t *pixels = dmfm_malloc(count * sizeof(uint32_t));
    if (pixels == NULL) {
        stbi_image_free(rgba);
        set_err(err, errlen, "out of memory");
        img->failed = true;
        return -1;
    }
    for (size_t i = 0; i < count; i++) {
        unsigned r = rgba[i * 4 + 0];
        unsigned g = rgba[i * 4 + 1];
        unsigned b = rgba[i * 4 + 2];
        unsigned a = rgba[i * 4 + 3];
        pixels[i] = (a << 24) | (r << 16) | (g << 8) | b;
    }
    stbi_image_free(rgba);
    DMFM_FREE(img->pixels);
    img->pixels = pixels;
    img->src_width = w;
    img->src_height = h;
    img->loaded = true;
    img->failed = false;
    return 0;
}
