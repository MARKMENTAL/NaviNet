#ifndef NAVINET_IMAGE_IMAGE_INTERNAL_H
#define NAVINET_IMAGE_IMAGE_INTERNAL_H

#include "image/image.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Internal streaming codec contract. A codec receives the natural image
 * dimensions and the caller's decode-target limits, streams decoded rows,
 * and returns a bounded 0xAARRGGBB buffer. Natural dimensions are never
 * replaced by the smaller decoded buffer dimensions.
 */
struct image_limits {
    int max_width;
    int max_height;
    size_t max_pixels;
};

struct image_decoded {
    uint32_t *pixels;
    int pixel_width;
    int pixel_height;
    int natural_width;
    int natural_height;
    /* Optional animated frames. When non-NULL, frames[0].pixels aliases
     * pixels and ownership is through frames/nframes. */
    struct image_frame *frames;
    int nframes;
    int loop_count;
};

void image_codec_error(char *err, size_t errlen, const char *message);
uint32_t image_pack_rgba(unsigned r, unsigned g, unsigned b, unsigned a);

/* Computes decoded dimensions fitting max_width/max_height/max_pixels while
 * preserving natural aspect ratio. Returns 0 on success. */
int image_plan_size(int natural_w, int natural_h, int max_w, int max_h,
                    size_t max_pixels, int *out_w, int *out_h);

/* Maps a source row/column to the single destination index sampled by the
 * nearest-neighbour top-left mapping. Returns true if this source coordinate
 * is sampled. The same mapping is used by every codec and renderer path. */
bool image_source_to_dest(int source_index, int source_count, int dest_count,
                          int *dest_index);

/* Converts a source RGB/RGBA row into the bounded destination buffer. */
void image_store_row(const struct image_decoded *out, int src_width, int src_height,
                     int y, const uint32_t *row);

int image_codec_jpeg_probe(const unsigned char *data, size_t len, int *width,
                           int *height, char *err, size_t errlen);
int image_codec_jpeg_decode(const unsigned char *data, size_t len,
                            const struct image_limits *limits,
                            struct image_decoded *out, char *err, size_t errlen);
int image_codec_png_probe(const unsigned char *data, size_t len, int *width,
                          int *height, char *err, size_t errlen);
int image_codec_png_decode(const unsigned char *data, size_t len,
                           const struct image_limits *limits,
                           struct image_decoded *out, char *err, size_t errlen);
int image_codec_gif_probe(const unsigned char *data, size_t len, int *width,
                          int *height, char *err, size_t errlen);
int image_codec_gif_decode(const unsigned char *data, size_t len,
                           const struct image_limits *limits,
                           struct image_decoded *out, char *err, size_t errlen);
int image_codec_bmp_probe(const unsigned char *data, size_t len, int *width,
                          int *height, char *err, size_t errlen);
int image_codec_bmp_decode(const unsigned char *data, size_t len,
                           const struct image_limits *limits,
                           struct image_decoded *out, char *err, size_t errlen);

#endif
