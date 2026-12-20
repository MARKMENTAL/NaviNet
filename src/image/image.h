#ifndef NAVINET_IMAGE_IMAGE_H
#define NAVINET_IMAGE_IMAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Natural dimensions are capped so decompression bombs stay bounded; decoded
 * pixel buffers are additionally capped by the caller's decode target. */
#define IMAGE_MAX_DIMENSION 4096
#define IMAGE_MAX_PIXELS 1500000u
#define IMAGE_INLINE_MAX_WIDTH 640
#define IMAGE_INLINE_MAX_HEIGHT 480
#define IMAGE_ANIM_MAX_FRAMES 64
#define IMAGE_ANIM_MAX_BYTES (8u * 1024u * 1024u)

/*
 * An image referenced by the document. src_width/src_height are the natural
 * dimensions used by layout, aspect-ratio calculations and the image viewer;
 * pixel_width/pixel_height describe the decoded 0xAARRGGBB pixel buffer,
 * which may be downsampled to the inline or viewer target. A zero pixel size
 * on a manually constructed image means "same as natural" (legacy tests).
 * attr_width/attr_height come from the HTML width/height attributes.
 */
struct doc_arena;

struct image_frame {
    uint32_t *pixels;
    int delay_ms;
};

struct image {
    char *url;
    char *alt;
    char *fallback; /* "[alt]" / "[image]" text used when the image is unavailable */
    int src_width;
    int src_height;
    int pixel_width;
    int pixel_height;
    int attr_width;
    int attr_height;
    int hspace;
    int vspace;
    char align; /* 0 = inline, 'L' = float left, 'R' = float right */
    bool border;
    uint32_t *pixels; /* current frame alias for existing render/layout paths */
    struct image_frame *frames; /* non-NULL for decoded animated images */
    int nframes;
    int current_frame;
    int loop_count; /* 0 = infinite, >0 = total plays */
    int loops_done;
    double next_frame_at;
    bool animated;
    bool animation_done;
    bool loaded;
    bool failed;
    struct doc_arena *arena;
};

struct image *image_create(void);
struct image *image_create_in_arena(struct doc_arena *arena);
void image_free(struct image *img);
void image_set_url(struct image *img, const char *url);
void image_set_alt(struct image *img, const char *alt);
void image_set_fallback(struct image *img, const char *fallback);

/* Probe/decode PNG, GIF (including bounded animation), JPEG or BMP from
 * memory. Probe checks natural dimensions; decode streams rows into a bounded
 * target buffer and preserves natural dimensions on the image. Both return 0
 * on success. */
int image_probe(const unsigned char *data, size_t len, int *width, int *height);
int image_decode(struct image *img, const unsigned char *data, size_t len,
                 char *err, size_t errlen);
int image_decode_with_limits(struct image *img, const unsigned char *data, size_t len,
                             int max_width, int max_height, size_t max_pixels,
                             char *err, size_t errlen);
int image_decode_inline(struct image *img, const unsigned char *data, size_t len,
                        char *err, size_t errlen);

/* Returns the decoded pixel-buffer bytes held by the image (all frames for
 * animated images). */
size_t image_decoded_bytes(const struct image *img);

/* Advances an animated image when its current frame deadline has elapsed.
 * Returns true when the visible frame changed. */
bool image_animation_tick(struct image *img, double now);

/* Releases decoded pixel/frame buffers while keeping image metadata. */
void image_unload(struct image *img);

/* Returns the decoded dimensions the codec will target for the given limits. */
int image_plan_size(int natural_w, int natural_h, int max_width, int max_height,
                    size_t max_pixels, int *out_w, int *out_h);

static inline int image_pixel_width(const struct image *img)
{
    return img != NULL ? (img->pixel_width > 0 ? img->pixel_width : img->src_width) : 0;
}

static inline int image_pixel_height(const struct image *img)
{
    return img != NULL ? (img->pixel_height > 0 ? img->pixel_height : img->src_height) : 0;
}

#endif
