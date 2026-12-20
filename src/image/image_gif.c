#include "image/image_internal.h"

#include "platform/dmfm.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct gif_lzw {
    uint16_t prefix[4096];
    uint8_t suffix[4096];
    uint8_t first[4096];
    uint8_t stack[4096];
};

struct gif_bits {
    const unsigned char *data;
    size_t len;
    size_t pos;
    unsigned block_left;
    uint32_t buf;
    int nbits;
};

struct gif_frame_ctx {
    uint32_t *canvas;
    uint16_t *indices;
    uint32_t palette[256];
    int palette_n;
    int dst_w;
    int dst_h;
    int natural_w;
    int natural_h;
    int frame_w;
    int frame_h;
    int left;
    int top;
    int interlaced;
    int transparent;
    int row_idx;
    int row_x;
    size_t got;
    size_t total;
    bool done;
};

static uint16_t gif_u16(const unsigned char *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static int gif_header(const unsigned char *data, size_t len, int *width, int *height,
                      unsigned char *packed, unsigned char *bg_index,
                      char *err, size_t errlen)
{
    if (data == NULL || len < 13) {
        image_codec_error(err, errlen, "invalid image data");
        return -1;
    }
    if (memcmp(data, "GIF87a", 6) != 0 && memcmp(data, "GIF89a", 6) != 0) {
        image_codec_error(err, errlen, "not a GIF image");
        return -1;
    }
    int w = (int)gif_u16(data + 6);
    int h = (int)gif_u16(data + 8);
    if (w <= 0 || h <= 0 || w > IMAGE_MAX_DIMENSION || h > IMAGE_MAX_DIMENSION) {
        image_codec_error(err, errlen, "image is too large");
        return -1;
    }
    if (width != NULL) {
        *width = w;
    }
    if (height != NULL) {
        *height = h;
    }
    if (packed != NULL) {
        *packed = data[10];
    }
    if (bg_index != NULL) {
        *bg_index = data[11];
    }
    return 0;
}

int image_codec_gif_probe(const unsigned char *data, size_t len, int *width,
                          int *height, char *err, size_t errlen)
{
    return gif_header(data, len, width, height, NULL, NULL, err, errlen);
}

static int gif_frame_y(int row, int frame_h, int interlaced)
{
    if (!interlaced) {
        return row >= 0 && row < frame_h ? row : -1;
    }
    static const int starts[4] = { 0, 4, 2, 1 };
    static const int steps[4] = { 8, 8, 4, 2 };
    for (int pass = 0; pass < 4; pass++) {
        int count = 0;
        if (frame_h > starts[pass]) {
            count = (frame_h - starts[pass] + steps[pass] - 1) / steps[pass];
        }
        if (row < count) {
            return starts[pass] + row * steps[pass];
        }
        row -= count;
    }
    return -1;
}

static int gif_bits_byte(struct gif_bits *b)
{
    while (b->block_left == 0) {
        if (b->pos >= b->len) {
            return -1;
        }
        unsigned n = b->data[b->pos++];
        if (n == 0) {
            return -2;
        }
        b->block_left = n;
    }
    if (b->pos >= b->len) {
        return -1;
    }
    b->block_left--;
    return b->data[b->pos++];
}

static int gif_read_code(struct gif_bits *b, int bits, int *code)
{
    while (b->nbits < bits) {
        int c = gif_bits_byte(b);
        if (c < 0) {
            return c;
        }
        b->buf |= (uint32_t)c << b->nbits;
        b->nbits += 8;
    }
    *code = (int)(b->buf & ((1u << bits) - 1u));
    b->buf >>= bits;
    b->nbits -= bits;
    return 0;
}

static int gif_composite_row(struct gif_frame_ctx *fc, int canvas_y)
{
    int dy = 0;
    if (!image_source_to_dest(canvas_y, fc->natural_h, fc->dst_h, &dy)) {
        return 0;
    }
    uint32_t *dst = fc->canvas + (size_t)dy * (size_t)fc->dst_w;
    for (int dx = 0; dx < fc->dst_w; dx++) {
        int sx = (int)(((long long)dx * fc->natural_w) / fc->dst_w);
        uint16_t idx = fc->indices[sx];
        if (idx != 0xFFFFu) {
            dst[dx] = fc->palette[idx];
        }
    }
    return 0;
}

static int gif_put_pixel(struct gif_frame_ctx *fc, unsigned index)
{
    if (fc->done) {
        return 0;
    }
    if (fc->row_x == 0) {
        for (int i = 0; i < fc->natural_w; i++) {
            fc->indices[i] = 0xFFFFu;
        }
    }
    if (fc->row_x < 0 || fc->row_x >= fc->frame_w) {
        return -1;
    }
    if ((int)index != fc->transparent) {
        if ((int)index >= fc->palette_n) {
            return -1;
        }
        fc->indices[fc->left + fc->row_x] = (uint16_t)index;
    }
    fc->row_x++;
    fc->got++;
    if (fc->row_x >= fc->frame_w) {
        int fy = gif_frame_y(fc->row_idx, fc->frame_h, fc->interlaced);
        if (fy < 0) {
            return -1;
        }
        if (gif_composite_row(fc, fc->top + fy) != 0) {
            return -1;
        }
        fc->row_x = 0;
        fc->row_idx++;
        if (fc->row_idx >= fc->frame_h) {
            fc->done = true;
        }
    }
    return 0;
}

static int gif_lzw_decode(struct gif_bits *bits, int min_code, struct gif_lzw *lz,
                          struct gif_frame_ctx *fc, char *err, size_t errlen)
{
    if (min_code < 2 || min_code > 8) {
        image_codec_error(err, errlen, "invalid GIF LZW code size");
        return -1;
    }
    int clear = 1 << min_code;
    int eoi = clear + 1;
    int next = clear + 2;
    int code_size = min_code + 1;
    int old = -1;
    bool started = false;
    for (int i = 0; i < clear; i++) {
        lz->prefix[i] = 0;
        lz->suffix[i] = (uint8_t)i;
        lz->first[i] = (uint8_t)i;
    }
    while (!fc->done) {
        int code = 0;
        int rc = gif_read_code(bits, code_size, &code);
        if (rc < 0) {
            image_codec_error(err, errlen, "truncated GIF LZW data");
            return -1;
        }
        if (!started && code != clear) {
            image_codec_error(err, errlen, "GIF LZW missing clear code");
            return -1;
        }
        if (code == clear) {
            started = true;
            next = clear + 2;
            code_size = min_code + 1;
            old = -1;
            continue;
        }
        if (code == eoi) {
            image_codec_error(err, errlen, "truncated GIF image data");
            return -1;
        }
        int sp = 0;
        if (old < 0) {
            if (code >= clear) {
                image_codec_error(err, errlen, "invalid GIF LZW code");
                return -1;
            }
            lz->stack[sp++] = (uint8_t)code;
        } else if (code < clear) {
            lz->stack[sp++] = (uint8_t)code;
        } else if (code < next) {
            int cur = code;
            while (cur >= clear) {
                if (sp >= 4096) {
                    image_codec_error(err, errlen, "invalid GIF LZW chain");
                    return -1;
                }
                lz->stack[sp++] = lz->suffix[cur];
                cur = lz->prefix[cur];
            }
            lz->stack[sp++] = (uint8_t)cur;
        } else if (code == next && next < 4096) {
            if (old < 0) {
                image_codec_error(err, errlen, "invalid GIF LZW code");
                return -1;
            }
            lz->stack[sp++] = lz->first[old];
            int cur = old;
            while (cur >= clear) {
                if (sp >= 4096) {
                    image_codec_error(err, errlen, "invalid GIF LZW chain");
                    return -1;
                }
                lz->stack[sp++] = lz->suffix[cur];
                cur = lz->prefix[cur];
            }
            lz->stack[sp++] = (uint8_t)cur;
        } else {
            image_codec_error(err, errlen, "invalid GIF LZW code");
            return -1;
        }
        if (old >= 0 && next < 4096) {
            lz->prefix[next] = (uint16_t)old;
            lz->suffix[next] = lz->stack[sp - 1];
            lz->first[next] = lz->stack[sp - 1];
            next++;
            if (next == (1 << code_size) && code_size < 12) {
                code_size++;
            }
        }
        old = code;
        for (int i = sp - 1; i >= 0; i--) {
            if (gif_put_pixel(fc, lz->stack[i]) != 0) {
                image_codec_error(err, errlen, "invalid GIF color index");
                return -1;
            }
            if (fc->done) {
                return 0;
            }
        }
    }
    return 0;
}

static int gif_skip_rest_blocks(const unsigned char *data, size_t len, size_t *pos,
                                unsigned block_left, char *err, size_t errlen)
{
    if (block_left > 0) {
        if ((size_t)block_left > len - *pos) {
            image_codec_error(err, errlen, "truncated GIF LZW data");
            return -1;
        }
        *pos += block_left;
    }
    for (;;) {
        if (*pos >= len) {
            image_codec_error(err, errlen, "truncated GIF LZW data");
            return -1;
        }
        unsigned n = data[(*pos)++];
        if (n == 0) {
            return 0;
        }
        if ((size_t)n > len - *pos) {
            image_codec_error(err, errlen, "truncated GIF LZW data");
            return -1;
        }
        *pos += n;
    }
}

static int gif_skip_subblocks(const unsigned char *data, size_t len, size_t *pos,
                              char *err, size_t errlen)
{
    for (;;) {
        if (*pos >= len) {
            image_codec_error(err, errlen, "truncated GIF extension");
            return -1;
        }
        unsigned n = data[(*pos)++];
        if (n == 0) {
            return 0;
        }
        if ((size_t)n > len - *pos) {
            image_codec_error(err, errlen, "truncated GIF extension");
            return -1;
        }
        *pos += n;
    }
}

static void gif_clear_rect(uint32_t *canvas, int dst_w, int dst_h, int natural_w,
                           int natural_h, int left, int top, int frame_w,
                           int frame_h, uint32_t bg_pixel)
{
    for (int sy = top; sy < top + frame_h; sy++) {
        int dy = 0;
        if (!image_source_to_dest(sy, natural_h, dst_h, &dy)) {
            continue;
        }
        uint32_t *dst = canvas + (size_t)dy * (size_t)dst_w;
        for (int dx = 0; dx < dst_w; dx++) {
            int sx = (int)(((long long)dx * natural_w) / dst_w);
            if (sx >= left && sx < left + frame_w) {
                dst[dx] = bg_pixel;
            }
        }
    }
}

static void gif_free_frames(struct image_frame *frames, int nframes)
{
    if (frames == NULL) {
        return;
    }
    for (int i = 0; i < nframes; i++) {
        DMFM_FREE(frames[i].pixels);
    }
    DMFM_FREE(frames);
}

int image_codec_gif_decode(const unsigned char *data, size_t len,
                           const struct image_limits *limits,
                           struct image_decoded *out, char *err, size_t errlen)
{
    int nw = 0;
    int nh = 0;
    unsigned char packed = 0;
    unsigned char bg_index = 0;
    if (gif_header(data, len, &nw, &nh, &packed, &bg_index, err, errlen) != 0) {
        return -1;
    }
    bool global_flag = (packed & 0x80u) != 0;
    int global_n = global_flag ? (2 << (packed & 7u)) : 0;
    uint8_t global_pal[256][3];
    memset(global_pal, 0, sizeof(global_pal));
    size_t pos = 13;
    if (global_flag) {
        if ((size_t)global_n * 3u > len - pos) {
            image_codec_error(err, errlen, "truncated GIF color table");
            return -1;
        }
        for (int i = 0; i < global_n; i++) {
            global_pal[i][0] = data[pos + (size_t)i * 3u + 0];
            global_pal[i][1] = data[pos + (size_t)i * 3u + 1];
            global_pal[i][2] = data[pos + (size_t)i * 3u + 2];
        }
        pos += (size_t)global_n * 3u;
    }
    int dst_w = 0;
    int dst_h = 0;
    if (image_plan_size(nw, nh, limits->max_width, limits->max_height,
                        limits->max_pixels, &dst_w, &dst_h) != 0) {
        image_codec_error(err, errlen, "image is too large");
        return -1;
    }
    if ((size_t)dst_w > SIZE_MAX / sizeof(uint32_t) / (size_t)dst_h ||
        (size_t)nw > SIZE_MAX / sizeof(uint32_t)) {
        image_codec_error(err, errlen, "image is too large");
        return -1;
    }
    size_t frame_bytes = (size_t)dst_w * (size_t)dst_h * sizeof(uint32_t);
    uint32_t *canvas = dmfm_calloc((size_t)dst_w * (size_t)dst_h, sizeof(uint32_t));
    uint16_t *indices = dmfm_malloc((size_t)nw * sizeof(uint16_t));
    struct gif_lzw *lz = dmfm_calloc(1, sizeof(*lz));
    struct image_frame *frames =
        dmfm_calloc(IMAGE_ANIM_MAX_FRAMES, sizeof(*frames));
    uint32_t *saved = NULL;
    if (canvas == NULL || indices == NULL || lz == NULL || frames == NULL) {
        DMFM_FREE(saved);
        gif_free_frames(frames, IMAGE_ANIM_MAX_FRAMES);
        DMFM_FREE(lz);
        DMFM_FREE(indices);
        DMFM_FREE(canvas);
        image_codec_error(err, errlen, "out of memory");
        return -1;
    }
    int loop_count = 1;
    int gce_delay_cs = 0;
    int gce_disposal = 0;
    int gce_transparent = -1;
    int nframes = 0;
    uint32_t bg_pixel = 0;
    bool bg_initialized = false;
    for (;;) {
        if (pos >= len) {
            if (nframes > 0) {
                break;
            }
            image_codec_error(err, errlen, "truncated GIF (no image frame)");
            goto fail;
        }
        unsigned tag = data[pos++];
        if (tag == 0x3B) {
            break;
        }
        if (tag == 0x21) {
            if (pos >= len) {
                image_codec_error(err, errlen, "truncated GIF extension");
                goto fail;
            }
            unsigned label = data[pos++];
            if (label == 0xF9) {
                if (pos >= len) {
                    image_codec_error(err, errlen, "truncated GIF extension");
                    goto fail;
                }
                unsigned sz = data[pos++];
                if ((size_t)sz > len - pos) {
                    image_codec_error(err, errlen, "truncated GIF extension");
                    goto fail;
                }
                if (sz >= 4) {
                    unsigned flags = data[pos];
                    gce_delay_cs = (int)gif_u16(data + pos + 1);
                    gce_disposal = (int)((flags >> 2) & 7u);
                    int tidx = (int)data[pos + 3];
                    gce_transparent = (flags & 1u) ? tidx : -1;
                }
                pos += sz;
                if (gif_skip_subblocks(data, len, &pos, err, errlen) != 0) {
                    goto fail;
                }
                continue;
            }
            if (label == 0xFF) {
                if (pos >= len) {
                    image_codec_error(err, errlen, "truncated GIF extension");
                    goto fail;
                }
                unsigned sz = data[pos++];
                if ((size_t)sz > len - pos) {
                    image_codec_error(err, errlen, "truncated GIF extension");
                    goto fail;
                }
                bool netscape = sz >= 11 && memcmp(data + pos, "NETSCAPE2.0", 11) == 0;
                pos += sz;
                if (netscape) {
                    if (pos >= len) {
                        image_codec_error(err, errlen, "truncated GIF extension");
                        goto fail;
                    }
                    unsigned n = data[pos++];
                    if ((size_t)n > len - pos) {
                        image_codec_error(err, errlen, "truncated GIF extension");
                        goto fail;
                    }
                    if (n >= 3 && data[pos] == 1) {
                        unsigned loops = gif_u16(data + pos + 1);
                        if (loops == 0) {
                            loop_count = 0;
                        } else if (loops >= 0xFFFFu) {
                            loop_count = 65536;
                        } else {
                            loop_count = (int)loops + 1;
                        }
                    }
                    pos += n;
                    if (gif_skip_subblocks(data, len, &pos, err, errlen) != 0) {
                        goto fail;
                    }
                } else if (gif_skip_subblocks(data, len, &pos, err, errlen) != 0) {
                    goto fail;
                }
                continue;
            }
            if (gif_skip_subblocks(data, len, &pos, err, errlen) != 0) {
                goto fail;
            }
            continue;
        }
        if (tag != 0x2C) {
            image_codec_error(err, errlen, "invalid GIF block");
            goto fail;
        }
        if (nframes >= IMAGE_ANIM_MAX_FRAMES ||
            (nframes > 0 &&
             (size_t)(nframes + 1) > IMAGE_ANIM_MAX_BYTES / frame_bytes)) {
            break;
        }
        if (len - pos < 9) {
            image_codec_error(err, errlen, "truncated GIF image descriptor");
            goto fail;
        }
        int left = (int)gif_u16(data + pos);
        int top = (int)gif_u16(data + pos + 2);
        int fw = (int)gif_u16(data + pos + 4);
        int fh = (int)gif_u16(data + pos + 6);
        unsigned lflags = data[pos + 8];
        pos += 9;
        if (fw <= 0 || fh <= 0 || (long long)left + fw > nw ||
            (long long)top + fh > nh) {
            image_codec_error(err, errlen, "bad GIF image descriptor");
            goto fail;
        }
        uint8_t palette[256][3];
        int palette_n = 0;
        if (global_flag) {
            memcpy(palette, global_pal, sizeof(palette));
            palette_n = global_n;
        }
        if (lflags & 0x80u) {
            int ln = 2 << (lflags & 7u);
            if ((size_t)ln * 3u > len - pos) {
                image_codec_error(err, errlen, "truncated GIF local color table");
                goto fail;
            }
            for (int i = 0; i < ln; i++) {
                palette[i][0] = data[pos + (size_t)i * 3u + 0];
                palette[i][1] = data[pos + (size_t)i * 3u + 1];
                palette[i][2] = data[pos + (size_t)i * 3u + 2];
            }
            pos += (size_t)ln * 3u;
            palette_n = ln;
        }
        if (palette_n <= 0) {
            image_codec_error(err, errlen, "GIF image has no color table");
            goto fail;
        }
        if (pos >= len) {
            image_codec_error(err, errlen, "truncated GIF LZW data");
            goto fail;
        }
        if (!bg_initialized) {
            if (global_flag && (int)bg_index < global_n && gce_transparent < 0) {
                bg_pixel = image_pack_rgba(global_pal[bg_index][0],
                                           global_pal[bg_index][1],
                                           global_pal[bg_index][2], 255);
            } else {
                bg_pixel = 0;
            }
            if (bg_pixel != 0) {
                size_t count = (size_t)dst_w * (size_t)dst_h;
                for (size_t i = 0; i < count; i++) {
                    canvas[i] = bg_pixel;
                }
            }
            bg_initialized = true;
        }
        if (gce_disposal == 3) {
            if (saved == NULL) {
                saved = dmfm_malloc(frame_bytes);
                if (saved == NULL) {
                    image_codec_error(err, errlen, "out of memory");
                    goto fail;
                }
            }
            memcpy(saved, canvas, frame_bytes);
        }
        int min_code = data[pos++];
        struct gif_frame_ctx fc;
        memset(&fc, 0, sizeof(fc));
        fc.canvas = canvas;
        fc.indices = indices;
        fc.palette_n = palette_n;
        for (int i = 0; i < palette_n; i++) {
            fc.palette[i] = image_pack_rgba(palette[i][0], palette[i][1],
                                            palette[i][2], 255);
        }
        fc.dst_w = dst_w;
        fc.dst_h = dst_h;
        fc.natural_w = nw;
        fc.natural_h = nh;
        fc.frame_w = fw;
        fc.frame_h = fh;
        fc.left = left;
        fc.top = top;
        fc.interlaced = (lflags & 0x40u) != 0;
        fc.transparent = gce_transparent;
        fc.total = (size_t)fw * (size_t)fh;
        struct gif_bits bits;
        memset(&bits, 0, sizeof(bits));
        bits.data = data;
        bits.len = len;
        bits.pos = pos;
        int rc = gif_lzw_decode(&bits, min_code, lz, &fc, err, errlen);
        if (rc != 0 || !fc.done) {
            if (rc == 0) {
                image_codec_error(err, errlen, "truncated GIF image data");
            }
            goto fail;
        }
        if (gif_skip_rest_blocks(data, len, &bits.pos, bits.block_left,
                                 err, errlen) != 0) {
            goto fail;
        }
        pos = bits.pos;
        uint32_t *frame_pixels = dmfm_malloc(frame_bytes);
        if (frame_pixels == NULL) {
            image_codec_error(err, errlen, "out of memory");
            goto fail;
        }
        memcpy(frame_pixels, canvas, frame_bytes);
        int delay_ms = gce_delay_cs == 0 ? 100 : gce_delay_cs * 10;
        if (delay_ms < 20) {
            delay_ms = 20;
        }
        frames[nframes].pixels = frame_pixels;
        frames[nframes].delay_ms = delay_ms;
        nframes++;
        if (gce_disposal == 2) {
            gif_clear_rect(canvas, dst_w, dst_h, nw, nh, left, top, fw, fh,
                           bg_pixel);
        } else if (gce_disposal == 3 && saved != NULL) {
            memcpy(canvas, saved, frame_bytes);
        }
        gce_delay_cs = 0;
        gce_disposal = 0;
        gce_transparent = -1;
    }
    if (nframes <= 0) {
        image_codec_error(err, errlen, "GIF contains no image frame");
        goto fail;
    }
    if (nframes == 1) {
        out->pixels = frames[0].pixels;
        frames[0].pixels = NULL;
        DMFM_FREE(frames);
        out->frames = NULL;
        out->nframes = 0;
        out->loop_count = 1;
    } else {
        out->frames = frames;
        out->nframes = nframes;
        out->pixels = frames[0].pixels;
        out->loop_count = loop_count;
    }
    out->pixel_width = dst_w;
    out->pixel_height = dst_h;
    out->natural_width = nw;
    out->natural_height = nh;
    DMFM_FREE(saved);
    DMFM_FREE(lz);
    DMFM_FREE(indices);
    DMFM_FREE(canvas);
    return 0;

fail:
    gif_free_frames(frames, nframes);
    DMFM_FREE(saved);
    DMFM_FREE(lz);
    DMFM_FREE(indices);
    DMFM_FREE(canvas);
    return -1;
}
