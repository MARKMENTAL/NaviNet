#ifndef NAVINET_NET_LOADER_H
#define NAVINET_NET_LOADER_H

#include <stdbool.h>
#include <stddef.h>

struct document;
struct net_ctx;

/* Build a simple local page (used for loading states and errors). */
struct document *message_document(const char *url, const char *heading, const char *message);
struct document *error_document(const char *url, const char *message);

/* Fetch a URL and convert the response to a document. Returns NULL on
 * transport/TLS/unsupported-content errors and fills err. HTTP 4xx/5xx
 * responses produce an error document (the server's body is not shown). */
struct document *load_url_document(struct net_ctx *net, const char *url,
                                   bool images_enabled, char *err, size_t errlen);

#endif
