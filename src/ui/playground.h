#ifndef NAVINET_UI_PLAYGROUND_H
#define NAVINET_UI_PLAYGROUND_H

#include "doc/document.h"

/* Builds the generated navinet://playground page from a URL query string
 * (without the leading '?'). Runs the selected sample or submitted code. */
struct document *playground_page_document(const char *query_string);

#endif
