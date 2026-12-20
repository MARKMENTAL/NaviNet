#include "platform/dmfm.h"
#include "image/image.h"
#include "image/image_internal.h"
#include "doc/arena.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct image *image_create(void)
{
    return dmfm_calloc(1, sizeof(struct image));
}

struct image *image_create_in_arena(struct doc_arena *arena)
{
    struct image *img = doc_arena_calloc(arena, 1, sizeof(*img));
    if (img != NULL) {
        img->arena = arena;
    }
    return img;
}

void image_unload(struct image *img)
{
    if (img == NULL) {
        return;
    }
    if (img->frames != NULL) {
        for (int i = 0; i < img->nframes; i++) {
            DMFM_FREE(img->frames[i].pixels);
        }
        DMFM_FREE(img->frames);
    } else {
        DMFM_FREE(img->pixels);
    }
    img->pixels = NULL;
    img->frames = NULL;
    img->nframes = 0;
    img->current_frame = 0;
    img->loop_count = 1;
    img->loops_done = 0;
    img->next_frame_at = 0.0;
    img->animated = false;
    img->animation_done = false;
    img->loaded = false;
}

void image_free(struct image *img)
{
    if (img == NULL) {
        return;
    }
    image_unload(img);
    if (img->arena != NULL) {
        return;
    }
    DMFM_FREE(img->url);
    DMFM_FREE(img->alt);
    DMFM_FREE(img->fallback);
    DMFM_FREE(img);
}

size_t image_decoded_bytes(const struct image *img)
{
    if (img == NULL) {
        return 0;
    }
    int pw = image_pixel_width(img);
    int ph = image_pixel_height(img);
    if (pw <= 0 || ph <= 0) {
        return 0;
    }
    size_t frame_bytes = (size_t)pw * (size_t)ph * sizeof(uint32_t);
    int count = img->frames != NULL && img->nframes > 0 ? img->nframes : 1;
    return frame_bytes * (size_t)count;
}

bool image_animation_tick(struct image *img, double now)
{
    if (img == NULL || !img->animated || img->frames == NULL ||
        img->nframes < 2 || img->animation_done) {
        return false;
    }
    if (img->current_frame < 0 || img->current_frame >= img->nframes) {
        img->current_frame = 0;
        img->pixels = img->frames[0].pixels;
    }
    int delay = img->frames[img->current_frame].delay_ms;
    if (delay <= 0) {
        delay = 100;
    }
    if (img->next_frame_at <= 0.0) {
        img->next_frame_at = now + (double)delay / 1000.0;
        return false;
    }
    if (now < img->next_frame_at) {
        return false;
    }
    int next = img->current_frame + 1;
    if (next >= img->nframes) {
        if (img->loop_count == 0) {
            next = 0;
        } else {
            img->loops_done++;
            if (img->loops_done >= img->loop_count) {
                img->animation_done = true;
                img->next_frame_at = 0.0;
                return false;
            }
            next = 0;
        }
    }
    img->current_frame = next;
    img->pixels = img->frames[next].pixels;
    delay = img->frames[next].delay_ms;
    if (delay <= 0) {
        delay = 100;
    }
    img->next_frame_at = now + (double)delay / 1000.0;
    return true;
}

static void image_set_string(struct image *img, char **field, const char *value)
{
    char *copy;
    if (img->arena != NULL) {
        copy = value != NULL ? doc_arena_strdup(img->arena, value) : NULL;
    } else {
        copy = value != NULL ? dmfm_strdup(value) : NULL;
    }
    if (img->arena == NULL) {
        DMFM_FREE(*field);
    }
    *field = copy;
}

void image_set_url(struct image *img, const char *url)
{
    if (img == NULL) {
        return;
    }
    image_set_string(img, &img->url, url);
}

void image_set_alt(struct image *img, const char *alt)
{
    if (img == NULL) {
        return;
    }
    image_set_string(img, &img->alt, alt);
}

void image_set_fallback(struct image *img, const char *fallback)
{
    if (img == NULL) {
        return;
    }
    image_set_string(img, &img->fallback, fallback);
}

static int is_png(const unsigned char *data, size_t len)
{
    static const unsigned char sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    return len >= sizeof(sig) && memcmp(data, sig, sizeof(sig)) == 0;
}

static int is_jpeg(const unsigned char *data, size_t len)
{
    return len >= 2 && data[0] == 0xFF && data[1] == 0xD8;
}

static int is_gif(const unsigned char *data, size_t len)
{
    return len >= 6 && (memcmp(data, "GIF87a", 6) == 0 || memcmp(data, "GIF89a", 6) == 0);
}

static int is_bmp(const unsigned char *data, size_t len)
{
    return len >= 2 && data[0] == 'B' && data[1] == 'M';
}

int image_probe(const unsigned char *data, size_t len, int *width, int *height)
{
    if (data == NULL || len == 0 || len > (size_t)INT_MAX) {
        return -1;
    }
    int w = 0;
    int h = 0;
    int rc;
    if (is_png(data, len)) {
        rc = image_codec_png_probe(data, len, &w, &h, NULL, 0);
    } else if (is_jpeg(data, len)) {
        rc = image_codec_jpeg_probe(data, len, &w, &h, NULL, 0);
    } else if (is_gif(data, len)) {
        rc = image_codec_gif_probe(data, len, &w, &h, NULL, 0);
    } else if (is_bmp(data, len)) {
        rc = image_codec_bmp_probe(data, len, &w, &h, NULL, 0);
    } else {
        return -1;
    }
    if (rc != 0 || w <= 0 || h <= 0 || w > IMAGE_MAX_DIMENSION ||
        h > IMAGE_MAX_DIMENSION) {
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

static void image_decoded_free(struct image_decoded *decoded)
{
    if (decoded == NULL) {
        return;
    }
    if (decoded->frames != NULL) {
        for (int i = 0; i < decoded->nframes; i++) {
            DMFM_FREE(decoded->frames[i].pixels);
        }
        DMFM_FREE(decoded->frames);
    } else {
        DMFM_FREE(decoded->pixels);
    }
    dmfm_memset(decoded, 0, sizeof(*decoded));
}

int image_decode_with_limits(struct image *img, const unsigned char *data, size_t len,
                             int max_width, int max_height, size_t max_pixels,
                             char *err, size_t errlen)
{
    if (img == NULL || data == NULL || len == 0 || len > (size_t)INT_MAX) {
        image_codec_error(err, errlen, "invalid image data");
        if (img != NULL) {
            img->failed = true;
        }
        return -1;
    }
    struct image_limits limits;
    limits.max_width = max_width;
    limits.max_height = max_height;
    limits.max_pixels = max_pixels;
    struct image_decoded decoded;
    memset(&decoded, 0, sizeof(decoded));
    int rc;
    if (is_png(data, len)) {
        rc = image_codec_png_decode(data, len, &limits, &decoded, err, errlen);
    } else if (is_jpeg(data, len)) {
        rc = image_codec_jpeg_decode(data, len, &limits, &decoded, err, errlen);
    } else if (is_gif(data, len)) {
        rc = image_codec_gif_decode(data, len, &limits, &decoded, err, errlen);
    } else if (is_bmp(data, len)) {
        rc = image_codec_bmp_decode(data, len, &limits, &decoded, err, errlen);
    } else {
        image_codec_error(err, errlen, "unsupported image format");
        rc = -1;
    }
    bool valid = rc == 0 && decoded.pixel_width > 0 && decoded.pixel_height > 0 &&
                 decoded.natural_width > 0 && decoded.natural_height > 0 &&
                 decoded.natural_width <= IMAGE_MAX_DIMENSION &&
                 decoded.natural_height <= IMAGE_MAX_DIMENSION;
    if (valid && decoded.frames != NULL) {
        if (decoded.nframes < 2 || decoded.nframes > IMAGE_ANIM_MAX_FRAMES ||
            decoded.pixels != decoded.frames[0].pixels) {
            valid = false;
        } else {
            for (int i = 0; i < decoded.nframes; i++) {
                if (decoded.frames[i].pixels == NULL) {
                    valid = false;
                    break;
                }
            }
            if (valid &&
                (uint64_t)decoded.nframes *
                    (uint64_t)decoded.pixel_width *
                    (uint64_t)decoded.pixel_height * sizeof(uint32_t) >
                    IMAGE_ANIM_MAX_BYTES) {
                valid = false;
            }
        }
    } else if (valid && decoded.pixels == NULL) {
        valid = false;
    }
    if (!valid) {
        if (rc == 0) {
            image_decoded_free(&decoded);
            image_codec_error(err, errlen, "invalid image decode result");
        }
        img->failed = true;
        return -1;
    }
    if (max_pixels > 0 &&
        (uint64_t)decoded.pixel_width * (uint64_t)decoded.pixel_height > (uint64_t)max_pixels) {
        image_decoded_free(&decoded);
        image_codec_error(err, errlen, "image is too large");
        img->failed = true;
        return -1;
    }
    if ((max_width > 0 && decoded.pixel_width > max_width) ||
        (max_height > 0 && decoded.pixel_height > max_height)) {
        image_decoded_free(&decoded);
        image_codec_error(err, errlen, "image is too large");
        img->failed = true;
        return -1;
    }
    image_unload(img);
    img->pixel_width = decoded.pixel_width;
    img->pixel_height = decoded.pixel_height;
    img->src_width = decoded.natural_width;
    img->src_height = decoded.natural_height;
    if (decoded.frames != NULL) {
        img->frames = decoded.frames;
        img->nframes = decoded.nframes;
        img->current_frame = 0;
        img->pixels = img->frames[0].pixels;
        img->loop_count = decoded.loop_count;
        img->loops_done = 0;
        img->next_frame_at = 0.0;
        img->animated = true;
        img->animation_done = false;
    } else {
        img->pixels = decoded.pixels;
        img->loop_count = 1;
        img->animated = false;
    }
    img->loaded = true;
    img->failed = false;
    return 0;
}

int image_decode(struct image *img, const unsigned char *data, size_t len,
                 char *err, size_t errlen)
{
    return image_decode_with_limits(img, data, len, IMAGE_MAX_DIMENSION,
                                    IMAGE_MAX_DIMENSION, IMAGE_MAX_PIXELS, err, errlen);
}

int image_decode_inline(struct image *img, const unsigned char *data, size_t len,
                        char *err, size_t errlen)
{
    return image_decode_with_limits(img, data, len, IMAGE_INLINE_MAX_WIDTH,
                                    IMAGE_INLINE_MAX_HEIGHT,
                                    (size_t)IMAGE_INLINE_MAX_WIDTH *
                                        (size_t)IMAGE_INLINE_MAX_HEIGHT,
                                    err, errlen);
}
