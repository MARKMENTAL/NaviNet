#ifndef NAVINET_HTML_TEXT_H
#define NAVINET_HTML_TEXT_H

#include "doc/document.h"

#include <stddef.h>

/* Convert an HTML document (UTF-8) into NaviNet's block/run model for the M2
 * text view. The returned document owns copies of its title, URL and text. */
struct document *html_to_document(const char *html, size_t len, const char *url,
                                  const char *fallback_title);

#endif
