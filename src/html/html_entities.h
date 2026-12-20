#ifndef NAVINET_HTML_HTML_ENTITIES_H
#define NAVINET_HTML_HTML_ENTITIES_H

#include <stdbool.h>
#include <stddef.h>

/* Looks up an HTML named character reference. `name` excludes '&' and ';';
 * semicolon selects the terminated form first, while legacy bare names such
 * as &amp are also present in the generated HTML5 table. */
bool html_entity_lookup(const char *name, size_t len, bool semicolon,
                        const char **utf8, size_t *utf8_len);

#endif
