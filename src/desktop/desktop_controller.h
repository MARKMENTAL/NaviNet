#ifndef NAVINET_DESKTOP_CONTROLLER_H
#define NAVINET_DESKTOP_CONTROLLER_H

#include "ui/browser.h"
#include "ui/session.h"

#include <stdbool.h>

struct desktop_controller {
    struct browser *browser;
    struct browser_session *session;
    char location[BROWSER_URL_MAX];
    char last_url[BROWSER_URL_MAX];
};

void desktop_controller_init(struct desktop_controller *dc, struct browser *browser,
                             struct browser_session *session);
void desktop_controller_flush(struct desktop_controller *dc, double now);
bool desktop_controller_pump(struct desktop_controller *dc, double now, int budget_ms);
bool desktop_controller_sync(struct desktop_controller *dc, double now);

void desktop_controller_navigate(struct desktop_controller *dc, const char *url,
                                 double now);
void desktop_controller_back(struct desktop_controller *dc, double now);
void desktop_controller_forward(struct desktop_controller *dc, double now);
void desktop_controller_reload(struct desktop_controller *dc, double now);
void desktop_controller_home(struct desktop_controller *dc, double now);
void desktop_controller_stop(struct desktop_controller *dc, double now);
void desktop_controller_download(struct desktop_controller *dc, double now);
void desktop_controller_toggle_images(struct desktop_controller *dc, double now);
void desktop_controller_toggle_bookmark(struct desktop_controller *dc, double now);
void desktop_controller_text_size(struct desktop_controller *dc, enum text_size_mode mode,
                                  double now);
void desktop_controller_find_set(struct desktop_controller *dc, const char *query,
                                 double now);
void desktop_controller_find_next(struct desktop_controller *dc, double now);
void desktop_controller_find_close(struct desktop_controller *dc, double now);

#endif
