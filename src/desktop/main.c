#include "desktop/desktop_controller.h"
#include "desktop/motif_ui.h"
#include "net/download.h"
#include "net/offline_pages.h"
#include "platform/dmfm.h"
#include "platform/log.h"
#include "ui/browser.h"
#include "ui/session.h"
#include "ui/start_page.h"
#include "ui/storage.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#ifndef NAVINET_VERSION
#define NAVINET_VERSION "dev"
#endif

static void mkdir_p(const char *path)
{
    if (path == NULL || path[0] == '\0') {
        return;
    }
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s", path);
    size_t len = strlen(tmp);
    while (len > 1 && tmp[len - 1] == '/') {
        tmp[--len] = '\0';
    }
    for (char *p = tmp + 1; *p != '\0'; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) {
                return;
            }
            *p = '/';
        }
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) {
        return;
    }
}

static void set_env_default(const char *name, const char *value)
{
    const char *existing = getenv(name);
    if (existing == NULL || existing[0] == '\0') {
        setenv(name, value, 0);
    }
}

static void desktop_setup_paths(void)
{
    const char *home = getenv("HOME");
    if (home == NULL || home[0] == '\0') {
        home = ".";
    }
    const char *xdg_data = getenv("XDG_DATA_HOME");
    char data_dir[PATH_MAX];
    if (xdg_data != NULL && xdg_data[0] != '\0') {
        snprintf(data_dir, sizeof(data_dir), "%s/navinet", xdg_data);
    } else {
        snprintf(data_dir, sizeof(data_dir), "%s/.local/share/navinet", home);
    }
    set_env_default("NAVINET_DATA_DIR", data_dir);
    char downloads[PATH_MAX];
    snprintf(downloads, sizeof(downloads), "%s/Downloads/NaviNet", home);
    set_env_default("NAVINET_DOWNLOAD_DIR", downloads);
    const char *data = ui_data_dir();
    char pages[PATH_MAX];
    snprintf(pages, sizeof(pages), "%s/pages", data);
    set_env_default("NAVINET_PAGES_DIR", pages);
    mkdir_p(ui_data_dir());
    mkdir_p(offline_pages_dir());
    char derr[200];
    derr[0] = '\0';
    (void)download_ensure_dir(derr, sizeof(derr));
}

static void copy_path(char *out, size_t cap, const char *path)
{
    size_t len = strlen(path);
    if (len >= cap) {
        len = cap > 0 ? cap - 1 : 0;
    }
    if (len > 0) {
        memcpy(out, path, len);
    }
    if (cap > 0) {
        out[len] = '\0';
    }
}

static bool try_ca_candidate(char *out, size_t cap, const char *candidate)
{
    if (candidate == NULL || candidate[0] == '\0' || access(candidate, R_OK) != 0) {
        return false;
    }
    copy_path(out, cap, candidate);
    return true;
}

static bool find_desktop_ca_bundle(char *out, size_t cap)
{
    const char *env = getenv("NAVINET_CA_BUNDLE");
    if (try_ca_candidate(out, cap, env)) {
        return true;
    }
    char exe[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n > 0) {
        exe[n] = '\0';
        char *slash = strrchr(exe, '/');
        if (slash != NULL) {
            *slash = '\0';
            char dir[PATH_MAX];
            snprintf(dir, sizeof(dir), "%s", exe);
            char candidate[PATH_MAX + 64];
            snprintf(candidate, sizeof(candidate), "%s/res/cacert.pem", dir);
            if (try_ca_candidate(out, cap, candidate)) {
                return true;
            }
            snprintf(candidate, sizeof(candidate), "%s/../share/navinet/cacert.pem",
                     dir);
            if (try_ca_candidate(out, cap, candidate)) {
                return true;
            }
            for (int up = 1; up <= 4; up++) {
                char prefix[PATH_MAX];
                snprintf(prefix, sizeof(prefix), "%s", dir);
                bool ok = true;
                for (int i = 0; i < up; i++) {
                    char *s = strrchr(prefix, '/');
                    if (s == NULL || s == prefix) {
                        ok = false;
                        break;
                    }
                    *s = '\0';
                }
                if (!ok) {
                    break;
                }
                snprintf(candidate, sizeof(candidate), "%s/app/res/cacert.pem", prefix);
                if (try_ca_candidate(out, cap, candidate)) {
                    return true;
                }
                snprintf(candidate, sizeof(candidate), "%s/res/cacert.pem", prefix);
                if (try_ca_candidate(out, cap, candidate)) {
                    return true;
                }
            }
        }
    }
    static const char *const relative[] = {
        "app/res/cacert.pem",
        "res/cacert.pem",
    };
    for (size_t i = 0; i < sizeof(relative) / sizeof(relative[0]); i++) {
        if (try_ca_candidate(out, cap, relative[i])) {
            return true;
        }
    }
    char data_ca[PATH_MAX + 32];
    snprintf(data_ca, sizeof(data_ca), "%s/cacert.pem", ui_data_dir());
    if (try_ca_candidate(out, cap, data_ca)) {
        return true;
    }
    return false;
}

static void usage(const char *argv0)
{
    printf("NaviNet %s (Motif desktop)\n", NAVINET_VERSION);
    printf("usage: %s [options]\n", argv0);
    printf("  --url URL        load URL at startup\n");
    printf("  --geometry WxH   initial window size (default 800x600)\n");
    printf("  --timeout MS     network timeout (default 180000)\n");
    printf("  --insecure       skip TLS certificate verification (debug)\n");
    printf("  --version        print version and exit\n");
    printf("  --help           this text\n");
}

int main(int argc, char **argv)
{
    const char *start_url = NULL;
    int width = 800;
    int height = 600;
    int timeout_ms = 180000;
    bool insecure = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--version") == 0) {
            printf("NaviNet %s\n", NAVINET_VERSION);
            return 0;
        } else if (strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else if (strcmp(argv[i], "--url") == 0 && i + 1 < argc) {
            start_url = argv[++i];
        } else if (strcmp(argv[i], "--geometry") == 0 && i + 1 < argc) {
            int w = 0;
            int h = 0;
            if (sscanf(argv[++i], "%dx%d", &w, &h) != 2 || w < 320 || h < 240) {
                fprintf(stderr, "invalid geometry: %s\n", argv[i]);
                return 2;
            }
            width = w;
            height = h;
        } else if (strcmp(argv[i], "--timeout") == 0 && i + 1 < argc) {
            int t = atoi(argv[++i]);
            if (t <= 0) {
                fprintf(stderr, "invalid timeout: %s\n", argv[i]);
                return 2;
            }
            timeout_ms = t;
        } else if (strcmp(argv[i], "--insecure") == 0) {
            insecure = true;
        } else {
            fprintf(stderr, "unknown argument: %s\n", argv[i]);
            usage(argv[0]);
            return 2;
        }
    }

    desktop_setup_paths();
    char ca_bundle[PATH_MAX];
    ca_bundle[0] = '\0';
    if (find_desktop_ca_bundle(ca_bundle, sizeof(ca_bundle))) {
        log_info("desktop CA bundle: %s", ca_bundle);
    } else {
        log_error("desktop: no CA bundle found; HTTPS will be unavailable");
    }

    struct browser_session session;
    browser_session_init(&session, timeout_ms, insecure, ca_bundle);
    struct document *doc = start_page_document();
    if (doc == NULL) {
        browser_session_free(&session);
        fprintf(stderr, "NaviNet: could not create start page\n");
        return 1;
    }
    struct browser browser;
    int page_w = width > 64 ? width - 32 : 640;
    int page_h = height > 220 ? height - 160 : 400;
    browser_init_desktop(&browser, doc, page_w, page_h);
    struct desktop_controller dc;
    desktop_controller_init(&dc, &browser, &session);
    int rc = desktop_motif_run(&dc, &browser, &session, start_url, width, height);
    browser_session_free(&session);
    browser_free(&browser);
    return rc;
}
