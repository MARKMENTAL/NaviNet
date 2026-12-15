#ifndef NAVINET_CANVAS_PPM_H
#define NAVINET_CANVAS_PPM_H

#include <stdint.h>

/* Write a 32-bit XRGB image as a binary PPM (P6). Returns 0 on success. */
int ppm_write(const char *path, const uint32_t *pixels, int width, int height);

#endif
