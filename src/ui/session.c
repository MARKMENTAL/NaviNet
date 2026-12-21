#include "ui/session.h"

#include "platform/dmfm.h"
#include "platform/log.h"
#include "platform/stackless.h"
#include "net/offline_pages.h"
#include "net/url.h"
#include "ui/browser.h"
#include "ui/playground.h"
#include "ui/start_page.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifndef NAVINET_VERSION
#define NAVINET_VERSION "dev"
#endif

static double session_now_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1000000000.0;
}

static int64_t session_monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + (int64_t)(ts.tv_nsec / 1000000L);
}

static void session_sleep_ms(int ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
}

static void session_cancel_jobs(struct browser_session *session)
{
    if (session->page_job != NULL) {
        page_load_job_free(session->page_job);
        session->page_job = NULL;
    }
    if (session->download_job != NULL) {
        download_job_free(session->download_job);
        session->download_job = NULL;
    }
}

static bool session_ensure_net(struct browser_session *session)
{
    if (session->net == NULL) {
        const char *ca = session->ca_bundle[0] != '\0' ? session->ca_bundle : NULL;
        session->net = net_init(ca, session->timeout_ms, session->insecure);
    }
    return session->net != NULL;
}

void browser_session_init(struct browser_session *session, int timeout_ms,
                          bool insecure, const char *ca_bundle)
{
    if (session == NULL) {
        return;
    }
    dmfm_memset(session, 0, sizeof(*session));
    session->timeout_ms = timeout_ms > 0 ? timeout_ms : 180000;
    session->insecure = insecure;
    if (ca_bundle != NULL) {
        snprintf(session->ca_bundle, sizeof(session->ca_bundle), "%s", ca_bundle);
    }
}

void browser_session_free(struct browser_session *session)
{
    if (session == NULL) {
        return;
    }
    session_cancel_jobs(session);
    if (session->net != NULL) {
        net_free(session->net);
        session->net = NULL;
    }
}

enum browser_session_job browser_session_active_kind(const struct browser_session *session)
{
    if (session == NULL) {
        return BROWSER_SESSION_IDLE;
    }
    if (session->page_job != NULL) {
        return BROWSER_SESSION_PAGE;
    }
    if (session->download_job != NULL) {
        return BROWSER_SESSION_DOWNLOAD;
    }
    return BROWSER_SESSION_IDLE;
}

const struct sl_task *browser_session_wait_task(const struct browser_session *session)
{
    if (session == NULL) {
        return NULL;
    }
    if (session->page_job != NULL) {
        return page_load_job_task(session->page_job);
    }
    if (session->download_job != NULL) {
        return download_job_task(session->download_job);
    }
    return NULL;
}

void browser_session_navigate(struct browser_session *session, struct browser *browser,
                              const char *input, const struct browser_request *request,
                              double now)
{
    if (session == NULL || browser == NULL) {
        return;
    }
    session_cancel_jobs(session);
    browser_set_activity(browser, BROWSER_ACTIVITY_NONE, NULL, now);
    bool is_post = request != NULL && request->method == BROWSER_METHOD_POST;
    char err[256];
    err[0] = '\0';
    struct url u;
    int parse_rc = is_post ? url_parse_absolute(input, &u, err, sizeof(err))
                           : url_normalize_input(input, &u, err, sizeof(err));
    if (parse_rc != 0) {
        browser_clear_pending_playground_source(browser);
        browser_commit_document(browser, error_document(input, err));
        return;
    }
    char absolute[URL_MAX];
    if (url_to_string(&u, absolute, sizeof(absolute)) != 0) {
        browser_clear_pending_playground_source(browser);
        browser_commit_document(browser, error_document(input, "URL is too long"));
        return;
    }
    if (strcmp(u.scheme, "navinet") == 0) {
        if (is_post) {
            browser_clear_pending_playground_source(browser);
            browser_commit_document(browser,
                                    error_document(absolute,
                                                   "Offline pages do not support POST"));
            return;
        }
        if (strcmp(u.host, "start") == 0 || u.host[0] == '\0') {
            browser_clear_pending_playground_source(browser);
            browser_commit_document(browser, start_page_document());
        } else if (strcmp(u.host, "playground") == 0) {
            const char *query = strchr(u.path, '?');
            const char *source = browser_pending_playground_source(browser);
            struct document *doc = playground_page_document_with_source(
                query != NULL ? query + 1 : "", source);
            browser_clear_pending_playground_source(browser);
            browser_commit_document(browser, doc);
        } else if (strcmp(u.host, "pages") == 0) {
            browser_clear_pending_playground_source(browser);
            struct document *doc = load_offline_url_document(
                absolute, browser_images_enabled(browser), session->net, err,
                sizeof(err));
            if (doc == NULL) {
                doc = error_document(absolute,
                                     err[0] != '\0' ? err : "Offline page error");
            }
            browser_commit_document(browser, doc);
        } else {
            browser_clear_pending_playground_source(browser);
            browser_commit_document(browser,
                                    error_document(absolute, "Unknown internal page"));
        }
        return;
    }
    if (!url_is_http(&u)) {
        browser_clear_pending_playground_source(browser);
        char message[200];
        snprintf(message, sizeof(message), "Unsupported URL scheme: %s", u.scheme);
        browser_commit_document(browser, error_document(absolute, message));
        return;
    }
    browser_clear_pending_playground_source(browser);
    if (!session_ensure_net(session)) {
        browser_commit_document(browser,
                                error_document(absolute, "Network is not available"));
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
        session->net, absolute, &lr, browser_images_enabled(browser), err, sizeof(err));
    if (job == NULL) {
        browser_commit_document(
            browser, error_document(absolute, err[0] != '\0' ? err : "out of memory"));
        return;
    }
    const char *loading_message = is_post ? "Submitting form..." : "Fetching page...";
    struct document *loading = message_document(absolute, "Loading", loading_message);
    if (loading != NULL) {
        browser_load_document(browser, loading);
    }
    session->page_job = job;
    browser_set_activity(browser, BROWSER_ACTIVITY_LOADING,
                         "Loading... SEL+START stop", now);
}

void browser_session_download(struct browser_session *session, struct browser *browser,
                              const char *url, double now)
{
    if (session == NULL || browser == NULL) {
        return;
    }
    session_cancel_jobs(session);
    browser_set_activity(browser, BROWSER_ACTIVITY_NONE, NULL, now);
    if (!session_ensure_net(session)) {
        browser_show_status(browser, now, "Download failed: network is not available");
        return;
    }
    char err[256];
    err[0] = '\0';
    struct download_job *job = download_job_start(session->net, url, err, sizeof(err));
    if (job == NULL) {
        char status[256];
        snprintf(status, sizeof(status), "Download failed: %.200s",
                 err[0] != '\0' ? err : "unknown error");
        browser_show_status(browser, now, status);
        return;
    }
    session->download_job = job;
    browser_set_activity(browser, BROWSER_ACTIVITY_DOWNLOADING,
                         "Downloading... SEL+START cancel", now);
    browser_show_status(browser, now, "Downloading...");
}

void browser_session_stop(struct browser_session *session, struct browser *browser,
                          double now)
{
    if (session == NULL || browser == NULL) {
        return;
    }
    if (session->page_job != NULL) {
        char url[URL_MAX];
        snprintf(url, sizeof(url), "%s", page_load_job_url(session->page_job));
        page_load_job_free(session->page_job);
        session->page_job = NULL;
        browser_set_activity(browser, BROWSER_ACTIVITY_NONE, NULL, now);
        struct document *doc = message_document(
            url, "Loading stopped",
            "Press START to retry, or Y to enter another address.");
        if (doc != NULL) {
            browser_commit_document(browser, doc);
        } else {
            browser_show_status(browser, now, "Out of memory");
        }
        return;
    }
    if (session->download_job != NULL) {
        download_job_free(session->download_job);
        session->download_job = NULL;
        browser_set_activity(browser, BROWSER_ACTIVITY_NONE, NULL, now);
        browser_show_status(browser, now, "Download cancelled");
        return;
    }
    browser_set_activity(browser, BROWSER_ACTIVITY_NONE, NULL, now);
}

bool browser_session_step(struct browser_session *session, struct browser *browser,
                          double now, int budget_ms)
{
    if (session == NULL || browser == NULL) {
        return false;
    }
    if (session->page_job != NULL) {
        struct page_load_job *job = session->page_job;
        int rc = page_load_job_step(job, budget_ms);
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
        session->page_job = NULL;
        browser_set_activity(browser, BROWSER_ACTIVITY_NONE, NULL, now);
        if (take_rc != 0 || doc == NULL) {
            if (doc != NULL) {
                doc_free(doc);
            }
            doc = error_document(url, err[0] != '\0' ? err : "Network error");
        }
        if (doc != NULL) {
            browser_commit_document(browser, doc);
        } else {
            browser_show_status(browser, now, "Out of memory");
        }
        return true;
    }
    if (session->download_job != NULL) {
        struct download_job *job = session->download_job;
        int rc = download_job_step(job, budget_ms);
        if (rc == SL_PENDING) {
            return false;
        }
        struct download_result dl;
        char derr[256];
        derr[0] = '\0';
        int take_rc = download_job_take(job, &dl, derr, sizeof(derr));
        download_job_free(job);
        session->download_job = NULL;
        browser_set_activity(browser, BROWSER_ACTIVITY_NONE, NULL, now);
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
        browser_show_status(browser, now, status);
        return true;
    }
    return false;
}

void browser_session_pump_sync(struct browser_session *session, struct browser *browser)
{
    while (browser_session_active_kind(session) != BROWSER_SESSION_IDLE) {
        double now = session_now_seconds();
        if (browser_session_step(session, browser, now, 4)) {
            continue;
        }
        const struct sl_task *task = browser_session_wait_task(session);
        if (task != NULL && task->wait_kind == SL_WAIT_FD) {
            int64_t rem = task->wait_deadline_ms - session_monotonic_ms();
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
                session_sleep_ms(1);
            }
        }
    }
}
