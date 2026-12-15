#ifndef NAVINET_HTML_COLOR_H
#define NAVINET_HTML_COLOR_H

#include <stdbool.h>
#include <stdint.h>

/* Parse an HTML color attribute (#rgb, #rrggbb, bare hex or a named color).
 * Returns true and stores 0x00RRGGBB in *out on success. */
bool html_parse_color(const char *value, uint32_t *out);

#endif
