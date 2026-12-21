#ifndef NAVINET_UI_PLAYGROUND_H
#define NAVINET_UI_PLAYGROUND_H

#include "doc/document.h"

/* Builds the generated navinet://playground page from a URL query string
 * (without the leading '?'). Runs the selected sample or submitted code.
 * source_override, when non-NULL, supplies the script from browser memory
 * instead of the URL query. */
struct document *playground_page_document_with_source(const char *query_string,
                                                      const char *source_override);
struct document *playground_page_document(const char *query_string);

#endif
