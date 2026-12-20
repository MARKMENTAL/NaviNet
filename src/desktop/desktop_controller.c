#include "desktop/desktop_controller.h"

#include "platform/dmfm.h"

#include <stdio.h>
#include <string.h>

void desktop_controller_init(struct desktop_controller *dc, struct browser *browser,
                             struct browser_session *session)
{
    if (dc == NULL) {
        return;
    }
    dmfm_memset(dc, 0, sizeof(*dc));
    dc->browser = browser;
    dc->session = session;
    if (browser != NULL) {
        snprintf(dc->last_url, sizeof(dc->last_url), "%s", browser_document_url(browser));
        snprintf(dc->location, sizeof(dc->location), "%s", dc->last_url);
    }
}

void desktop_controller_flush(struct desktop_controller *dc, double now)
{
    if (dc == NULL || dc->browser == NULL || dc->session == NULL) {
        return;
    }
    if (browser_take_stop_request(dc->browser)) {
        browser_session_stop(dc->session, dc->browser, now);
    }
    struct browser_request pending;
    if (browser_take_request(dc->browser, &pending)) {
        if (pending.manual_download) {
            browser_session_download(dc->session, dc->browser, pending.url, now);
        } else {
            browser_session_navigate(dc->session, dc->browser, pending.url, &pending,
                                     now);
        }
    }
}

bool desktop_controller_pump(struct desktop_controller *dc, double now, int budget_ms)
{
    if (dc == NULL || dc->browser == NULL || dc->session == NULL) {
        return false;
    }
    desktop_controller_flush(dc, now);
    bool terminal = browser_session_step(dc->session, dc->browser, now, budget_ms);
    return terminal;
}

bool desktop_controller_sync(struct desktop_controller *dc, double now)
{
    if (dc == NULL || dc->browser == NULL || dc->session == NULL) {
        return false;
    }
    bool changed = desktop_controller_pump(dc, now, 4);
    browser_tick(dc->browser, now);
    const char *url = browser_document_url(dc->browser);
    if (url != NULL && url[0] != '\0' && strcmp(url, dc->last_url) != 0) {
        snprintf(dc->last_url, sizeof(dc->last_url), "%s", url);
        snprintf(dc->location, sizeof(dc->location), "%s", url);
        changed = true;
    }
    return changed || dc->browser->dirty;
}

void desktop_controller_navigate(struct desktop_controller *dc, const char *url,
                                 double now)
{
    if (dc == NULL || dc->browser == NULL) {
        return;
    }
    browser_desktop_navigate(dc->browser, url, now);
    desktop_controller_flush(dc, now);
}

void desktop_controller_back(struct desktop_controller *dc, double now)
{
    if (dc == NULL || dc->browser == NULL) {
        return;
    }
    browser_desktop_go_back(dc->browser, now);
    desktop_controller_flush(dc, now);
}

void desktop_controller_forward(struct desktop_controller *dc, double now)
{
    if (dc == NULL || dc->browser == NULL) {
        return;
    }
    browser_desktop_go_forward(dc->browser, now);
    desktop_controller_flush(dc, now);
}

void desktop_controller_reload(struct desktop_controller *dc, double now)
{
    if (dc == NULL || dc->browser == NULL) {
        return;
    }
    browser_desktop_reload(dc->browser, now);
    desktop_controller_flush(dc, now);
}

void desktop_controller_home(struct desktop_controller *dc, double now)
{
    if (dc == NULL || dc->browser == NULL) {
        return;
    }
    browser_desktop_home(dc->browser, now);
    desktop_controller_flush(dc, now);
}

void desktop_controller_stop(struct desktop_controller *dc, double now)
{
    if (dc == NULL || dc->browser == NULL || dc->session == NULL) {
        return;
    }
    browser_session_stop(dc->session, dc->browser, now);
}

void desktop_controller_download(struct desktop_controller *dc, double now)
{
    if (dc == NULL || dc->browser == NULL) {
        return;
    }
    browser_request_download_current(dc->browser, now);
    desktop_controller_flush(dc, now);
}

void desktop_controller_toggle_images(struct desktop_controller *dc, double now)
{
    if (dc == NULL || dc->browser == NULL) {
        return;
    }
    browser_toggle_images(dc->browser, now);
    desktop_controller_flush(dc, now);
}

void desktop_controller_toggle_bookmark(struct desktop_controller *dc, double now)
{
    if (dc == NULL || dc->browser == NULL) {
        return;
    }
    browser_toggle_bookmark(dc->browser, now);
}

void desktop_controller_text_size(struct desktop_controller *dc, enum text_size_mode mode,
                                  double now)
{
    if (dc == NULL || dc->browser == NULL) {
        return;
    }
    browser_set_text_size_mode(dc->browser, mode, now);
}

void desktop_controller_find_set(struct desktop_controller *dc, const char *query,
                                 double now)
{
    if (dc == NULL || dc->browser == NULL) {
        return;
    }
    browser_find_set(dc->browser, query, now);
}

void desktop_controller_find_next(struct desktop_controller *dc, double now)
{
    if (dc == NULL || dc->browser == NULL) {
        return;
    }
    browser_find_next(dc->browser, now);
}

void desktop_controller_find_close(struct desktop_controller *dc, double now)
{
    if (dc == NULL || dc->browser == NULL) {
        return;
    }
    browser_find_close(dc->browser, now);
}
