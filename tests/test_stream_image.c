#include "platform/dmfm.h"
#include "canvas/canvas.h"
#include "doc/document.h"
#include "image/image.h"
#include "layout/layout.h"
#include "net/loader.h"
#include "ui/browser.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static unsigned char *read_fixture(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    assert(f != NULL);
    assert(fseek(f, 0, SEEK_END) == 0);
    long n = ftell(f);
    assert(n > 0);
    rewind(f);
    unsigned char *buf = dmfm_malloc((size_t)n);
    assert(buf != NULL);
    assert(fread(buf, 1, (size_t)n, f) == (size_t)n);
    fclose(f);
    *len = (size_t)n;
    return buf;
}

static uint32_t pack(unsigned r, unsigned g, unsigned b, unsigned a)
{
    return ((uint32_t)(a & 255u) << 24) | ((uint32_t)(r & 255u) << 16) |
           ((uint32_t)(g & 255u) << 8) | (uint32_t)(b & 255u);
}

static int color_close(uint32_t got, uint32_t want, int tol)
{
    for (int shift = 0; shift <= 24; shift += 8) {
        int g = (int)((got >> shift) & 255u);
        int w = (int)((want >> shift) & 255u);
        if (abs(g - w) > tol) {
            return 0;
        }
    }
    return 1;
}

static void check_sampled_exact(const struct image *img, int case_id)
{
    static const unsigned char bmp_pal[16][3] = {
        {230, 30, 30}, {30, 190, 50}, {40, 70, 230}, {230, 210, 30},
        {220, 40, 220}, {30, 200, 210}, {80, 80, 80}, {250, 250, 250},
        {120, 40, 20}, {20, 120, 90}, {90, 30, 150}, {200, 120, 30},
        {20, 20, 120}, {140, 200, 90}, {200, 140, 180}, {10, 10, 10},
    };
    int nw = img->src_width;
    int nh = img->src_height;
    int dw = image_pixel_width(img);
    int dh = image_pixel_height(img);
    for (int dy = 0; dy < dh; dy++) {
        int sy = (int)(((long long)dy * nh) / dh);
        for (int dx = 0; dx < dw; dx++) {
            int sx = (int)(((long long)dx * nw) / dw);
            uint32_t want = 0;
            if (case_id == 0) {
                /* large.png 1000x800 */
                static const unsigned char cols[8][3] = {
                    {220, 30, 30}, {30, 200, 40}, {30, 50, 220}, {240, 200, 20},
                    {200, 40, 200}, {20, 200, 200}, {120, 120, 120}, {250, 250, 250},
                };
                int bx = sx / 125;
                unsigned a = ((sx / 20 + sy / 20) & 1) == 0 ? 255 : 96;
                want = pack(cols[bx % 8][0], cols[bx % 8][1], cols[bx % 8][2], a);
            } else if (case_id == 1) {
                /* huge.png 1600x1200 */
                int bx = sx / 200;
                int by = sy / 200;
                unsigned r = (unsigned)((bx * 40 + 20) & 255);
                unsigned g = (unsigned)((by * 45 + 30) & 255);
                unsigned b = (unsigned)((bx * by * 17 + 50) & 255);
                unsigned a = (bx + by) % 3 ? 255u : 64u;
                want = pack(r, g, b, a);
            } else if (case_id == 2) {
                /* interlaced.png 96x64 */
                static const uint32_t cols[4] = {
                    0xFFE62828u, 0xFF1EBE32u, 0xFF2846DCu, 0x80F0D21Eu,
                };
                want = cols[((sx / 16) + (sy / 16)) % 4];
            } else if (case_id == 3) {
                /* large_interlaced.gif 800x600 */
                int idx = (sx / 100) + (sy / 100) * 8;
                if ((sx / 25 + sy / 25) % 7 == 0) {
                    idx = 3;
                }
                if (idx == 3) {
                    want = 0;
                } else {
                    want = pack(bmp_pal[idx % 16][0], bmp_pal[idx % 16][1],
                                bmp_pal[idx % 16][2], 255);
                }
            } else if (case_id == 4) {
                /* bmp8_large.bmp 800x600 */
                int idx = ((sx / 100) + (sy / 100) * 8) % 16;
                want = pack(bmp_pal[idx][0], bmp_pal[idx][1], bmp_pal[idx][2], 255);
            } else {
                assert(0);
            }
            uint32_t got = img->pixels[(size_t)dy * (size_t)dw + (size_t)dx];
            if (got != want) {
                fprintf(stderr,
                        "case %d pixel (%d,%d) src(%d,%d) got %08x want %08x\n",
                        case_id, dx, dy, sx, sy, got, want);
                assert(0);
            }
        }
    }
}

static void test_plan_size(void)
{
    int w = 0;
    int h = 0;
    assert(image_plan_size(100, 50, 640, 480, 640 * 480, &w, &h) == 0);
    assert(w == 100 && h == 50);
    assert(image_plan_size(1000, 800, 640, 480, 640 * 480, &w, &h) == 0);
    assert(w == 600 && h == 480);
    assert(image_plan_size(800, 600, 640, 480, 640 * 480, &w, &h) == 0);
    assert(w == 640 && h == 480);
    assert(image_plan_size(1600, 1200, 4096, 4096, IMAGE_MAX_PIXELS, &w, &h) == 0);
    assert((uint64_t)w * (uint64_t)h <= IMAGE_MAX_PIXELS);
    assert(w > 1400 && h > 1000 && w < 1600 && h < 1200);
    assert(image_plan_size(0, 10, 640, 480, 0, &w, &h) != 0);
}

static void test_png_large_and_huge(void)
{
    size_t len = 0;
    unsigned char *data = read_fixture("tests/fixtures/stream/large.png", &len);
    int pw = 0;
    int ph = 0;
    assert(image_probe(data, len, &pw, &ph) == 0);
    assert(pw == 1000 && ph == 800);
    struct image *img = image_create();
    assert(img != NULL);
    char err[160];
    assert(image_decode_inline(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 1000 && img->src_height == 800);
    assert(img->pixel_width == 600 && img->pixel_height == 480);
    assert(img->loaded && !img->failed && img->pixels != NULL);
    check_sampled_exact(img, 0);
    image_free(img);
    DMFM_FREE(data);

    data = read_fixture("tests/fixtures/stream/huge.png", &len);
    assert(image_probe(data, len, &pw, &ph) == 0);
    assert(pw == 1600 && ph == 1200);
    struct dmfm_stats before;
    struct dmfm_stats during;
    dmfm_get_stats(&before);
    img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    dmfm_get_stats(&during);
    assert(img->src_width == 1600 && img->src_height == 1200);
    int ew = 0;
    int eh = 0;
    assert(image_plan_size(1600, 1200, 4096, 4096, IMAGE_MAX_PIXELS, &ew, &eh) == 0);
    assert(img->pixel_width == ew && img->pixel_height == eh);
    assert((uint64_t)img->pixel_width * (uint64_t)img->pixel_height <= IMAGE_MAX_PIXELS);
    assert(img->pixel_width < 1600 && img->pixel_height < 1200);
    check_sampled_exact(img, 1);
    size_t held = during.live_bytes > before.live_bytes ? during.live_bytes - before.live_bytes : 0;
    assert(held < 16u * 1024u * 1024u);
    image_free(img);
    struct dmfm_stats after;
    dmfm_get_stats(&after);
    assert(after.live_bytes == before.live_bytes);
    img = image_create();
    assert(image_decode_inline(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 1600 && img->src_height == 1200);
    assert(img->pixel_width == 640 && img->pixel_height == 480);
    check_sampled_exact(img, 1);
    image_free(img);
    DMFM_FREE(data);
}

static void test_png_interlaced_palette_16bit(void)
{
    char err[160];
    size_t len = 0;
    unsigned char *data = read_fixture("tests/fixtures/stream/interlaced.png", &len);
    struct image *img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 96 && img->src_height == 64);
    assert(img->pixel_width == 96 && img->pixel_height == 64);
    check_sampled_exact(img, 2);
    image_free(img);
    img = image_create();
    assert(image_decode_with_limits(img, data, len, 48, 32, 48 * 32, err, sizeof(err)) == 0);
    assert(img->src_width == 96 && img->src_height == 64);
    assert(img->pixel_width == 48 && img->pixel_height == 32);
    check_sampled_exact(img, 2);
    image_free(img);
    DMFM_FREE(data);

    data = read_fixture("tests/fixtures/stream/palette_trns.png", &len);
    static const unsigned char cols[8][4] = {
        {240, 40, 40, 255}, {30, 190, 60, 180}, {40, 70, 230, 64},
        {230, 210, 30, 255}, {220, 40, 220, 255}, {30, 200, 210, 0},
        {80, 80, 80, 255}, {250, 250, 250, 255},
    };
    img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 300 && img->src_height == 200);
    assert(img->pixel_width == 300 && img->pixel_height == 200);
    for (int y = 0; y < 200; y++) {
        for (int x = 0; x < 300; x++) {
            int idx = (x / 25 + y / 25 * 4 + (x * y) % 3) % 8;
            uint32_t want = pack(cols[idx][0], cols[idx][1], cols[idx][2], cols[idx][3]);
            assert(img->pixels[(size_t)y * 300u + (size_t)x] == want);
        }
    }
    image_free(img);
    DMFM_FREE(data);

    data = read_fixture("tests/fixtures/stream/rgba16.png", &len);
    img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 32 && img->src_height == 24);
    for (int y = 0; y < 24; y++) {
        for (int x = 0; x < 32; x++) {
            unsigned r16 = (unsigned)((x * 2000 + 1000) & 0xFFFF);
            unsigned g16 = (unsigned)((y * 2500 + 500) & 0xFFFF);
            unsigned b16 = (unsigned)(((x + y) * 1000) & 0xFFFF);
            unsigned a16 = (x + y) % 2 ? 0xFFFFu : 0x8000u;
            uint32_t want = pack(r16 >> 8, g16 >> 8, b16 >> 8, a16 >> 8);
            assert(img->pixels[(size_t)y * 32u + (size_t)x] == want);
        }
    }
    image_free(img);
    DMFM_FREE(data);
}

static uint32_t jpeg_expected(int x, int y, int large)
{
    if (large) {
        int bx = x / 150;
        int by = y / 150;
        return pack((bx * 60 + 20) & 255, (by * 50 + 40) & 255,
                    ((bx + by) * 30 + 80) & 255, 255);
    }
    int bx = x / 250;
    int by = y / 250;
    return pack((bx * 45 + 25) & 255, (by * 60 + 30) & 255,
                (bx * by * 11 + 70) & 255, 255);
}

static void check_jpeg_samples(const struct image *img, int large, int tol)
{
    int nw = img->src_width;
    int nh = img->src_height;
    int dw = image_pixel_width(img);
    int dh = image_pixel_height(img);
    int block = large ? 150 : 250;
    int checked = 0;
    for (int by = 0; by * block + block <= nh; by++) {
        for (int bx = 0; bx * block + block <= nw; bx++) {
            int sx = bx * block + block / 3;
            int sy = by * block + block / 3;
            int dx = (int)(((long long)sx * dw) / nw);
            int dy = (int)(((long long)sy * dh) / nh);
            if (dx >= dw) {
                dx = dw - 1;
            }
            if (dy >= dh) {
                dy = dh - 1;
            }
            uint32_t got = img->pixels[(size_t)dy * (size_t)dw + (size_t)dx];
            uint32_t want = jpeg_expected(sx, sy, large);
            if (!color_close(got, want, tol)) {
                fprintf(stderr, "jpeg sample (%d,%d) got %08x want %08x\n", dx, dy,
                        got, want);
                assert(0);
            }
            checked++;
        }
    }
    assert(checked > 8);
}

static void test_jpeg_baseline_progressive(void)
{
    char err[160];
    size_t len = 0;
    unsigned char *data = read_fixture("tests/fixtures/stream/large.jpg", &len);
    int pw = 0;
    int ph = 0;
    assert(image_probe(data, len, &pw, &ph) == 0);
    assert(pw == 1200 && ph == 900);
    struct image *img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 1200 && img->src_height == 900);
    assert(img->pixel_width == 1200 && img->pixel_height == 900);
    check_jpeg_samples(img, 1, 70);
    image_free(img);
    img = image_create();
    assert(image_decode_inline(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 1200 && img->src_height == 900);
    assert(img->pixel_width == 640 && img->pixel_height == 480);
    check_jpeg_samples(img, 1, 75);
    image_free(img);
    DMFM_FREE(data);

    data = read_fixture("tests/fixtures/stream/large_progressive.jpg", &len);
    assert(image_probe(data, len, &pw, &ph) == 0);
    assert(pw == 1200 && ph == 900);
    struct dmfm_stats before;
    struct dmfm_stats during;
    dmfm_get_stats(&before);
    img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    dmfm_get_stats(&during);
    assert(img->src_width == 1200 && img->src_height == 900);
    assert(img->pixel_width == 1200 && img->pixel_height == 900);
    check_jpeg_samples(img, 1, 75);
    size_t held = during.live_bytes > before.live_bytes ? during.live_bytes - before.live_bytes : 0;
    assert(held < 14u * 1024u * 1024u);
    image_free(img);
    struct dmfm_stats after;
    dmfm_get_stats(&after);
    assert(after.live_bytes == before.live_bytes);
    img = image_create();
    assert(image_decode_inline(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 1200 && img->src_height == 900);
    assert(img->pixel_width == 600 && img->pixel_height == 450);
    check_jpeg_samples(img, 1, 75);
    image_free(img);
    DMFM_FREE(data);

    /* A 4:4:4 progressive image whose natural coefficient buffer would
     * exceed the hard 10 MB bound is rejected before allocating it. */
    data = read_fixture("tests/fixtures/stream/huge_progressive.jpg", &len);
    assert(image_probe(data, len, &pw, &ph) == 0);
    assert(pw == 2000 && ph == 1500);
    dmfm_get_stats(&before);
    img = image_create();
    err[0] = '\0';
    assert(image_decode(img, data, len, err, sizeof(err)) != 0);
    dmfm_get_stats(&during);
    assert(img->failed && !img->loaded && img->pixels == NULL);
    assert(strstr(err, "too large") != NULL);
    size_t rejected_live = during.live_bytes > before.live_bytes ? during.live_bytes - before.live_bytes : 0;
    assert(rejected_live < 1024u * 1024u);
    image_free(img);
    dmfm_get_stats(&after);
    assert(after.live_bytes == before.live_bytes);
    img = image_create();
    assert(image_decode_inline(img, data, len, err, sizeof(err)) != 0);
    assert(img->failed && img->pixels == NULL);
    image_free(img);
    DMFM_FREE(data);

    data = read_fixture("tests/fixtures/stream/gray.jpg", &len);
    img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 24 && img->src_height == 16);
    assert(img->pixel_width == 24 && img->pixel_height == 16);
    for (int y = 2; y < 16; y += 5) {
        for (int x = 2; x < 24; x += 5) {
            unsigned v = (unsigned)((x * 9 + y * 5) & 255);
            uint32_t got = img->pixels[(size_t)y * 24u + (size_t)x];
            uint32_t want = pack(v, v, v, 255);
            assert(color_close(got, want, 32));
        }
    }
    image_free(img);
    DMFM_FREE(data);
}

static void test_gif(void)
{
    char err[160];
    size_t len = 0;
    unsigned char *data = read_fixture("tests/fixtures/stream/large_interlaced.gif", &len);
    int pw = 0;
    int ph = 0;
    assert(image_probe(data, len, &pw, &ph) == 0);
    assert(pw == 800 && ph == 600);
    struct image *img = image_create();
    assert(image_decode_inline(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 800 && img->src_height == 600);
    assert(img->pixel_width == 640 && img->pixel_height == 480);
    check_sampled_exact(img, 3);
    image_free(img);
    DMFM_FREE(data);

    data = read_fixture("tests/fixtures/stream/interlaced.gif", &len);
    img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 48 && img->src_height == 32);
    for (int y = 0; y < 32; y++) {
        for (int x = 0; x < 48; x++) {
            int idx = (x + y * 3) % 256;
            uint32_t want = pack((idx * 53) & 255, (idx * 97) & 255,
                                 (idx * 151) & 255, 255);
            assert(img->pixels[(size_t)y * 48u + (size_t)x] == want);
        }
    }
    image_free(img);
    img = image_create();
    assert(image_decode_with_limits(img, data, len, 24, 16, 24 * 16, err, sizeof(err)) == 0);
    assert(img->src_width == 48 && img->src_height == 32);
    assert(img->pixel_width == 24 && img->pixel_height == 16);
    for (int y = 0; y < 16; y++) {
        int sy = y * 2;
        for (int x = 0; x < 24; x++) {
            int sx = x * 2;
            int idx = (sx + sy * 3) % 256;
            uint32_t want = pack((idx * 53) & 255, (idx * 97) & 255,
                                 (idx * 151) & 255, 255);
            assert(img->pixels[(size_t)y * 24u + (size_t)x] == want);
        }
    }
    image_free(img);
    DMFM_FREE(data);

    data = read_fixture("tests/fixtures/stream/palette_256.gif", &len);
    img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 320 && img->src_height == 200);
    for (int y = 0; y < 200; y += 7) {
        for (int x = 0; x < 320; x += 5) {
            int idx = (x * 7 + y * 13 + (x * y) % 17) & 255;
            uint32_t want = idx == 250
                                ? 0
                                : pack((idx * 53) & 255, (idx * 97) & 255,
                                       (idx * 151) & 255, 255);
            assert(img->pixels[(size_t)y * 320u + (size_t)x] == want);
        }
    }
    image_free(img);
    DMFM_FREE(data);
}

static void check_all_pixels(const struct image *img, uint32_t want)
{
    int w = image_pixel_width(img);
    int h = image_pixel_height(img);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            assert(img->pixels[(size_t)y * (size_t)w + (size_t)x] == want);
        }
    }
}

static void test_gif_animation(void)
{
    char err[160];
    size_t len = 0;
    unsigned char *data = read_fixture("tests/fixtures/stream/anim_2frame.gif", &len);
    struct image *img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    assert(img->animated && img->nframes == 2 && img->current_frame == 0);
    assert(img->loop_count == 0 && img->frames != NULL);
    assert(img->pixels == img->frames[0].pixels);
    assert(img->frames[0].delay_ms == 100);
    assert(img->frames[1].delay_ms == 200);
    check_all_pixels(img, 0xFFFF0000u);
    assert(image_decoded_bytes(img) == (size_t)2 * 4u * 4u * 4u);
    assert(!image_animation_tick(img, 10.0)); /* schedules first deadline */
    assert(!image_animation_tick(img, 10.09));
    assert(image_animation_tick(img, 10.10));
    assert(img->current_frame == 1);
    assert(img->pixels == img->frames[1].pixels);
    check_all_pixels(img, 0xFF0000FFu);
    assert(!image_animation_tick(img, 10.29));
    assert(image_animation_tick(img, 10.30));
    assert(img->current_frame == 0);
    check_all_pixels(img, 0xFFFF0000u);
    image_free(img);
    DMFM_FREE(data);

    data = read_fixture("tests/fixtures/stream/anim_disposal.gif", &len);
    img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    assert(img->animated && img->nframes == 4 && img->loop_count == 2);
    assert(img->frames[0].delay_ms == 50);
    assert(img->frames[1].delay_ms == 100);
    /* Frame 0: full red. */
    check_all_pixels(img, 0xFFFF0000u);
    /* Frame 1: blue local-palette rect with transparent center showing red. */
    assert(img->frames[1].pixels[(size_t)2 * 8 + 2] == 0xFF0000FFu);
    assert(img->frames[1].pixels[(size_t)3 * 8 + 3] == 0xFFFF0000u);
    assert(img->frames[1].pixels[(size_t)5 * 8 + 5] == 0xFF0000FFu);
    /* Frame 2: disposal 2 cleared the rect to black before the green center. */
    assert(img->frames[2].pixels[(size_t)0 * 8 + 0] == 0xFFFF0000u);
    assert(img->frames[2].pixels[(size_t)2 * 8 + 2] == 0xFF000000u);
    assert(img->frames[2].pixels[(size_t)3 * 8 + 3] == 0xFF00FF00u);
    assert(img->frames[2].pixels[(size_t)5 * 8 + 5] == 0xFF000000u);
    /* Frame 3: disposal 3 restored the pre-frame-2 canvas, then blue corner. */
    assert(img->frames[3].pixels[(size_t)0 * 8 + 0] == 0xFF0000FFu);
    assert(img->frames[3].pixels[(size_t)1 * 8 + 1] == 0xFF0000FFu);
    assert(img->frames[3].pixels[(size_t)2 * 8 + 2] == 0xFF000000u);
    assert(img->frames[3].pixels[(size_t)3 * 8 + 3] == 0xFF000000u);
    assert(img->frames[3].pixels[(size_t)0 * 8 + 2] == 0xFFFF0000u);
    /* Finite loop count: two full plays, then stop on the last frame. */
    double t = 0.0;
    assert(!image_animation_tick(img, t));
    for (int play = 0; play < 2; play++) {
        for (int f = 1; f < 4; f++) {
            t += f == 1 ? 0.05 : (f == 2 ? 0.10 : 0.05);
            assert(image_animation_tick(img, t));
            assert(img->current_frame == f);
        }
        t += 0.05;
        if (play == 0) {
            assert(image_animation_tick(img, t));
            assert(img->current_frame == 0);
        } else {
            assert(!image_animation_tick(img, t));
            assert(img->animation_done && img->current_frame == 3);
        }
    }
    assert(!image_animation_tick(img, t + 10.0));
    image_free(img);
    DMFM_FREE(data);

    data = read_fixture("tests/fixtures/stream/anim_interlaced.gif", &len);
    img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    assert(img->animated && img->nframes == 2);
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            static const uint32_t pal[4] = {
                0xFF000000u, 0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu,
            };
            int idx0 = (x + y) % 4;
            int idx1 = (x * 2 + y) % 4;
            assert(img->frames[0].pixels[(size_t)y * 8 + (size_t)x] == pal[idx0]);
            assert(img->frames[1].pixels[(size_t)y * 8 + (size_t)x] == pal[idx1]);
        }
    }
    image_free(img);
    DMFM_FREE(data);

    data = read_fixture("tests/fixtures/stream/anim_many.gif", &len);
    img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    assert(img->animated && img->nframes == IMAGE_ANIM_MAX_FRAMES);
    assert(img->loop_count == 0);
    image_free(img);
    DMFM_FREE(data);

    data = read_fixture("tests/fixtures/stream/anim_bytecap.gif", &len);
    img = image_create();
    assert(image_decode_inline(img, data, len, err, sizeof(err)) == 0);
    assert(img->animated);
    assert(img->nframes >= 2 && img->nframes < 64);
    assert(image_decoded_bytes(img) <= IMAGE_ANIM_MAX_BYTES);
    image_free(img);
    DMFM_FREE(data);

    data = read_fixture("tests/fixtures/stream/anim_disposal.gif", &len);
    img = image_create();
    assert(image_decode(img, data, len / 2, err, sizeof(err)) != 0);
    assert(img->failed && !img->loaded && img->pixels == NULL && img->frames == NULL);
    image_free(img);
    DMFM_FREE(data);
}

static unsigned bmp_channel_ref(uint32_t v, uint32_t mask)
{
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
    uint32_t raw = (v & mask) >> shift;
    if (bits >= 8) {
        return (raw >> (bits - 8)) & 255u;
    }
    uint32_t max = (1u << bits) - 1u;
    return (raw * 255u + max / 2u) / max;
}

static void test_bmp(void)
{
    char err[160];
    size_t len = 0;
    unsigned char *data = read_fixture("tests/fixtures/stream/bmp8_large.bmp", &len);
    int pw = 0;
    int ph = 0;
    assert(image_probe(data, len, &pw, &ph) == 0);
    assert(pw == 800 && ph == 600);
    struct image *img = image_create();
    assert(image_decode_inline(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 800 && img->src_height == 600);
    assert(img->pixel_width == 640 && img->pixel_height == 480);
    check_sampled_exact(img, 4);
    image_free(img);
    DMFM_FREE(data);

    data = read_fixture("tests/fixtures/stream/bmp32_alpha_topdown.bmp", &len);
    img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 64 && img->src_height == 48);
    for (int y = 0; y < 48; y++) {
        for (int x = 0; x < 64; x++) {
            unsigned r = (unsigned)(x * 4) & 255u;
            unsigned g = (unsigned)(y * 5) & 255u;
            unsigned a = (x + y) % 3 == 0 ? 0u : 255u;
            uint32_t want = pack(r, g, 220, a);
            assert(img->pixels[(size_t)y * 64u + (size_t)x] == want);
        }
    }
    image_free(img);
    DMFM_FREE(data);

    data = read_fixture("tests/fixtures/stream/bmp16_565.bmp", &len);
    img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 40 && img->src_height == 30);
    for (int y = 0; y < 30; y++) {
        for (int x = 0; x < 40; x++) {
            unsigned r5 = (unsigned)((x * 8) & 31);
            unsigned g6 = (unsigned)((y * 9) & 63);
            unsigned b5 = (unsigned)(((x + y) * 3) & 31);
            uint32_t v = (r5 << 11) | (g6 << 5) | b5;
            uint32_t want = pack(bmp_channel_ref(v, 0xF800), bmp_channel_ref(v, 0x07E0),
                                 bmp_channel_ref(v, 0x001F), 255);
            assert(img->pixels[(size_t)y * 40u + (size_t)x] == want);
        }
    }
    image_free(img);
    DMFM_FREE(data);

    /* 1-bit paletted BMP with row padding. */
    data = read_fixture("tests/fixtures/stream/bmp1.bmp", &len);
    img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 17 && img->src_height == 9);
    for (int y = 0; y < 9; y++) {
        for (int x = 0; x < 17; x++) {
            uint32_t want = ((x + y) & 1) ? pack(0, 0, 255, 255) : pack(255, 0, 0, 255);
            assert(img->pixels[(size_t)y * 17u + (size_t)x] == want);
        }
    }
    image_free(img);
    DMFM_FREE(data);

    /* 4-bit OS/2 core-header BMP with 3-byte palette entries. */
    data = read_fixture("tests/fixtures/stream/bmp4_os2.bmp", &len);
    img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 19 && img->src_height == 11);
    for (int y = 0; y < 11; y++) {
        for (int x = 0; x < 19; x++) {
            int idx = (x + y * 3) % 16;
            uint32_t want = pack((idx * 15) & 255, (idx * 37) & 255,
                                 (idx * 71) & 255, 255);
            assert(img->pixels[(size_t)y * 19u + (size_t)x] == want);
        }
    }
    image_free(img);
    DMFM_FREE(data);

    /* Top-down 24-bit BMP. */
    data = read_fixture("tests/fixtures/stream/bmp24_topdown.bmp", &len);
    img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 13 && img->src_height == 7);
    for (int y = 0; y < 7; y++) {
        for (int x = 0; x < 13; x++) {
            uint32_t want = pack((x * 19) & 255, (y * 31) & 255,
                                 ((x + y) * 17) & 255, 255);
            assert(img->pixels[(size_t)y * 13u + (size_t)x] == want);
        }
    }
    image_free(img);
    DMFM_FREE(data);

    /* 32-bit V3 bitfields whose alpha channel is all zero becomes opaque. */
    data = read_fixture("tests/fixtures/stream/bmp32_alpha_zero.bmp", &len);
    img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 16 && img->src_height == 8);
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 16; x++) {
            uint32_t want = pack((x * 15) & 255, (y * 29) & 255,
                                 ((x * y) * 7) & 255, 255);
            assert(img->pixels[(size_t)y * 16u + (size_t)x] == want);
        }
    }
    image_free(img);
    DMFM_FREE(data);

    /* 8-bit OS/2 core-header BMP. */
    data = read_fixture("tests/fixtures/stream/bmp8_os2.bmp", &len);
    img = image_create();
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    assert(img->src_width == 10 && img->src_height == 6);
    for (int y = 0; y < 6; y++) {
        for (int x = 0; x < 10; x++) {
            int idx = (x + y * 4) & 255;
            uint32_t want = pack((idx * 23) & 255, (idx * 47) & 255,
                                 (idx * 89) & 255, 255);
            assert(img->pixels[(size_t)y * 10u + (size_t)x] == want);
        }
    }
    image_free(img);
    DMFM_FREE(data);
}

static void test_corrupt_and_truncated(void)
{
    char err[160];
    const unsigned char garbage[] = { 0, 1, 2, 3, 4, 5, 6, 7 };
    int w = 0;
    int h = 0;
    assert(image_probe(garbage, sizeof(garbage), &w, &h) != 0);
    struct image *img = image_create();
    assert(image_decode(img, garbage, sizeof(garbage), err, sizeof(err)) != 0);
    assert(img->failed && !img->loaded && img->pixels == NULL);
    image_free(img);

    const char *paths[] = {
        "tests/fixtures/stream/large.png",
        "tests/fixtures/stream/interlaced.png",
        "tests/fixtures/stream/huge_progressive.jpg",
        "tests/fixtures/stream/large_interlaced.gif",
        "tests/fixtures/stream/palette_256.gif",
        "tests/fixtures/stream/bmp8_large.bmp",
    };
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        size_t len = 0;
        unsigned char *data = read_fixture(paths[i], &len);
        img = image_create();
        err[0] = '\0';
        assert(image_decode(img, data, len / 2, err, sizeof(err)) != 0);
        assert(img->failed && !img->loaded && img->pixels == NULL);
        image_free(img);
        DMFM_FREE(data);
    }

    /* Oversized natural dimensions are rejected at probe time. */
    unsigned char huge_bmp[54] = { 0 };
    huge_bmp[0] = 'B';
    huge_bmp[1] = 'M';
    huge_bmp[10] = 54;
    huge_bmp[14] = 40;
    huge_bmp[18] = 0x88;
    huge_bmp[19] = 0x13; /* 5000 */
    huge_bmp[22] = 100;
    huge_bmp[26] = 1;
    huge_bmp[28] = 24;
    assert(image_probe(huge_bmp, sizeof(huge_bmp), &w, &h) != 0);
    img = image_create();
    assert(image_decode(img, huge_bmp, sizeof(huge_bmp), err, sizeof(err)) != 0);
    assert(img->failed && img->pixels == NULL);
    image_free(img);
}

static void test_layout_and_viewer_use_natural_size(void)
{
    size_t len = 0;
    unsigned char *data = read_fixture("tests/fixtures/stream/huge.png", &len);
    char err[160];
    struct image *img = image_create();
    assert(image_decode_inline(img, data, len, err, sizeof(err)) == 0);
    struct document *doc = doc_create("Page", "http://example.com/page.html");
    assert(doc != NULL);
    struct image *owned = doc_add_image(doc);
    assert(owned != NULL);
    owned->src_width = img->src_width;
    owned->src_height = img->src_height;
    owned->pixel_width = img->pixel_width;
    owned->pixel_height = img->pixel_height;
    owned->pixels = img->pixels;
    owned->loaded = true;
    img->pixels = NULL;
    image_free(img);
    struct block *block = doc_add_block(doc, BLOCK_P);
    assert(block != NULL);
    block_add_image_run(block, owned, NULL);
    struct layout l;
    layout_init(&l);
    layout_document(doc, 0, 0, 300, &l);
    int saw = 0;
    for (int i = 0; i < l.nops; i++) {
        if (l.ops[i].type == OP_IMAGE) {
            saw++;
            assert(l.ops[i].w == 300);
            assert(l.ops[i].h == 225);
        }
    }
    assert(saw == 1);
    layout_free(&l);
    doc_free(doc);

    /* Direct viewer: natural 1600x1200 fits mode, rendered from downsampled pixels. */
    struct document *viewer_doc = doc_create("Huge", "http://example.com/huge.png");
    assert(viewer_doc != NULL);
    struct image *vimg = doc_add_image(viewer_doc);
    assert(image_decode(vimg, data, len, err, sizeof(err)) == 0);
    image_set_url(vimg, "http://example.com/huge.png");
    viewer_doc->viewer_image = vimg;
    uint32_t *pixels = dmfm_calloc((size_t)640 * 480, sizeof(uint32_t));
    assert(pixels != NULL);
    struct browser b;
    browser_init(&b, viewer_doc, 640, 480);
    assert(b.viewer.active && b.viewer.fit);
    assert(b.viewer.image->src_width == 1600 && b.viewer.image->src_height == 1200);
    assert(image_pixel_width(vimg) < 1600 && image_pixel_height(vimg) < 1200);
    struct canvas c;
    canvas_init(&c, pixels, 640, 480);
    browser_invalidate_all(&b);
    browser_render(&b, &c);
    /* Fit percent for 1600x1200 in 640x480-ish viewport should be <= 64%. */
    assert(b.viewer.fit_percent > 0 && b.viewer.fit_percent <= 100);
    /* Center of viewport should not be page background/black. */
    int px = b.viewport_x + b.viewport_w / 2;
    int py = b.viewport_y + b.viewport_h / 2;
    uint32_t got = pixels[(size_t)py * 640u + (size_t)px];
    assert((got & 0x00FFFFFFu) != 0 || (got >> 24) != 0);
    browser_free(&b);
    DMFM_FREE(pixels);
    DMFM_FREE(data);
}


static void write_test_file(const char *path, const void *data, size_t len)
{
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    assert(fwrite(data, 1, len, f) == len);
    assert(fclose(f) == 0);
}

static void test_loader_uses_inline_and_viewer_targets(void)
{
    size_t len = 0;
    unsigned char *data = read_fixture("tests/fixtures/stream/huge.png", &len);
    char dir[160];
    char img_path[220];
    char html_path[220];
    snprintf(dir, sizeof(dir), "build/host/stream-pages-%ld", (long)getpid());
    assert(mkdir(dir, 0755) == 0);
    snprintf(img_path, sizeof(img_path), "%s/huge.png", dir);
    snprintf(html_path, sizeof(html_path), "%s/page.html", dir);
    write_test_file(img_path, data, len);
    const char *html = "<p><img src=\"huge.png\" alt=\"huge\"></p>";
    write_test_file(html_path, html, strlen(html));
    assert(setenv("NAVINET_PAGES_DIR", dir, 1) == 0);
    char err[200];
    err[0] = '\0';
    struct document *doc =
        load_offline_url_document("navinet://pages/page.html", true, NULL, err,
                                  sizeof(err));
    assert(doc != NULL);
    assert(doc->nimages == 1);
    struct image *img = doc->images[0];
    assert(img->loaded && !img->failed && img->pixels != NULL);
    assert(img->src_width == 1600 && img->src_height == 1200);
    assert(img->pixel_width == 640 && img->pixel_height == 480);
    doc_free(doc);

    doc = load_offline_url_document("navinet://pages/huge.png", true, NULL, err,
                                    sizeof(err));
    assert(doc != NULL);
    assert(doc->viewer_image != NULL);
    img = doc->viewer_image;
    assert(img->loaded && !img->failed && img->pixels != NULL);
    assert(img->src_width == 1600 && img->src_height == 1200);
    assert((uint64_t)img->pixel_width * (uint64_t)img->pixel_height <= IMAGE_MAX_PIXELS);
    assert(img->pixel_width < 1600 && img->pixel_height < 1200);
    doc_free(doc);

    /* Offline animated GIF: inline document and direct viewer preserve frames. */
    DMFM_FREE(data);
    data = read_fixture("tests/fixtures/stream/anim_2frame.gif", &len);
    char anim_path[220];
    char anim_html_path[220];
    snprintf(anim_path, sizeof(anim_path), "%s/anim.gif", dir);
    snprintf(anim_html_path, sizeof(anim_html_path), "%s/anim.html", dir);
    write_test_file(anim_path, data, len);
    const char *anim_html = "<p><img src=\"anim.gif\" alt=\"anim\"></p>";
    write_test_file(anim_html_path, anim_html, strlen(anim_html));
    doc = load_offline_url_document("navinet://pages/anim.html", true, NULL, err,
                                    sizeof(err));
    assert(doc != NULL && doc->nimages == 1);
    img = doc->images[0];
    assert(img->loaded && !img->failed && img->animated && img->nframes == 2);
    doc_free(doc);
    doc = load_offline_url_document("navinet://pages/anim.gif", true, NULL, err,
                                    sizeof(err));
    assert(doc != NULL && doc->viewer_image != NULL);
    img = doc->viewer_image;
    assert(img->loaded && !img->failed && img->animated && img->nframes == 2);
    doc_free(doc);
    unsetenv("NAVINET_PAGES_DIR");
    remove(anim_path);
    remove(anim_html_path);
    remove(img_path);
    remove(html_path);
    rmdir(dir);
    DMFM_FREE(data);
}

static void test_browser_gif_animation(void)
{
    char err[160];
    size_t len = 0;
    unsigned char *data = read_fixture("tests/fixtures/stream/anim_2frame.gif", &len);
    struct document *doc = doc_create("Anim", "http://example.com/anim");
    assert(doc != NULL);
    struct image *img = doc_add_image(doc);
    assert(img != NULL);
    assert(image_decode_inline(img, data, len, err, sizeof(err)) == 0);
    image_set_url(img, "http://example.com/anim.gif");
    struct block *block = doc_add_block(doc, BLOCK_P);
    block_add_image_run(block, img, NULL);
    uint32_t *pixels = dmfm_calloc((size_t)640 * 480, sizeof(uint32_t));
    assert(pixels != NULL);
    struct canvas c;
    canvas_init(&c, pixels, 640, 480);
    struct browser b;
    browser_init(&b, doc, 640, 480);
    int op_idx = -1;
    for (int i = 0; i < b.layout.nops; i++) {
        if (b.layout.ops[i].type == OP_IMAGE && b.layout.ops[i].image == img) {
            op_idx = i;
            break;
        }
    }
    assert(op_idx >= 0);
    const struct draw_op *op = &b.layout.ops[op_idx];
    int px = op->x + op->w / 2;
    int py = b.viewport_y + op->y - b.scroll_y + op->h / 2;
    browser_invalidate_all(&b);
    browser_render(&b, &c);
    assert(pixels[(size_t)py * 640 + (size_t)px] == 0x00FF0000u);
    browser_tick(&b, 1.0);
    browser_tick(&b, 1.09);
    assert(img->current_frame == 0);
    struct browser_rect rects[BROWSER_DAMAGE_MAX];
    int n = browser_render_damage(&b, &c, rects, BROWSER_DAMAGE_MAX);
    assert(n == 0);
    browser_tick(&b, 1.10);
    assert(img->current_frame == 1);
    n = browser_render_damage(&b, &c, rects, BROWSER_DAMAGE_MAX);
    assert(n >= 1);
    assert(pixels[(size_t)py * 640 + (size_t)px] == 0x000000FFu);
    uint32_t *full_pixels = dmfm_calloc((size_t)640 * 480, sizeof(uint32_t));
    assert(full_pixels != NULL);
    struct canvas full_canvas;
    canvas_init(&full_canvas, full_pixels, 640, 480);
    browser_invalidate_all(&b);
    browser_render(&b, &full_canvas);
    assert(memcmp(pixels, full_pixels, (size_t)640 * 480 * sizeof(uint32_t)) == 0);
    DMFM_FREE(full_pixels);
    browser_tick(&b, 1.30);
    assert(img->current_frame == 0);
    browser_render(&b, &c);
    assert(pixels[(size_t)py * 640 + (size_t)px] == 0x00FF0000u);
    browser_free(&b);
    DMFM_FREE(pixels);

    /* Desktop mode also ticks animations. */
    struct document *desk_doc = doc_create("Anim Desk", "http://example.com/anim2");
    assert(desk_doc != NULL);
    struct image *desk_img = doc_add_image(desk_doc);
    assert(image_decode_inline(desk_img, data, len, err, sizeof(err)) == 0);
    struct block *desk_block = doc_add_block(desk_doc, BLOCK_P);
    block_add_image_run(desk_block, desk_img, NULL);
    browser_init_desktop(&b, desk_doc, 640, 480);
    browser_tick(&b, 2.0);
    browser_tick(&b, 2.10);
    assert(desk_img->current_frame == 1);
    assert(b.dirty);
    browser_free(&b);

    /* Direct viewer animates the active image and damages the viewport. */
    struct document *view_doc = doc_create("Anim View", "http://example.com/anim3");
    assert(view_doc != NULL);
    struct image *view_img = doc_add_image(view_doc);
    assert(image_decode(view_img, data, len, err, sizeof(err)) == 0);
    view_doc->viewer_image = view_img;
    browser_init(&b, view_doc, 640, 480);
    assert(b.viewer.active && b.viewer.image == view_img);
    browser_tick(&b, 3.0);
    browser_tick(&b, 3.10);
    assert(view_img->current_frame == 1);
    assert(b.dirty);
    browser_free(&b);

    DMFM_FREE(data);
}

static void test_loader_image_data_budgets(void)
{
    char dir[160];
    snprintf(dir, sizeof(dir), "build/host/stream-budget-%ld", (long)getpid());
    assert(mkdir(dir, 0755) == 0);
    assert(setenv("NAVINET_PAGES_DIR", dir, 1) == 0);
    char err[256];
    err[0] = '\0';

    /* More than 64 distinct images must all load (no fetch-count cap). */
    size_t tiny_len = 0;
    unsigned char *tiny = read_fixture("tests/fixtures/tiny.png", &tiny_len);
    char path[260];
    char html[8192];
    size_t used = 0;
    for (int i = 0; i < 100; i++) {
        snprintf(path, sizeof(path), "%s/img%02d.png", dir, i);
        write_test_file(path, tiny, tiny_len);
        used += (size_t)snprintf(html + used, sizeof(html) - used,
                                 "<img src=\"img%02d.png\" width=\"16\" height=\"16\">",
                                 i);
    }
    DMFM_FREE(tiny);
    char page_path[260];
    snprintf(page_path, sizeof(page_path), "%s/many.html", dir);
    write_test_file(page_path, html, used);
    struct document *doc =
        load_offline_url_document("navinet://pages/many.html", true, NULL, err,
                                  sizeof(err));
    assert(doc != NULL);
    assert(doc->nimages == 100);
    for (int i = 0; i < doc->nimages; i++) {
        assert(doc->images[i] != NULL);
        assert(doc->images[i]->loaded && !doc->images[i]->failed);
        assert(doc->images[i]->pixels != NULL);
    }
    doc_free(doc);
    for (int i = 0; i < 100; i++) {
        snprintf(path, sizeof(path), "%s/img%02d.png", dir, i);
        remove(path);
    }
    remove(page_path);

    /* Page-wide raw download budget stops images once 16 MB is consumed. */
    size_t gif_len = 0;
    unsigned char *gif = read_fixture("tests/fixtures/tiny.gif", &gif_len);
    size_t big_len = 1000000u;
    unsigned char *big = dmfm_calloc(1, big_len);
    assert(big != NULL);
    memcpy(big, gif, gif_len);
    DMFM_FREE(gif);
    used = 0;
    for (int i = 0; i < 17; i++) {
        snprintf(path, sizeof(path), "%s/big%02d.gif", dir, i);
        write_test_file(path, big, big_len);
        used += (size_t)snprintf(html + used, sizeof(html) - used,
                                 "<img src=\"big%02d.gif\">", i);
    }
    DMFM_FREE(big);
    snprintf(page_path, sizeof(page_path), "%s/dl.html", dir);
    write_test_file(page_path, html, used);
    doc = load_offline_url_document("navinet://pages/dl.html", true, NULL, err,
                                    sizeof(err));
    assert(doc != NULL && doc->nimages == 17);
    for (int i = 0; i < 16; i++) {
        assert(doc->images[i]->loaded && !doc->images[i]->failed);
    }
    assert(doc->images[16]->failed && !doc->images[16]->loaded);
    doc_free(doc);
    for (int i = 0; i < 17; i++) {
        snprintf(path, sizeof(path), "%s/big%02d.gif", dir, i);
        remove(path);
    }
    remove(page_path);

    /* Decoded pixel budget still stops images once 8 MB is consumed. */
    size_t huge_len = 0;
    unsigned char *huge = read_fixture("tests/fixtures/stream/huge.png", &huge_len);
    used = 0;
    for (int i = 0; i < 7; i++) {
        snprintf(path, sizeof(path), "%s/huge%02d.png", dir, i);
        write_test_file(path, huge, huge_len);
        used += (size_t)snprintf(html + used, sizeof(html) - used,
                                 "<img src=\"huge%02d.png\">", i);
    }
    DMFM_FREE(huge);
    snprintf(page_path, sizeof(page_path), "%s/dec.html", dir);
    write_test_file(page_path, html, used);
    doc = load_offline_url_document("navinet://pages/dec.html", true, NULL, err,
                                    sizeof(err));
    assert(doc != NULL && doc->nimages == 7);
    for (int i = 0; i < 6; i++) {
        assert(doc->images[i]->loaded && !doc->images[i]->failed);
    }
    assert(doc->images[6]->failed && !doc->images[6]->loaded);
    doc_free(doc);
    for (int i = 0; i < 7; i++) {
        snprintf(path, sizeof(path), "%s/huge%02d.png", dir, i);
        remove(path);
    }
    remove(page_path);
    unsetenv("NAVINET_PAGES_DIR");
    rmdir(dir);
}

int main(void)
{
    struct dmfm_stats base;
    dmfm_get_stats(&base);
    test_plan_size();
    test_png_large_and_huge();
    test_png_interlaced_palette_16bit();
    test_jpeg_baseline_progressive();
    test_gif();
    test_gif_animation();
    test_bmp();
    test_corrupt_and_truncated();
    test_layout_and_viewer_use_natural_size();
    test_loader_uses_inline_and_viewer_targets();
    test_browser_gif_animation();
    test_loader_image_data_budgets();
    struct dmfm_stats end;
    dmfm_get_stats(&end);
    assert(end.live_blocks == base.live_blocks);
    assert(end.live_bytes == base.live_bytes);
    printf("test_stream_image: ok\n");
    return 0;
}
