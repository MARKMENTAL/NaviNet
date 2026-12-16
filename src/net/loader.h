#ifndef NAVINET_NET_LOADER_H
#define NAVINET_NET_LOADER_H

#include "net/http.h"

#include <stdbool.h>
#include <stddef.h>

struct document;
struct net_ctx;

struct load_request {
    enum http_method method;
    const char *content_type;
    const char *body;
    size_t body_len;
};

/* Build a simple local page (used for loading states and errors). */
struct document *message_document(const char *url, const char *heading, const char *message);
struct document *error_document(const char *url, const char *message);

/* Fetch a URL with GET or POST and convert the response to a document.
 * Returns NULL on transport/TLS/unsupported-content errors and fills err.
 * HTTP 4xx/5xx responses produce an error document (the server's body is not
 * shown). `request` may be NULL for a GET. */
struct document *load_request_document(struct net_ctx *net, const char *url,
                                       const struct load_request *request,
                                       bool images_enabled, char *err, size_t errlen);

/* GET convenience wrapper for load_request_document. */
struct document *load_url_document(struct net_ctx *net, const char *url,
                                   bool images_enabled, char *err, size_t errlen);

#endif
