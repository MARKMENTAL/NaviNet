#ifndef NAVINET_HTML_PARSE_H
#define NAVINET_HTML_PARSE_H

#include "doc/document.h"

#include <stddef.h>

/* Parse UTF-8 HTML directly into NaviNet's block/run model using the
 * document-owned arena. The returned document owns copies of its title, URL,
 * link targets, text, DOM metadata and forms. */
struct document *html_parse_document(const char *html, size_t len, const char *url,
                                     const char *fallback_title);

#endif
