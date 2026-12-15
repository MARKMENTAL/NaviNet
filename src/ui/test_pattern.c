#include "ui/test_pattern.h"

#include "ui/pointer.h"

#include <stdio.h>

#define TP_BG 0x000e1620u
#define TP_PANEL 0x0016324au
#define TP_PANEL_DARK 0x000b1f33u
#define TP_TEXT 0x00f2f5f7u
#define TP_DIM 0x009fb3c8u
#define TP_ACCENT 0x0033c3d8u
#define TP_RED 0x00e04444u
#define TP_GREEN 0x0033cc66u
#define TP_BLUE 0x004a7fd6u
#define TP_YELLOW 0x00f0c040u
#define TP_WHITE 0x00ffffffu

static void draw_color_bars(struct canvas *c)
{
    static const uint32_t colors[] = {
        TP_WHITE, 0x00ffff00u, 0x0000ffffu, 0x0000ff00u,
        0x00ff00ffu, 0x00ff0000u, 0x000000ffu, 0x00000000u,
    };
    static const char *labels[] = {"W", "Y", "C", "G", "M", "R", "B", "K"};

    const int bar_w = c->width / 8;
    for (int i = 0; i < 8; i++) {
        int x = i * bar_w;
        int w = (i == 7) ? c->width - x : bar_w;
        canvas_fill_rect(c, x, 36, w, 80, colors[i]);
        canvas_text(c, x + bar_w / 2 - 4, 120, labels[i], TP_DIM);
    }

    for (int i = 0; i < 32; i++) {
        unsigned v = (unsigned)(i * 255 / 31);
        uint32_t gray = (v << 16) | (v << 8) | v;
        canvas_fill_rect(c, i * 20, 142, 20, 10, gray);
    }
    canvas_rect(c, 0, 142, c->width, 10, TP_PANEL_DARK);
}

static void draw_checker(struct canvas *c, int x, int y, int w, int h)
{
    const int cell = 8;
    for (int py = 0; py < h; py += cell) {
        for (int px = 0; px < w; px += cell) {
            uint32_t color = (((px / cell) + (py / cell)) & 1) ? 0x00204060u : 0x00102030u;
            canvas_fill_rect(c, x + px, y + py, cell, cell, color);
        }
    }
    canvas_rect(c, x, y, w, h, TP_PANEL);
    for (int i = 0; i < w && i < h; i++) {
        canvas_pixel(c, x + i, y + i, TP_ACCENT);
    }
}

void test_pattern_render(struct canvas *c, const struct test_pattern *tp)
{
    canvas_clear(c, TP_BG);

    canvas_fill_rect(c, 0, 0, c->width, 28, TP_PANEL);
    canvas_fill_rect(c, 0, c->height - 24, c->width, 24, TP_PANEL);

    draw_color_bars(c);

    canvas_text_scaled(c, 24, 168, "F", 4, TP_TEXT);
    canvas_text(c, 80, 168, "This F must read normally.", TP_TEXT);
    canvas_text(c, 80, 188, "If it is mirrored or upside down,", TP_DIM);
    canvas_text(c, 80, 208, "the 180-degree blit is wrong.", TP_DIM);

    char buf[128];
    snprintf(buf, sizeof(buf), "%dx%d  %dbpp  stride %d", tp->fb_width, tp->fb_height,
             tp->fb_bpp, tp->fb_stride);
    canvas_text(c, 24, 248, "framebuffer:", TP_DIM);
    canvas_text(c, 140, 248, buf, TP_TEXT);

    snprintf(buf, sizeof(buf), "%s  (START toggles)", tp->rotate ? "180 degrees" : "0 degrees");
    canvas_text(c, 24, 268, "rotation:", TP_DIM);
    canvas_text(c, 140, 268, buf, tp->rotate ? TP_GREEN : TP_YELLOW);

    canvas_text(c, 24, 288, "last key:", TP_DIM);
    canvas_text(c, 140, 288, tp->last_key, TP_ACCENT);

    snprintf(buf, sizeof(buf), "fps: %.1f   input: %s", tp->fps,
             tp->have_input ? tp->input_name : "not available");
    canvas_text(c, 24, 308, buf, TP_DIM);

    draw_checker(c, 24, 336, 160, 64);
    canvas_text(c, 200, 336, "checker + diagonal:", TP_DIM);
    canvas_text(c, 200, 356, "clipping and pixel order", TP_DIM);
    canvas_text(c, 200, 376, "1px lines stay crisp", TP_DIM);

    ui_pointer_draw(c, 500, 300);

    if (tp->message[0] != '\0') {
        canvas_text(c, 8, c->height - 42, tp->message, TP_ACCENT);
    }

    const int m = 22;
    canvas_fill_rect(c, 0, 0, m, m, TP_RED);
    canvas_fill_rect(c, c->width - m, 0, m, m, TP_GREEN);
    canvas_fill_rect(c, 0, c->height - m, m, m, TP_BLUE);
    canvas_fill_rect(c, c->width - m, c->height - m, m, m, TP_YELLOW);
    canvas_text(c, 3, 3, "TL", TP_WHITE);
    canvas_text(c, c->width - m + 3, 3, "TR", TP_WHITE);
    canvas_text(c, 3, c->height - m + 3, "BL", TP_WHITE);
    canvas_text(c, c->width - m + 3, c->height - m + 3, "BR", TP_WHITE);

    canvas_text(c, 30, 6, "NaviNet M0 - framebuffer & input bring-up", TP_TEXT);
    char fb_info[32];
    snprintf(fb_info, sizeof(fb_info), "%dx%d %dbpp", tp->fb_width, tp->fb_height, tp->fb_bpp);
    canvas_text(c, c->width - 30 - canvas_text_width(fb_info, 1), 6, fb_info, TP_ACCENT);
    const char *hint = "MENU quit    SELECT screenshot    START rotate";
    canvas_text(c, (c->width - canvas_text_width(hint, 1)) / 2, c->height - 19, hint, TP_TEXT);

    canvas_rect(c, 0, 0, c->width, c->height, TP_PANEL);
}
