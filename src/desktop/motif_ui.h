#ifndef NAVINET_DESKTOP_MOTIF_UI_H
#define NAVINET_DESKTOP_MOTIF_UI_H

#include "desktop/desktop_controller.h"

#include <stdbool.h>

/* Runs the Motif event loop until the window closes. Returns 0 on normal exit. */
int desktop_motif_run(struct desktop_controller *dc, struct browser *browser,
                      struct browser_session *session, const char *start_url,
                      int width, int height);

#endif
