#ifndef NAVINET_TEXT_UTF8_H
#define NAVINET_TEXT_UTF8_H

#include <stdint.h>

/* Decodes one UTF-8 code point and advances *text. Invalid input advances one
 * byte and returns U+FFFD. */
uint32_t utf8_decode(const char **text);

/* Number of code points in a NUL-terminated UTF-8 string. */
int utf8_length(const char *text);

#endif
