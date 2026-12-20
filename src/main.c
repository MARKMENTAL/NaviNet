#include "platform/dmfm.h"
#include "canvas/canvas.h"
#include "canvas/ppm.h"
#include "net/http.h"
#include "net/loader.h"
#include "net/offline_pages.h"
#include "net/url.h"
#include "platform/fb.h"
#include "platform/input.h"
#include "platform/log.h"
#include "platform/stackless.h"
#include "ui/browser.h"
#include "ui/playground.h"
#include "ui/start_page.h"
#include "ui/test_pattern.h"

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

static volatile sig_atomic_t g_stop = 0;

struct app {
    struct fb fb;
    struct input input;
    bool have_input;
    bool running;
    bool autoshot;
    bool test_pattern;
    const char *shot_path;
    struct test_pattern tp;
    int frames;
    double fps_started;
    int initial_scroll;
    const char *start_url;
    bool insecure;
    int timeout_ms;
    struct net_ctx *net;
    struct page_load_job *page_job;
    struct download_job *download_job;
    bool initial_scroll_pending;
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

static void usage(const char *argv0)
{
    printf("NaviNet %s\n", NAVINET_VERSION);
    printf("usage: %s [options]\n", argv0);
    printf("  --fb PATH        framebuffer device (default /dev/fb0, env NAVINET_FB)\n");
    printf("  --input PATH     input device (default /dev/input/event0, env NAVINET_INPUT)\n");
    printf("  --shot PATH      screenshot path (default data/shot.ppm, env NAVINET_SHOT)\n");
    printf("  --autoshot       render one frame, save it, and exit\n");
    printf("  --scroll N       initial scroll offset in pixels (env NAVINET_SCROLL)\n");
    printf("  --url URL        load URL at startup (env NAVINET_URL)\n");
  printf("  --timeout MS     network request timeout in ms (default 180000, env NAVINET_TIMEOUT_MS)\n");
    printf("  --insecure       skip TLS certificate verification (debug only)\n");
    printf("  --test-pattern   show the M0 diagnostic screen instead of the demo page\n");
    printf("  --no-rotate      do not rotate the blit by 180 degrees\n");
    printf("  --version        print version and exit\n");
    printf("  --help           this text\n");
}

static int save_screenshot(struct app *app, const char *reason)
{
    int rc = ppm_write(app->shot_path, app->fb.back, app->fb.width, app->fb.height);
    if (rc == 0) {
        snprintf(app->tp.message, sizeof(app->tp.message), "%s: saved %s",
                 reason, app->shot_path);
    } else {
        snprintf(app->tp.message, sizeof(app->tp.message), "%s: screenshot failed",
                 reason);
    }
    return rc;
}

static void update_fps(struct app *app, double now)
{
    if (now - app->fps_started >= 0.5) {
        app->tp.fps = (double)app->frames / (now - app->fps_started);
        app->frames = 0;
        app->fps_started = now;
    }
}

static void run_test_pattern(struct app *app)
{
    app->tp.fb_width = app->fb.width;
    app->tp.fb_height = app->fb.height;
    app->tp.fb_bpp = app->fb.bpp;
    app->tp.fb_stride = app->fb.stride_bytes;
    app->tp.rotate = app->fb.rotate;
    app->tp.have_input = app->have_input;
    app->tp.input_name = app->have_input ? app->input.name : "not available";
    snprintf(app->tp.last_key, sizeof(app->tp.last_key), "--");
    snprintf(app->tp.message, sizeof(app->tp.message), "waiting for input");

    struct canvas c;
    canvas_init(&c, app->fb.back, app->fb.width, app->fb.height);

    if (app->autoshot) {
        test_pattern_render(&c, &app->tp);
        fb_present_all(&app->fb);
        sleep_ms(120);
        save_screenshot(app, "autoshot");
        return;
    }

    app->fps_started = now_seconds();
    double next_frame = app->fps_started;
    while (app->running && !g_stop) {
        struct key_event ev;
        int got;
        while ((got = input_read(&app->input, &ev)) == 1) {
            if (!ev.pressed) {
                continue;
            }
            snprintf(app->tp.last_key, sizeof(app->tp.last_key), "%s (code %d)",
                     key_name(ev.key), ev.code);
            switch (ev.key) {
            case NK_MENU:
                app->running = false;
                break;
            case NK_SELECT:
                save_screenshot(app, "SELECT");
                break;
            case NK_START:
                app->tp.rotate = !app->tp.rotate;
                app->fb.rotate = app->tp.rotate;
                snprintf(app->tp.message, sizeof(app->tp.message), "rotation: %s",
                         app->tp.rotate ? "180 degrees" : "0 degrees");
                break;
            default:
                break;
            }
        }
        if (got < 0) {
            log_error("input device error, closing it");
            input_close(&app->input);
            app->have_input = false;
            app->tp.have_input = false;
            app->tp.input_name = "not available";
        }

        double now = now_seconds();
        update_fps(app, now);
        test_pattern_render(&c, &app->tp);
        fb_present_all(&app->fb);
        app->frames++;

        next_frame += 1.0 / 30.0;
        double remaining = next_frame - now_seconds();
        if (remaining > 0.0) {
            sleep_ms((int)(remaining * 1000.0));
        } else if (remaining < -0.25) {
            next_frame = now_seconds();
        }
    }
}

static const char *find_ca_bundle(void)
{
    const char *env = getenv("NAVINET_CA_BUNDLE");
    if (env != NULL && env[0] != '\0') {
        return env;
    }
    if (access("res/cacert.pem", R_OK) == 0) {
        return "res/cacert.pem";
    }
    if (access("app/res/cacert.pem", R_OK) == 0) {
        return "app/res/cacert.pem";
    }
    return NULL;
}

static void render_browser(struct app *app, struct browser *b, struct canvas *c)
{
    struct browser_rect rects[BROWSER_DAMAGE_MAX];
    int count = browser_render_damage(b, c, rects, BROWSER_DAMAGE_MAX);
    for (int i = 0; i < count; i++) {
        fb_present_rect(&app->fb, rects[i].x, rects[i].y, rects[i].w, rects[i].h);
    }
}

static bool ensure_net(struct app *app)
{
    if (app->net == NULL) {
        app->net = net_init(find_ca_bundle(), app->timeout_ms, app->insecure);
    }
    return app->net != NULL;
}

static int64_t monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + (int64_t)(ts.tv_nsec / 1000000L);
}

static void cancel_active_job(struct app *app)
{
    if (app->page_job != NULL) {
        page_load_job_free(app->page_job);
        app->page_job = NULL;
    }
    if (app->download_job != NULL) {
        download_job_free(app->download_job);
        app->download_job = NULL;
    }
}

static const struct sl_task *active_wait_task(const struct app *app)
{
    if (app->page_job != NULL) {
        return page_load_job_task(app->page_job);
    }
    if (app->download_job != NULL) {
        return download_job_task(app->download_job);
    }
    return NULL;
}

static void start_page_load_into_browser(struct app *app, struct browser *b,
                                         const char *input,
                                         const struct browser_request *request)
{
    cancel_active_job(app);
    browser_set_activity(b, BROWSER_ACTIVITY_NONE, NULL, now_seconds());
    bool is_post = request != NULL && request->method == BROWSER_METHOD_POST;
    char err[256];
    err[0] = '\0';
    struct url u;
    int parse_rc = is_post ? url_parse_absolute(input, &u, err, sizeof(err))
                           : url_normalize_input(input, &u, err, sizeof(err));
    if (parse_rc != 0) {
        browser_commit_document(b, error_document(input, err));
        return;
    }
    char absolute[URL_MAX];
    if (url_to_string(&u, absolute, sizeof(absolute)) != 0) {
        browser_commit_document(b, error_document(input, "URL is too long"));
        return;
    }
    if (strcmp(u.scheme, "navinet") == 0) {
        if (is_post) {
            browser_commit_document(b, error_document(absolute,
                                                      "Offline pages do not support POST"));
            return;
        }
        if (strcmp(u.host, "start") == 0 || u.host[0] == '\0') {
            browser_commit_document(b, start_page_document());
        } else if (strcmp(u.host, "playground") == 0) {
            const char *query = strchr(u.path, '?');
            browser_commit_document(b, playground_page_document(query != NULL ? query + 1 : ""));
        } else if (strcmp(u.host, "pages") == 0) {
            struct document *doc = load_offline_url_document(
                absolute, browser_images_enabled(b), app->net, err, sizeof(err));
            if (doc == NULL) {
                doc = error_document(absolute, err[0] != '\0' ? err : "Offline page error");
            }
            browser_commit_document(b, doc);
        } else {
            browser_commit_document(b, error_document(absolute, "Unknown internal page"));
        }
        return;
    }
    if (!url_is_http(&u)) {
        char message[200];
        snprintf(message, sizeof(message), "Unsupported URL scheme: %s", u.scheme);
        browser_commit_document(b, error_document(absolute, message));
        return;
    }
    if (!ensure_net(app)) {
        browser_commit_document(b, error_document(absolute, "Network is not available"));
        return;
    }

    struct load_request lr;
    dmfm_memset(&lr, 0, sizeof(lr));
    lr.method = HTTP_METHOD_GET;
    if (is_post) {
        lr.method = HTTP_METHOD_POST;
        lr.content_type = "application/x-www-form-urlencoded";
        lr.body = request->body;
        lr.body_len = request->body_len;
    }
    struct page_load_job *job = page_load_job_start(
        app->net, absolute, &lr, browser_images_enabled(b), err, sizeof(err));
    if (job == NULL) {
        browser_commit_document(b,
                                error_document(absolute, err[0] != '\0' ? err : "out of memory"));
        return;
    }

    const char *loading_message = is_post ? "Submitting form..." : "Fetching page...";
    struct document *loading = message_document(absolute, "Loading", loading_message);
    if (loading != NULL) {
        browser_load_document(b, loading);
    }
    app->page_job = job;
    browser_set_activity(b, BROWSER_ACTIVITY_LOADING,
                         "Loading... SEL+START stop", now_seconds());
}

static void start_download(struct app *app, struct browser *b, const char *url,
                           double now)
{
    cancel_active_job(app);
    browser_set_activity(b, BROWSER_ACTIVITY_NONE, NULL, now);
    if (!ensure_net(app)) {
        browser_show_status(b, now, "Download failed: network is not available");
        return;
    }
    char err[256];
    err[0] = '\0';
    struct download_job *job = download_job_start(app->net, url, err, sizeof(err));
    if (job == NULL) {
        char status[256];
        snprintf(status, sizeof(status), "Download failed: %.200s",
                 err[0] != '\0' ? err : "unknown error");
        browser_show_status(b, now, status);
        return;
    }
    app->download_job = job;
    browser_set_activity(b, BROWSER_ACTIVITY_DOWNLOADING,
                         "Downloading... SEL+START cancel", now);
    browser_show_status(b, now, "Downloading...");
}

static void stop_active_job(struct app *app, struct browser *b, double now)
{
    if (app->page_job != NULL) {
        char url[URL_MAX];
        snprintf(url, sizeof(url), "%s", page_load_job_url(app->page_job));
        page_load_job_free(app->page_job);
        app->page_job = NULL;
        browser_set_activity(b, BROWSER_ACTIVITY_NONE, NULL, now);
        struct document *doc = message_document(
            url, "Loading stopped",
            "Press START to retry, or Y to enter another address.");
        if (doc != NULL) {
            browser_commit_document(b, doc);
        } else {
            browser_show_status(b, now, "Out of memory");
        }
        return;
    }
    if (app->download_job != NULL) {
        download_job_free(app->download_job);
        app->download_job = NULL;
        browser_set_activity(b, BROWSER_ACTIVITY_NONE, NULL, now);
        browser_show_status(b, now, "Download cancelled");
        return;
    }
    browser_set_activity(b, BROWSER_ACTIVITY_NONE, NULL, now);
}

/* Returns true when a foreground job reached a terminal state. */
static bool step_active_job(struct app *app, struct browser *b, double now)
{
    if (app->page_job != NULL) {
        struct page_load_job *job = app->page_job;
        int rc = page_load_job_step(job, 4);
        if (rc == SL_PENDING) {
            return false;
        }
        char url[URL_MAX];
        snprintf(url, sizeof(url), "%s", page_load_job_url(job));
        char err[256];
        err[0] = '\0';
        struct document *doc = NULL;
        int take_rc = page_load_job_take(job, &doc, err, sizeof(err));
        page_load_job_free(job);
        app->page_job = NULL;
        browser_set_activity(b, BROWSER_ACTIVITY_NONE, NULL, now);
        if (take_rc != 0 || doc == NULL) {
            if (doc != NULL) {
                doc_free(doc);
            }
            doc = error_document(url, err[0] != '\0' ? err : "Network error");
        }
        if (doc != NULL) {
            browser_commit_document(b, doc);
        } else {
            browser_show_status(b, now, "Out of memory");
        }
        return true;
    }
    if (app->download_job != NULL) {
        struct download_job *job = app->download_job;
        int rc = download_job_step(job, 4);
        if (rc == SL_PENDING) {
            return false;
        }
        struct download_result dl;
        char derr[256];
        derr[0] = '\0';
        int take_rc = download_job_take(job, &dl, derr, sizeof(derr));
        download_job_free(job);
        app->download_job = NULL;
        browser_set_activity(b, BROWSER_ACTIVITY_NONE, NULL, now);
        char status[256];
        if (take_rc == 0) {
            snprintf(status, sizeof(status), "Saved: %s (%zu bytes)", dl.filename,
                     dl.bytes);
            log_info("download -> %s (%zu bytes)", dl.saved_path, dl.bytes);
        } else {
            snprintf(status, sizeof(status), "Download failed: %.200s",
                     derr[0] != '\0' ? derr : "unknown error");
            log_error("download: %s", derr[0] != '\0' ? derr : "unknown error");
        }
        browser_show_status(b, now, status);
        return true;
    }
    return false;
}

static void pump_active_job_sync(struct app *app, struct browser *b)
{
    while (app->page_job != NULL || app->download_job != NULL) {
        double now = now_seconds();
        if (step_active_job(app, b, now)) {
            continue;
        }
        const struct sl_task *task = active_wait_task(app);
        if (task != NULL && task->wait_kind == SL_WAIT_FD) {
            int64_t rem = task->wait_deadline_ms - monotonic_ms();
            if (rem < 0) {
                rem = 0;
            }
            if (rem > 600000) {
                rem = 600000;
            }
            struct pollfd pfd;
            pfd.fd = task->wait_fd;
            pfd.events = task->wait_events;
            pfd.revents = 0;
            int pr;
            do {
                pr = poll(&pfd, 1, (int)rem);
            } while (pr < 0 && errno == EINTR);
            if (pr < 0) {
                /* Let the next step observe the socket error. */
                sleep_ms(1);
            }
        }
    }
}

static void run_browser(struct app *app)
{
    struct document *doc = start_page_document();
    if (doc == NULL) {
        return;
    }
    struct browser browser;
    browser_init(&browser, doc, app->fb.width, app->fb.height);
    browser_set_clock(&browser, now_seconds());

    struct canvas c;
    canvas_init(&c, app->fb.back, app->fb.width, app->fb.height);

    if (app->start_url != NULL && app->start_url[0] != '\0') {
        start_page_load_into_browser(app, &browser, app->start_url, NULL);
        if (app->page_job != NULL) {
            app->initial_scroll_pending = true;
        } else {
            browser_set_scroll(&browser, app->initial_scroll);
        }
    } else {
        browser_set_scroll(&browser, app->initial_scroll);
    }
    const char *osk_env = getenv("NAVINET_SHOW_OSK");
    if (osk_env != NULL && osk_env[0] != '\0' && strcmp(osk_env, "0") != 0) {
        browser_open_editor(&browser);
    }

    if (app->autoshot) {
        pump_active_job_sync(app, &browser);
        if (app->initial_scroll_pending && app->page_job == NULL) {
            browser_set_scroll(&browser, app->initial_scroll);
            app->initial_scroll_pending = false;
        }
        browser_render(&browser, &c);
        fb_present_all(&app->fb);
        sleep_ms(120);
        (void)ppm_write(app->shot_path, app->fb.back, app->fb.width, app->fb.height);
        cancel_active_job(app);
        browser_free(&browser);
        return;
    }

    double next_frame = now_seconds();
    while (app->running && !g_stop) {
        double now = now_seconds();
        browser_set_clock(&browser, now);

        bool input_this_round = false;
        struct key_event ev;
        int got;
        while ((got = input_read(&app->input, &ev)) == 1) {
            input_this_round = true;
            browser_handle_key(&browser, &ev, now);
            if (browser.quit) {
                app->running = false;
                break;
            }
        }
        if (got < 0) {
            log_error("input device error, closing it");
            input_close(&app->input);
            app->have_input = false;
        }
        if (!app->running) {
            break;
        }

        bool changed = input_this_round;
        if (browser_take_stop_request(&browser)) {
            if (app->page_job != NULL) {
                app->initial_scroll_pending = false;
            }
            stop_active_job(app, &browser, now);
            changed = true;
        }

        struct browser_request pending;
        if (browser_take_request(&browser, &pending)) {
            app->initial_scroll_pending = false;
            changed = true;
            if (pending.manual_download) {
                start_download(app, &browser, pending.url, now_seconds());
            } else {
                start_page_load_into_browser(app, &browser, pending.url, &pending);
            }
        }

        if (step_active_job(app, &browser, now)) {
            changed = true;
            if (app->initial_scroll_pending && app->page_job == NULL) {
                browser_set_scroll(&browser, app->initial_scroll);
                app->initial_scroll_pending = false;
            }
        }

        if (changed || now >= next_frame) {
            double tick_now = now_seconds();
            browser_tick(&browser, tick_now);
            if (browser.dirty) {
                render_browser(app, &browser, &c);
            }
            if (now >= next_frame) {
                next_frame += 1.0 / 30.0;
                if (next_frame < tick_now - 0.25) {
                    next_frame = tick_now;
                }
            }
        }

        double remaining = next_frame - now_seconds();
        if (remaining < 0.0) {
            remaining = 0.0;
        }
        int timeout_ms = (int)(remaining * 1000.0);
        const struct sl_task *task = active_wait_task(app);
        struct pollfd pfds[2];
        int nfds = 0;
        if (app->have_input) {
            pfds[nfds].fd = app->input.fd;
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            nfds++;
        }
        if (task != NULL && task->wait_kind == SL_WAIT_FD) {
            int64_t deadline_rem = task->wait_deadline_ms - monotonic_ms();
            if (deadline_rem < 0) {
                deadline_rem = 0;
            }
            if (deadline_rem < timeout_ms) {
                timeout_ms = (int)deadline_rem;
            }
            pfds[nfds].fd = task->wait_fd;
            pfds[nfds].events = task->wait_events;
            pfds[nfds].revents = 0;
            nfds++;
        } else if (task != NULL && task->wait_kind == SL_WAIT_RUN) {
            if (timeout_ms > 1) {
                timeout_ms = 1;
            }
        }
        if (nfds > 0) {
            int pr;
            do {
                pr = poll(pfds, (nfds_t)nfds, timeout_ms);
            } while (pr < 0 && errno == EINTR);
            if (pr < 0) {
                sleep_ms(1);
            }
        } else if (timeout_ms > 0) {
            sleep_ms(timeout_ms);
        }
    }

    cancel_active_job(app);
    browser_free(&browser);
}

int main(int argc, char **argv)
{
    struct app app;
    dmfm_memset(&app, 0, sizeof(app));
    app.running = true;
    app.shot_path = "data/shot.ppm";
    app.timeout_ms = 180000;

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
    bool rotate = true;
    const char *rotate_env = getenv("NAVINET_ROTATE");
    if (rotate_env != NULL && strcmp(rotate_env, "0") == 0) {
        rotate = false;
    }
    const char *auto_env = getenv("NAVINET_AUTOSHOT");
    if (auto_env != NULL && auto_env[0] != '\0' && strcmp(auto_env, "0") != 0) {
        app.autoshot = true;
    }
    const char *tp_env = getenv("NAVINET_TEST_PATTERN");
    if (tp_env != NULL && tp_env[0] != '\0' && strcmp(tp_env, "0") != 0) {
        app.test_pattern = true;
    }
    const char *scroll_env = getenv("NAVINET_SCROLL");
    if (scroll_env != NULL && scroll_env[0] != '\0') {
        app.initial_scroll = atoi(scroll_env);
    }
    const char *url_env = getenv("NAVINET_URL");
    if (url_env != NULL && url_env[0] != '\0') {
        app.start_url = url_env;
    }
    const char *insecure_env = getenv("NAVINET_INSECURE");
    if (insecure_env != NULL && insecure_env[0] != '\0' &&
        strcmp(insecure_env, "0") != 0) {
        app.insecure = true;
    }
    const char *tenv = getenv("NAVINET_TIMEOUT_MS");
    if (tenv != NULL && atoi(tenv) > 0) {
        app.timeout_ms = atoi(tenv);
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
        } else if (strcmp(argv[i], "--scroll") == 0 && i + 1 < argc) {
            app.initial_scroll = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--url") == 0 && i + 1 < argc) {
            app.start_url = argv[++i];
        } else if (strcmp(argv[i], "--timeout") == 0 && i + 1 < argc) {
            int timeout = atoi(argv[++i]);
            if (timeout <= 0) {
                fprintf(stderr, "invalid timeout: %s\n", argv[i]);
                return 2;
            }
            app.timeout_ms = timeout;
        } else if (strcmp(argv[i], "--insecure") == 0) {
            app.insecure = true;
        } else if (strcmp(argv[i], "--test-pattern") == 0) {
            app.test_pattern = true;
        } else if (strcmp(argv[i], "--no-rotate") == 0) {
            rotate = false;
        } else {
            fprintf(stderr, "unknown argument: %s\n", argv[i]);
            usage(argv[0]);
            return 2;
        }
    }

    log_info("NaviNet %s starting (%s)", NAVINET_VERSION,
             app.test_pattern ? "test pattern" : "browser demo");
    if (fb_open(&app.fb, fb_path, rotate) != 0) {
        return 1;
    }

    if (app.autoshot) {
        log_info("autoshot mode: input disabled");
    } else if (input_open(&app.input, in_path) == 0) {
        app.have_input = true;
    } else {
        log_info("continuing without input device");
    }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGHUP, on_signal);

    if (app.test_pattern) {
        run_test_pattern(&app);
    } else {
        run_browser(&app);
    }

    net_free(app.net);
    input_close(&app.input);
    fb_close(&app.fb);
    const char *dmfm_stats_env = getenv("NAVINET_DMFM_STATS");
    if (dmfm_stats_env != NULL && dmfm_stats_env[0] != '\0' &&
        strcmp(dmfm_stats_env, "0") != 0) {
        struct dmfm_stats stats;
        dmfm_get_stats(&stats);
        log_info("dmfm: live=%zu block/%zu bytes, peak=%zu/%zu, allocs=%zu frees=%zu, "
                 "quarantine=%zu/%zu, guarded=%zu/%zu",
                 stats.live_blocks, stats.live_bytes, stats.peak_blocks,
                 stats.peak_bytes, stats.total_allocations, stats.total_frees,
                 stats.quarantined_blocks, stats.quarantined_bytes,
                 stats.guarded_blocks, stats.guarded_bytes);
    }
    dmfm_shutdown();
    log_info("NaviNet stopped");
    return 0;
}
