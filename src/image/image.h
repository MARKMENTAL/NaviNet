#ifndef NAVINET_IMAGE_IMAGE_H
#define NAVINET_IMAGE_IMAGE_H

#include <stdbool.h>
#include <stdint.h>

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

#endif
