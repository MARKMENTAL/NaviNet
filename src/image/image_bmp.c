#include "image/image_internal.h"

#include "platform/dmfm.h"

#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct bmp_info {
    int width;
    int height;
    bool top_down;
    int bpp;
    uint32_t offset;
    uint32_t mr;
    uint32_t mg;
    uint32_t mb;
    uint32_t ma;
    int palette_n;
    size_t palette_offset;
    int palette_entry;
};

static uint16_t bmp_u16(const unsigned char *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t bmp_u32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static int bmp_bits(uint32_t mask)
{
    int count = 0;
    while (mask != 0) {
        count += (int)(mask & 1u);
        mask >>= 1;
    }
    return count;
}

static bool bmp_masks_valid(uint32_t mr, uint32_t mg, uint32_t mb, uint32_t ma)
{
    if (mr == 0 || mg == 0 || mb == 0) {
        return false;
    }
    if (bmp_bits(mr) > 8 || bmp_bits(mg) > 8 || bmp_bits(mb) > 8 ||
        bmp_bits(ma) > 8) {
        return false;
    }
    uint32_t used = mr | mg | mb;
    if ((mr & mg) || (mr & mb) || (mg & mb)) {
        return false;
    }
    if (ma != 0 && (ma & used) != 0) {
        return false;
    }
    return true;
}

static int bmp_parse_header(const unsigned char *data, size_t len,
                            struct bmp_info *info, char *err, size_t errlen)
{
    memset(info, 0, sizeof(*info));
    if (data == NULL || len < 26 || data[0] != 'B' || data[1] != 'M') {
        image_codec_error(err, errlen, "not a BMP image");
        return -1;
    }
    info->offset = bmp_u32(data + 10);
    uint32_t dib = bmp_u32(data + 14);
    bool core = dib == 12;
    int32_t raw_w = 0;
    int32_t raw_h = 0;
    uint16_t planes = 0;
    uint16_t bpp = 0;
    uint32_t compression = 0;
    uint32_t clr_used = 0;
    size_t header_end = 0;
    if (core) {
        if (len < 26) {
            image_codec_error(err, errlen, "truncated BMP header");
            return -1;
        }
        raw_w = (int32_t)bmp_u16(data + 18);
        raw_h = (int32_t)bmp_u16(data + 20);
        planes = bmp_u16(data + 22);
        bpp = bmp_u16(data + 24);
        header_end = 26;
        info->palette_entry = 3;
    } else {
        if (dib != 40 && dib != 52 && dib != 56 && dib != 108 && dib != 124) {
            image_codec_error(err, errlen, "unsupported BMP header");
            return -1;
        }
        if (len < 14u + (size_t)dib) {
            image_codec_error(err, errlen, "truncated BMP header");
            return -1;
        }
        raw_w = (int32_t)bmp_u32(data + 18);
        raw_h = (int32_t)bmp_u32(data + 22);
        planes = bmp_u16(data + 26);
        bpp = bmp_u16(data + 28);
        compression = bmp_u32(data + 30);
        clr_used = bmp_u32(data + 46);
        header_end = 14u + (size_t)dib;
        info->palette_entry = 4;
    }
    if (planes != 1 || raw_w <= 0 || raw_h == 0 || raw_w > IMAGE_MAX_DIMENSION ||
        raw_h == INT32_MIN || (raw_h < 0 ? -raw_h : raw_h) > IMAGE_MAX_DIMENSION) {
        image_codec_error(err, errlen, "invalid BMP dimensions");
        return -1;
    }
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 &&
        bpp != 32) {
        image_codec_error(err, errlen, "unsupported BMP bit depth");
        return -1;
    }
    if (!core && compression != 0 && compression != 3 && compression != 6) {
        image_codec_error(err, errlen, "unsupported BMP compression");
        return -1;
    }
    if ((bpp == 16 || bpp == 32) && !core) {
        if (compression == 0) {
            if (bpp == 16) {
                info->mr = 0x7C00u;
                info->mg = 0x03E0u;
                info->mb = 0x001Fu;
            } else {
                info->mr = 0x00FF0000u;
                info->mg = 0x0000FF00u;
                info->mb = 0x000000FFu;
            }
        } else {
            size_t masks_at = 0;
            if (dib == 40) {
                size_t count = compression == 6 ? 4u : 3u;
                if (len < header_end + count * 4u) {
                    image_codec_error(err, errlen, "truncated BMP color masks");
                    return -1;
                }
                masks_at = header_end;
                header_end += count * 4u;
            } else {
                if (dib < 52 || (compression == 6 && dib < 56)) {
                    image_codec_error(err, errlen, "missing BMP color masks");
                    return -1;
                }
                masks_at = 54u;
            }
            info->mr = bmp_u32(data + masks_at + 0);
            info->mg = bmp_u32(data + masks_at + 4);
            info->mb = bmp_u32(data + masks_at + 8);
            if (dib >= 56 || (dib == 40 && compression == 6)) {
                info->ma = bmp_u32(data + masks_at + 12);
            }
            if (!bmp_masks_valid(info->mr, info->mg, info->mb, info->ma)) {
                image_codec_error(err, errlen, "invalid BMP color masks");
                return -1;
            }
        }
    } else if (compression == 3 || compression == 6) {
        image_codec_error(err, errlen, "invalid BMP color masks");
        return -1;
    }
    if (bpp <= 8) {
        if (!core && compression != 0) {
            image_codec_error(err, errlen, "paletted BMP compression unsupported");
            return -1;
        }
        uint32_t count = core || clr_used == 0 ? (1u << bpp) : clr_used;
        if (count == 0 || count > 256) {
            image_codec_error(err, errlen, "invalid BMP palette size");
            return -1;
        }
        info->palette_n = (int)count;
        info->palette_offset = header_end;
        size_t palette_bytes = (size_t)info->palette_n * (size_t)info->palette_entry;
        if (palette_bytes > len - info->palette_offset) {
            image_codec_error(err, errlen, "truncated BMP palette");
            return -1;
        }
        if (info->offset < info->palette_offset + palette_bytes) {
            image_codec_error(err, errlen, "invalid BMP pixel offset");
            return -1;
        }
    } else {
        if (info->offset < header_end) {
            image_codec_error(err, errlen, "invalid BMP pixel offset");
            return -1;
        }
    }
    if (info->offset > len) {
        image_codec_error(err, errlen, "truncated BMP pixel data");
        return -1;
    }
    info->width = raw_w;
    int32_t h = raw_h;
    if (h < 0) {
        info->top_down = true;
        h = -h;
    }
    info->height = h;
    info->bpp = bpp;
    return 0;
}

int image_codec_bmp_probe(const unsigned char *data, size_t len, int *width,
                          int *height, char *err, size_t errlen)
{
    struct bmp_info info;
    if (bmp_parse_header(data, len, &info, err, errlen) != 0) {
        return -1;
    }
    if (width != NULL) {
        *width = info.width;
    }
    if (height != NULL) {
        *height = info.height;
    }
    return 0;
}

static unsigned bmp_channel(uint32_t value, uint32_t mask)
{
    if (mask == 0) {
        return 0;
    }
    int shift = 0;
    while (((mask >> shift) & 1u) == 0) {
        shift++;
    }
    uint32_t m = mask >> shift;
    int bits = 0;
    while (m & 1u) {
        bits++;
        m >>= 1;
    }
    uint32_t raw = (value & mask) >> shift;
    if (bits >= 8) {
        return (raw >> (bits - 8)) & 0xFFu;
    }
    uint32_t max = (1u << bits) - 1u;
    return (raw * 255u + max / 2u) / max;
}

int image_codec_bmp_decode(const unsigned char *data, size_t len,
                           const struct image_limits *limits,
                           struct image_decoded *out, char *err, size_t errlen)
{
    struct bmp_info info;
    if (bmp_parse_header(data, len, &info, err, errlen) != 0) {
        return -1;
    }
    int dst_w = 0;
    int dst_h = 0;
    if (image_plan_size(info.width, info.height, limits->max_width,
                        limits->max_height, limits->max_pixels, &dst_w, &dst_h) != 0) {
        image_codec_error(err, errlen, "image is too large");
        return -1;
    }
    unsigned long long bits = (unsigned long long)info.width * (unsigned long long)info.bpp;
    unsigned long long row_bytes = ((bits + 31ull) / 32ull) * 4ull;
    unsigned long long needed = (unsigned long long)info.offset +
                                row_bytes * (unsigned long long)info.height;
    if (needed > (unsigned long long)len) {
        image_codec_error(err, errlen, "truncated BMP pixel data");
        return -1;
    }
    if ((size_t)dst_w > SIZE_MAX / sizeof(uint32_t) / (size_t)dst_h) {
        image_codec_error(err, errlen, "image is too large");
        return -1;
    }
    uint32_t palette[256];
    for (int i = 0; i < 256; i++) {
        palette[i] = 0xFF000000u;
    }
    if (info.palette_n > 0) {
        for (int i = 0; i < info.palette_n; i++) {
            const unsigned char *p = data + info.palette_offset +
                                     (size_t)i * (size_t)info.palette_entry;
            unsigned b = p[0];
            unsigned g = p[1];
            unsigned r = p[2];
            palette[i] = image_pack_rgba(r, g, b, 255);
        }
    }
    struct image_decoded result = { 0 };
    result.pixels = dmfm_malloc((size_t)dst_w * (size_t)dst_h * sizeof(uint32_t));
    result.pixel_width = dst_w;
    result.pixel_height = dst_h;
    result.natural_width = info.width;
    result.natural_height = info.height;
    uint32_t *row = dmfm_malloc((size_t)info.width * sizeof(uint32_t));
    if (result.pixels == NULL || row == NULL) {
        DMFM_FREE(row);
        DMFM_FREE(result.pixels);
        image_codec_error(err, errlen, "out of memory");
        return -1;
    }
    bool alpha_mask = info.ma != 0 && (info.bpp == 16 || info.bpp == 32);
    bool any_alpha = false;
    const unsigned char *base = data + info.offset;
    for (int r = 0; r < info.height; r++) {
        const unsigned char *src = base + (size_t)r * (size_t)row_bytes;
        int y = info.top_down ? r : info.height - 1 - r;
        if (info.bpp <= 8) {
            int per_byte = 8 / info.bpp;
            unsigned mask = (1u << info.bpp) - 1u;
            for (int x = 0; x < info.width; x++) {
                int byte_idx = x / per_byte;
                int shift = 8 - info.bpp * (x % per_byte + 1);
                unsigned index = ((unsigned)src[byte_idx] >> shift) & mask;
                row[x] = palette[index & 0xFFu];
            }
        } else if (info.bpp == 24) {
            for (int x = 0; x < info.width; x++) {
                unsigned b = src[x * 3 + 0];
                unsigned g = src[x * 3 + 1];
                unsigned rr = src[x * 3 + 2];
                row[x] = image_pack_rgba(rr, g, b, 255);
            }
        } else {
            int bytes = info.bpp / 8;
            for (int x = 0; x < info.width; x++) {
                uint32_t v = bytes == 2
                                 ? (uint32_t)bmp_u16(src + x * 2)
                                 : bmp_u32(src + x * 4);
                unsigned rr = bmp_channel(v, info.mr);
                unsigned g = bmp_channel(v, info.mg);
                unsigned b = bmp_channel(v, info.mb);
                unsigned a = alpha_mask ? bmp_channel(v, info.ma) : 255u;
                if (alpha_mask && a != 0) {
                    any_alpha = true;
                }
                row[x] = image_pack_rgba(rr, g, b, a);
            }
        }
        int dy = 0;
        if (image_source_to_dest(y, info.height, dst_h, &dy)) {
            image_store_row(&result, info.width, info.height, y, row);
        }
    }
    if (alpha_mask && !any_alpha) {
        size_t count = (size_t)dst_w * (size_t)dst_h;
        for (size_t i = 0; i < count; i++) {
            result.pixels[i] |= 0xFF000000u;
        }
    }
    DMFM_FREE(row);
    *out = result;
    return 0;
}
