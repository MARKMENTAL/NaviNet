#ifndef NAVINET_HTML_ENTITIES_H
#define NAVINET_HTML_ENTITIES_H

#include <stddef.h>

/* Decode HTML character references (&amp;, &#233;, ...) into dst.
 * dstcap should be at least srclen + 1. Returns the decoded length. */
size_t html_decode_entities(const char *src, size_t len, char *dst, size_t dstcap);

#endif
