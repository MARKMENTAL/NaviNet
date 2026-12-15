#include "canvas/canvas.h"
#include "canvas/ppm.h"
#include "platform/fb.h"
#include "platform/input.h"
#include "platform/log.h"

#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifndef NAVINET_VERSION
#define NAVINET_VERSION "dev"
#endif

#define C_BG 0x000e1620u
#define C_PANEL 0x0016324au
#define C_PANEL_DARK 0x000b1f33u
#define C_TEXT 0x00f2f5f7u
#define C_DIM 0x009fb3c8u
#define C_ACCENT 0x0033c3d8u
#define C_RED 0x00e04444u
#define C_GREEN 0x0033cc66u
#define C_BLUE 0x004a7fd6u
#define C_YELLOW 0x00f0c040u
#define C_BLACK 0x00000000u
#define C_WHITE 0x00ffffffu

static volatile sig_atomic_t g_stop = 0;

struct app {
    struct fb fb;
    struct input input;
    bool have_input;
    bool running;
    bool dirty;
    bool autoshot;
    bool rotate;
    const char *shot_path;
    char last_key[64];
    char message[128];
    double fps;
    int frames_since_fps;
    double fps_started;
};

static double now_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1000000000.0;
}

static void sleep_ms(int ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
}

static void on_signal(int signo)
{
    (void)signo;
    g_stop = 1;
}

static void draw_pointer(struct canvas *c, int x, int y)
{
    static const char *arrow[] = {
        "X          ",
        "XX         ",
        "X#X        ",
        "X##X       ",
        "X###X      ",
        "X####X     ",
        "X#####X    ",
        "X######X   ",
        "X#######X  ",
        "X####XXXX  ",
        "X##X#X     ",
        "X#X X#X    ",
        "XX  X#X    ",
        "X    X#X   ",
        "     X#X   ",
        "      XX   ",
    };
    for (int row = 0; row < 16; row++) {
        for (int col = 0; col < 11; col++) {
            char ch = arrow[row][col];
            if (ch == 'X') {
                canvas_pixel(c, x + col, y + row, C_BLACK);
            } else if (ch == '#') {
                canvas_pixel(c, x + col, y + row, C_WHITE);
            }
        }
    }
}

static void draw_color_bars(struct canvas *c)
{
    static const uint32_t colors[] = {
        C_WHITE, 0x00ffff00u, 0x0000ffffu, 0x0000ff00u,
        0x00ff00ffu, 0x00ff0000u, 0x000000ffu, C_BLACK,
    };
    static const char *labels[] = {"W", "Y", "C", "G", "M", "R", "B", "K"};

    const int bar_w = c->width / 8;
    for (int i = 0; i < 8; i++) {
        int x = i * bar_w;
        int w = (i == 7) ? c->width - x : bar_w;
        canvas_fill_rect(c, x, 36, w, 80, colors[i]);
        canvas_text(c, x + bar_w / 2 - 4, 120, labels[i], C_DIM);
    }

    /* 32-step grayscale ramp. */
    for (int i = 0; i < 32; i++) {
        unsigned v = (unsigned)(i * 255 / 31);
        uint32_t gray = (v << 16) | (v << 8) | v;
        canvas_fill_rect(c, i * 20, 142, 20, 10, gray);
    }
    canvas_rect(c, 0, 142, c->width, 10, C_PANEL_DARK);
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
    canvas_rect(c, x, y, w, h, C_PANEL);
    for (int i = 0; i < w && i < h; i++) {
        canvas_pixel(c, x + i, y + i, C_ACCENT);
    }
}

static void render_test_screen(struct app *app)
{
    struct canvas c;
    canvas_init(&c, app->fb.back, app->fb.width, app->fb.height);

    canvas_clear(&c, C_BG);

    /* Panels. Corner markers are painted over them at the end. */
    canvas_fill_rect(&c, 0, 0, c.width, 28, C_PANEL);
    canvas_fill_rect(&c, 0, c.height - 24, c.width, 24, C_PANEL);

    draw_color_bars(&c);

    /* Asymmetric glyph: a mirrored/upside-down blit is immediately obvious. */
    canvas_text_scaled(&c, 24, 168, "F", 4, C_TEXT);
    canvas_text(&c, 80, 168, "This F must read normally.", C_TEXT);
    canvas_text(&c, 80, 188, "If it is mirrored or upside down,", C_DIM);
    canvas_text(&c, 80, 208, "the 180-degree blit is wrong.", C_DIM);

    char buf[128];
    snprintf(buf, sizeof(buf), "%dx%d  %dbpp  stride %d", app->fb.width, app->fb.height,
             app->fb.bpp, app->fb.stride_bytes);
    canvas_text(&c, 24, 248, "framebuffer:", C_DIM);
    canvas_text(&c, 140, 248, buf, C_TEXT);

    snprintf(buf, sizeof(buf), "%s  (START toggles)", app->rotate ? "180 degrees" : "0 degrees");
    canvas_text(&c, 24, 268, "rotation:", C_DIM);
    canvas_text(&c, 140, 268, buf, app->rotate ? C_GREEN : C_YELLOW);

    canvas_text(&c, 24, 288, "last key:", C_DIM);
    canvas_text(&c, 140, 288, app->last_key, C_ACCENT);

    snprintf(buf, sizeof(buf), "fps: %.1f   input: %s", app->fps,
             app->have_input ? app->input.name : "not available");
    canvas_text(&c, 24, 308, buf, C_DIM);

    draw_checker(&c, 24, 336, 160, 64);
    canvas_text(&c, 200, 336, "checker + diagonal:", C_DIM);
    canvas_text(&c, 200, 356, "clipping and pixel order", C_DIM);
    canvas_text(&c, 200, 376, "1px lines stay crisp", C_DIM);

    draw_pointer(&c, 500, 300);

    if (app->message[0] != '\0') {
        canvas_text(&c, 8, c.height - 42, app->message, C_ACCENT);
    }

    /* Corner markers: color + label identify each corner, so rotation and
       mirroring errors are obvious. */
    const int m = 22;
    canvas_fill_rect(&c, 0, 0, m, m, C_RED);
    canvas_fill_rect(&c, c.width - m, 0, m, m, C_GREEN);
    canvas_fill_rect(&c, 0, c.height - m, m, m, C_BLUE);
    canvas_fill_rect(&c, c.width - m, c.height - m, m, m, C_YELLOW);
    canvas_text(&c, 3, 3, "TL", C_WHITE);
    canvas_text(&c, c.width - m + 3, 3, "TR", C_WHITE);
    canvas_text(&c, 3, c.height - m + 3, "BL", C_WHITE);
    canvas_text(&c, c.width - m + 3, c.height - m + 3, "BR", C_WHITE);

    /* Header and footer text sit inset from the markers. */
    canvas_text(&c, 30, 6, "NaviNet M0 - framebuffer & input bring-up", C_TEXT);
    char fb_info[32];
    snprintf(fb_info, sizeof(fb_info), "%dx%d %dbpp", app->fb.width, app->fb.height, app->fb.bpp);
    canvas_text(&c, c.width - 30 - canvas_text_width(fb_info, 1), 6, fb_info, C_ACCENT);
    const char *hint = "MENU quit    SELECT screenshot    START rotate";
    canvas_text(&c, (c.width - canvas_text_width(hint, 1)) / 2, c.height - 19, hint, C_TEXT);

    canvas_rect(&c, 0, 0, c.width, c.height, C_PANEL);
}

static void save_screenshot(struct app *app, const char *reason)
{
    if (ppm_write(app->shot_path, app->fb.back, app->fb.width, app->fb.height) == 0) {
        snprintf(app->message, sizeof(app->message), "%s: saved %s", reason, app->shot_path);
    } else {
        snprintf(app->message, sizeof(app->message), "%s: screenshot failed", reason);
    }
}

static void handle_key(struct app *app, const struct key_event *ev)
{
    if (!ev->pressed) {
        return;
    }
    snprintf(app->last_key, sizeof(app->last_key), "%s (code %d)",
             key_name(ev->key), ev->code);
    app->dirty = true;

    switch (ev->key) {
    case NK_MENU:
        app->running = false;
        break;
    case NK_SELECT:
        save_screenshot(app, "SELECT");
        break;
    case NK_START:
        app->rotate = !app->rotate;
        app->fb.rotate = app->rotate;
        snprintf(app->message, sizeof(app->message), "rotation: %s",
                 app->rotate ? "180 degrees" : "0 degrees");
        break;
    default:
        break;
    }
}

static void usage(const char *argv0)
{
    printf("NaviNet %s\n", NAVINET_VERSION);
    printf("usage: %s [options]\n", argv0);
    printf("  --fb PATH        framebuffer device (default /dev/fb0, env NAVINET_FB)\n");
    printf("  --input PATH     input device (default /dev/input/event0, env NAVINET_INPUT)\n");
    printf("  --shot PATH      screenshot path (default data/shot.ppm, env NAVINET_SHOT)\n");
    printf("  --autoshot       render one frame, save it, and exit\n");
    printf("  --no-rotate      do not rotate the blit by 180 degrees\n");
    printf("  --version        print version and exit\n");
    printf("  --help           this text\n");
}

int main(int argc, char **argv)
{
    struct app app;
    memset(&app, 0, sizeof(app));
    app.running = true;
    app.dirty = true;
    app.rotate = true;
    app.fps = 0.0;
    app.shot_path = "data/shot.ppm";
    snprintf(app.last_key, sizeof(app.last_key), "--");
    snprintf(app.message, sizeof(app.message), "waiting for input");

    const char *fb_path = getenv("NAVINET_FB");
    const char *in_path = getenv("NAVINET_INPUT");
    if (fb_path == NULL || fb_path[0] == '\0') {
        fb_path = "/dev/fb0";
    }
    if (in_path == NULL || in_path[0] == '\0') {
        in_path = "/dev/input/event0";
    }
    const char *shot_env = getenv("NAVINET_SHOT");
    if (shot_env != NULL && shot_env[0] != '\0') {
        app.shot_path = shot_env;
    }
    const char *rotate_env = getenv("NAVINET_ROTATE");
    if (rotate_env != NULL && strcmp(rotate_env, "0") == 0) {
        app.rotate = false;
    }
    const char *auto_env = getenv("NAVINET_AUTOSHOT");
    if (auto_env != NULL && auto_env[0] != '\0' && strcmp(auto_env, "0") != 0) {
        app.autoshot = true;
    }

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--version") == 0) {
            printf("NaviNet %s\n", NAVINET_VERSION);
            return 0;
        } else if (strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else if (strcmp(argv[i], "--fb") == 0 && i + 1 < argc) {
            fb_path = argv[++i];
        } else if (strcmp(argv[i], "--input") == 0 && i + 1 < argc) {
            in_path = argv[++i];
        } else if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc) {
            app.shot_path = argv[++i];
        } else if (strcmp(argv[i], "--autoshot") == 0) {
            app.autoshot = true;
        } else if (strcmp(argv[i], "--no-rotate") == 0) {
            app.rotate = false;
        } else {
            fprintf(stderr, "unknown argument: %s\n", argv[i]);
            usage(argv[0]);
            return 2;
        }
    }

    log_info("NaviNet %s starting", NAVINET_VERSION);
    if (fb_open(&app.fb, fb_path, app.rotate) != 0) {
        return 1;
    }

    if (app.autoshot) {
        log_info("autoshot mode: input disabled");
    } else if (input_open(&app.input, in_path) == 0) {
        app.have_input = true;
    } else {
        log_info("continuing without input device");
    }

    if (app.autoshot) {
        render_test_screen(&app);
        fb_present_all(&app.fb);
        sleep_ms(120);
        save_screenshot(&app, "autoshot");
        app.running = false;
    } else {
        signal(SIGINT, on_signal);
        signal(SIGTERM, on_signal);
        signal(SIGHUP, on_signal);

        app.fps_started = now_seconds();
        double next_frame = app.fps_started;
        while (app.running && !g_stop) {
            struct key_event ev;
            int got;
            while ((got = input_read(&app.input, &ev)) == 1) {
                handle_key(&app, &ev);
            }
            if (got < 0) {
                log_error("input device error, closing it");
                input_close(&app.input);
                app.have_input = false;
            }

            double now = now_seconds();
            if (now - app.fps_started >= 0.5) {
                app.fps = (double)app.frames_since_fps / (now - app.fps_started);
                app.frames_since_fps = 0;
                app.fps_started = now;
                app.dirty = true;
            }

            render_test_screen(&app);
            fb_present_all(&app.fb);
            app.frames_since_fps++;
            app.dirty = false;

            next_frame += 1.0 / 30.0;
            double remaining = next_frame - now_seconds();
            if (remaining > 0.0) {
                sleep_ms((int)(remaining * 1000.0));
            } else if (remaining < -0.25) {
                next_frame = now_seconds();
            }
        }
    }

    input_close(&app.input);
    fb_close(&app.fb);
    log_info("NaviNet stopped");
    return 0;
}
