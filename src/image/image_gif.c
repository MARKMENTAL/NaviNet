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
    struct image_decoded *out;
    uint32_t *row;
    uint32_t palette[256];
    int palette_n;
    int natural_w;
    int natural_h;
    int frame_w;
    int frame_h;
    int left;
    int top;
    int interlaced;
    int transparent;
    uint32_t bg_pixel;
    int row_idx;
    int row_x;
    int row_selected;
    int row_canvas_y;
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

static int gif_put_pixel(struct gif_frame_ctx *fc, unsigned index)
{
    if (fc->done) {
        return 0;
    }
    if (fc->row_x == 0) {
        int fy = gif_frame_y(fc->row_idx, fc->frame_h, fc->interlaced);
        if (fy < 0) {
            return -1;
        }
        fc->row_canvas_y = fc->top + fy;
        int dy = 0;
        fc->row_selected =
            image_source_to_dest(fc->row_canvas_y, fc->natural_h,
                                 fc->out->pixel_height, &dy) ? 1 : 0;
        if (fc->row_selected) {
            for (int x = 0; x < fc->natural_w; x++) {
                fc->row[x] = fc->bg_pixel;
            }
        }
    }
    if (fc->row_selected) {
        if ((int)index != fc->transparent) {
            if ((int)index >= fc->palette_n) {
                return -1;
            }
            fc->row[fc->left + fc->row_x] = fc->palette[index];
        }
    }
    fc->row_x++;
    fc->got++;
    if (fc->row_x >= fc->frame_w) {
        if (fc->row_selected) {
            image_store_row(fc->out, fc->natural_w, fc->natural_h,
                            fc->row_canvas_y, fc->row);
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
    int transparent = -1;
    for (;;) {
        if (pos >= len) {
            image_codec_error(err, errlen, "truncated GIF (no image frame)");
            return -1;
        }
        unsigned tag = data[pos++];
        if (tag == 0x3B) {
            image_codec_error(err, errlen, "GIF contains no image frame");
            return -1;
        }
        if (tag == 0x21) {
            if (pos >= len) {
                image_codec_error(err, errlen, "truncated GIF extension");
                return -1;
            }
            unsigned label = data[pos++];
            if (label == 0xF9) {
                if (pos >= len) {
                    image_codec_error(err, errlen, "truncated GIF extension");
                    return -1;
                }
                unsigned sz = data[pos++];
                if ((size_t)sz > len - pos) {
                    image_codec_error(err, errlen, "truncated GIF extension");
                    return -1;
                }
                if (sz >= 4) {
                    unsigned flags = data[pos];
                    unsigned tidx = data[pos + 3];
                    transparent = (flags & 1u) ? (int)tidx : -1;
                }
                pos += sz;
            }
            for (;;) {
                if (pos >= len) {
                    image_codec_error(err, errlen, "truncated GIF extension");
                    return -1;
                }
                unsigned n = data[pos++];
                if (n == 0) {
                    break;
                }
                if ((size_t)n > len - pos) {
                    image_codec_error(err, errlen, "truncated GIF extension");
                    return -1;
                }
                pos += n;
            }
            continue;
        }
        if (tag != 0x2C) {
            image_codec_error(err, errlen, "invalid GIF block");
            return -1;
        }
        if (len - pos < 9) {
            image_codec_error(err, errlen, "truncated GIF image descriptor");
            return -1;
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
            return -1;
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
                return -1;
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
            return -1;
        }
        if (pos >= len) {
            image_codec_error(err, errlen, "truncated GIF LZW data");
            return -1;
        }
        int min_code = data[pos++];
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
        uint32_t bg_pixel = 0;
        if (global_flag && (int)bg_index < global_n && transparent < 0) {
            bg_pixel = image_pack_rgba(global_pal[bg_index][0], global_pal[bg_index][1],
                                       global_pal[bg_index][2], 255);
        }
        struct image_decoded result;
        result.pixels = dmfm_calloc((size_t)dst_w * (size_t)dst_h, sizeof(uint32_t));
        result.pixel_width = dst_w;
        result.pixel_height = dst_h;
        result.natural_width = nw;
        result.natural_height = nh;
        uint32_t *row = dmfm_malloc((size_t)nw * sizeof(uint32_t));
        struct gif_lzw *lz = dmfm_calloc(1, sizeof(*lz));
        if (result.pixels == NULL || row == NULL || lz == NULL) {
            DMFM_FREE(lz);
            DMFM_FREE(row);
            DMFM_FREE(result.pixels);
            image_codec_error(err, errlen, "out of memory");
            return -1;
        }
        if (bg_pixel != 0) {
            size_t count = (size_t)dst_w * (size_t)dst_h;
            for (size_t i = 0; i < count; i++) {
                result.pixels[i] = bg_pixel;
            }
        }
        struct gif_frame_ctx fc;
        memset(&fc, 0, sizeof(fc));
        fc.out = &result;
        fc.row = row;
        fc.palette_n = palette_n;
        for (int i = 0; i < palette_n; i++) {
            fc.palette[i] = image_pack_rgba(palette[i][0], palette[i][1],
                                            palette[i][2], 255);
        }
        fc.natural_w = nw;
        fc.natural_h = nh;
        fc.frame_w = fw;
        fc.frame_h = fh;
        fc.left = left;
        fc.top = top;
        fc.interlaced = (lflags & 0x40u) != 0;
        fc.transparent = transparent;
        fc.bg_pixel = bg_pixel;
        fc.total = (size_t)fw * (size_t)fh;
        struct gif_bits bits;
        memset(&bits, 0, sizeof(bits));
        bits.data = data;
        bits.len = len;
        bits.pos = pos;
        int rc = gif_lzw_decode(&bits, min_code, lz, &fc, err, errlen);
        DMFM_FREE(lz);
        DMFM_FREE(row);
        if (rc != 0 || !fc.done) {
            DMFM_FREE(result.pixels);
            if (rc == 0) {
                image_codec_error(err, errlen, "truncated GIF image data");
            }
            return -1;
        }
        *out = result;
        return 0;
    }
}
