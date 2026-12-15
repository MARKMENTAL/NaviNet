#ifndef NAVINET_IMAGE_IMAGE_H
#define NAVINET_IMAGE_IMAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define IMAGE_MAX_PIXELS 1500000u
#define IMAGE_MAX_DIMENSION 4096

/*
 * An image referenced by the document. The parser/loader (M4b) fills in the
 * decoded pixel buffer and natural dimensions; 4a provides the structure and
 * layout/draw plumbing.
 *
 * pixels are 0xAARRGGBB (top-down), src_width/src_height are the decoded
 * natural size, attr_width/attr_height come from the HTML width/height
 * attributes (0 when absent).
 */
struct image {
    char *url;
    char *alt;
    char *fallback; /* "[alt]" / "[image]" text used when the image is unavailable */
    int src_width;
    int src_height;
    int attr_width;
    int attr_height;
    int hspace;
    int vspace;
    char align; /* 0 = inline, 'L' = float left, 'R' = float right */
    bool border;
    uint32_t *pixels;
    bool loaded;
    bool failed;
};

struct image *image_create(void);
void image_free(struct image *img);
void image_set_url(struct image *img, const char *url);
void image_set_alt(struct image *img, const char *alt);
void image_set_fallback(struct image *img, const char *fallback);

/* Probe/decode PNG, GIF (first frame), JPEG or BMP from memory. Probe checks
 * dimension and pixel-count limits; decode converts to 0xAARRGGBB pixels and
 * updates src_width/src_height/loaded/failed. Both return 0 on success. */
int image_probe(const unsigned char *data, size_t len, int *width, int *height);
int image_decode(struct image *img, const unsigned char *data, size_t len,
                 char *err, size_t errlen);

#endif
