#ifndef NAVINET_UI_TEST_PATTERN_H
#define NAVINET_UI_TEST_PATTERN_H

#include "canvas/canvas.h"

#include <stdbool.h>

struct test_pattern {
    bool rotate;
    char last_key[64];
    char message[128];
    double fps;
    bool have_input;
    const char *input_name;
    int fb_width;
    int fb_height;
    int fb_bpp;
    int fb_stride;
};

void test_pattern_render(struct canvas *c, const struct test_pattern *tp);

#endif
