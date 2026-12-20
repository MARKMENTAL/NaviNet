#ifndef NAVINET_UI_SESSION_H
#define NAVINET_UI_SESSION_H

#include "net/loader.h"

#include <stdbool.h>
#include <stddef.h>

struct browser;
struct browser_request;
struct net_ctx;
struct sl_task;

enum browser_session_job {
    BROWSER_SESSION_IDLE = 0,
    BROWSER_SESSION_PAGE,
    BROWSER_SESSION_DOWNLOAD,
};

struct browser_session {
    struct net_ctx *net;
    int timeout_ms;
    bool insecure;
    char ca_bundle[512];
    struct page_load_job *page_job;
    struct download_job *download_job;
};

void browser_session_init(struct browser_session *session, int timeout_ms,
                          bool insecure, const char *ca_bundle);
void browser_session_free(struct browser_session *session);

enum browser_session_job browser_session_active_kind(const struct browser_session *session);
const struct sl_task *browser_session_wait_task(const struct browser_session *session);

/* Start a navigation (internal page, offline page, or cooperative HTTP load).
 * Cancels any active page/download job first. */
void browser_session_navigate(struct browser_session *session, struct browser *browser,
                              const char *input, const struct browser_request *request,
                              double now);

/* Start a manual cooperative download, cancelling any active job first. */
void browser_session_download(struct browser_session *session, struct browser *browser,
                              const char *url, double now);

/* Cancel the active page load or download. */
void browser_session_stop(struct browser_session *session, struct browser *browser,
                          double now);

/* Advance the active job. Returns true when it reaches a terminal state. */
bool browser_session_step(struct browser_session *session, struct browser *browser,
                          double now, int budget_ms);

/* Pump the active job synchronously (used by autoshot/tests). */
void browser_session_pump_sync(struct browser_session *session, struct browser *browser);

#endif
