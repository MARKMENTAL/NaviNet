#ifndef NAVINET_NET_CHARSET_H
#define NAVINET_NET_CHARSET_H

#include <stddef.h>

/* Extract charset=... from a Content-Type header into out (lowercased).
 * Leaves out empty if absent. */
void charset_from_content_type(const char *content_type, char *out, size_t cap);

/* Scan the first few KB of an HTML document for a charset declaration. */
void charset_sniff_html(const unsigned char *data, size_t len, char *out, size_t cap);

/* Validate UTF-8 byte sequences. */
int utf8_valid(const unsigned char *data, size_t len);

/* Convert text to a NUL-terminated UTF-8 buffer (malloc'd, caller frees).
 * Handles UTF-8, ISO-8859-1, Windows-1252 and falls back to Latin-1 when the
 * input is not valid UTF-8. charset may be NULL or empty. */
char *charset_to_utf8(const unsigned char *data, size_t len, const char *charset,
                      size_t *out_len);

#endif
