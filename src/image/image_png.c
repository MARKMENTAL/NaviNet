#include "image/image_internal.h"

#include "platform/dmfm.h"
#include "spng.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static void *spng_dmfm_malloc(size_t size)
{
    return dmfm_malloc(size);
}

static void *spng_dmfm_realloc(void *ptr, size_t size)
{
    return dmfm_realloc(ptr, size);
}

static void *spng_dmfm_calloc(size_t count, size_t size)
{
    return dmfm_calloc(count, size);
}

static void spng_dmfm_free(void *ptr)
{
    dmfm_free(ptr);
}

static spng_ctx *png_open(const unsigned char *data, size_t len, int *err_out)
{
    if (err_out != NULL) {
        *err_out = SPNG_EINVAL;
    }
    if (data == NULL || len == 0 || len > (size_t)UINT32_MAX) {
        return NULL;
    }
    struct spng_alloc alloc = {
        .malloc_fn = spng_dmfm_malloc,
        .realloc_fn = spng_dmfm_realloc,
        .calloc_fn = spng_dmfm_calloc,
        .free_fn = spng_dmfm_free,
    };
    spng_ctx *ctx = spng_ctx_new2(&alloc, 0);
    if (ctx == NULL) {
        if (err_out != NULL) {
            *err_out = SPNG_EMEM;
        }
        return NULL;
    }
    int ret = spng_set_image_limits(ctx, IMAGE_MAX_DIMENSION, IMAGE_MAX_DIMENSION);
    if (ret == 0) {
        size_t chunk = len < 64 ? 64 : len;
        size_t cache = chunk > SIZE_MAX / 2 ? SIZE_MAX / 2 : chunk * 2;
        if (cache < chunk) {
            cache = chunk;
        }
        ret = spng_set_chunk_limits(ctx, chunk, cache);
    }
    if (ret == 0) {
        ret = spng_set_png_buffer(ctx, data, len);
    }
    if (ret != 0) {
        spng_ctx_free(ctx);
        if (err_out != NULL) {
            *err_out = ret;
        }
        return NULL;
    }
    return ctx;
}

static int png_parse_ihdr(spng_ctx *ctx, struct spng_ihdr *ihdr, char *err,
                          size_t errlen)
{
    int ret = spng_get_ihdr(ctx, ihdr);
    if (ret != 0) {
        image_codec_error(err, errlen, spng_strerror(ret));
        return -1;
    }
    if (ihdr->width == 0 || ihdr->height == 0 ||
        ihdr->width > IMAGE_MAX_DIMENSION || ihdr->height > IMAGE_MAX_DIMENSION) {
        image_codec_error(err, errlen, "image is too large");
        return -1;
    }
    return 0;
}

int image_codec_png_probe(const unsigned char *data, size_t len, int *width,
                          int *height, char *err, size_t errlen)
{
    int open_err = 0;
    spng_ctx *ctx = png_open(data, len, &open_err);
    if (ctx == NULL) {
        image_codec_error(err, errlen,
                          open_err == SPNG_EMEM ? "out of memory"
                                                : (open_err == SPNG_EINVAL
                                                       ? "invalid image data"
                                                       : spng_strerror(open_err)));
        return -1;
    }
    struct spng_ihdr ihdr;
    if (png_parse_ihdr(ctx, &ihdr, err, errlen) != 0) {
        spng_ctx_free(ctx);
        return -1;
    }
    if (width != NULL) {
        *width = (int)ihdr.width;
    }
    if (height != NULL) {
        *height = (int)ihdr.height;
    }
    spng_ctx_free(ctx);
    return 0;
}

int image_codec_png_decode(const unsigned char *data, size_t len,
                           const struct image_limits *limits,
                           struct image_decoded *out, char *err, size_t errlen)
{
    int open_err = 0;
    spng_ctx *ctx = png_open(data, len, &open_err);
    if (ctx == NULL) {
        image_codec_error(err, errlen,
                          open_err == SPNG_EMEM ? "out of memory"
                                                : (open_err == SPNG_EINVAL
                                                       ? "invalid image data"
                                                       : spng_strerror(open_err)));
        return -1;
    }
    struct spng_ihdr ihdr;
    if (png_parse_ihdr(ctx, &ihdr, err, errlen) != 0) {
        spng_ctx_free(ctx);
        return -1;
    }
    int nw = (int)ihdr.width;
    int nh = (int)ihdr.height;
    int dst_w = 0;
    int dst_h = 0;
    if (image_plan_size(nw, nh, limits->max_width, limits->max_height,
                        limits->max_pixels, &dst_w, &dst_h) != 0) {
        spng_ctx_free(ctx);
        image_codec_error(err, errlen, "image is too large");
        return -1;
    }
    if ((size_t)dst_w > SIZE_MAX / sizeof(uint32_t) / (size_t)dst_h) {
        spng_ctx_free(ctx);
        image_codec_error(err, errlen, "image is too large");
        return -1;
    }
    struct image_decoded result = { 0 };
    result.pixels = dmfm_malloc((size_t)dst_w * (size_t)dst_h * sizeof(uint32_t));
    result.pixel_width = dst_w;
    result.pixel_height = dst_h;
    result.natural_width = nw;
    result.natural_height = nh;
    unsigned char *rgba = dmfm_malloc((size_t)nw * 4);
    uint32_t *midrow = dmfm_malloc((size_t)nw * sizeof(uint32_t));
    if (result.pixels == NULL || rgba == NULL || midrow == NULL) {
        DMFM_FREE(midrow);
        DMFM_FREE(rgba);
        DMFM_FREE(result.pixels);
        spng_ctx_free(ctx);
        image_codec_error(err, errlen, "out of memory");
        return -1;
    }
    int ret = spng_decode_image(ctx, NULL, 0, SPNG_FMT_RGBA8,
                                SPNG_DECODE_PROGRESSIVE | SPNG_DECODE_TRNS);
    if (ret != 0) {
        DMFM_FREE(midrow);
        DMFM_FREE(rgba);
        DMFM_FREE(result.pixels);
        spng_ctx_free(ctx);
        image_codec_error(err, errlen, spng_strerror(ret));
        return -1;
    }
    static const int adam7_x_start[7] = { 0, 4, 0, 2, 0, 1, 0 };
    static const int adam7_x_step[7] = { 8, 8, 4, 4, 2, 2, 1 };
    int interlaced = ihdr.interlace_method != 0;
    int finished = 0;
    while (!finished) {
        struct spng_row_info ri;
        ret = spng_get_row_info(ctx, &ri);
        if (ret == SPNG_EOI) {
            break;
        }
        if (ret != 0) {
            DMFM_FREE(midrow);
            DMFM_FREE(rgba);
            DMFM_FREE(result.pixels);
            spng_ctx_free(ctx);
            image_codec_error(err, errlen, spng_strerror(ret));
            return -1;
        }
        int row_y = (int)ri.row_num;
        if (row_y < 0 || row_y >= nh || ri.pass < 0 || ri.pass > 6) {
            DMFM_FREE(midrow);
            DMFM_FREE(rgba);
            DMFM_FREE(result.pixels);
            spng_ctx_free(ctx);
            image_codec_error(err, errlen, "invalid PNG row order");
            return -1;
        }
        ret = spng_decode_scanline(ctx, rgba, (size_t)nw * 4);
        if (ret != 0 && ret != SPNG_EOI) {
            DMFM_FREE(midrow);
            DMFM_FREE(rgba);
            DMFM_FREE(result.pixels);
            spng_ctx_free(ctx);
            image_codec_error(err, errlen, spng_strerror(ret));
            return -1;
        }
        if (!interlaced) {
            int dy = 0;
            if (image_source_to_dest(row_y, nh, dst_h, &dy)) {
                for (int x = 0; x < nw; x++) {
                    const unsigned char *p = rgba + (size_t)x * 4;
                    midrow[x] = image_pack_rgba(p[0], p[1], p[2], p[3]);
                }
                image_store_row(&result, nw, nh, row_y, midrow);
            }
        } else {
            int dy = 0;
            if (image_source_to_dest(row_y, nh, dst_h, &dy)) {
                int pass = ri.pass;
                int start = adam7_x_start[pass];
                int step = adam7_x_step[pass];
                int width = nw > start ? (nw - start + step - 1) / step : 0;
                for (int k = 0; k < width; k++) {
                    int sx = start + k * step;
                    int dx = 0;
                    if (image_source_to_dest(sx, nw, dst_w, &dx)) {
                        const unsigned char *p = rgba + (size_t)k * 4;
                        result.pixels[(size_t)dy * (size_t)dst_w + (size_t)dx] =
                            image_pack_rgba(p[0], p[1], p[2], p[3]);
                    }
                }
            }
        }
        if (ret == SPNG_EOI) {
            finished = 1;
        }
    }
    DMFM_FREE(midrow);
    DMFM_FREE(rgba);
    spng_ctx_free(ctx);
    *out = result;
    return 0;
}
