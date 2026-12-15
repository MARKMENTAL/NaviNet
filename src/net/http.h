#ifndef NAVINET_NET_HTTP_H
#define NAVINET_NET_HTTP_H

#include <stdbool.h>
#include <stddef.h>

struct net_ctx;

struct http_response {
    int status;
    char *final_url;
    char *content_type;
    unsigned char *body;
    size_t body_len;
};

struct http_opts {
    int timeout_ms;
    size_t max_body;
    bool insecure;
};

/* Loads the CA bundle and initialises TLS (mbedTLS + PSA crypto). The context
 * is still usable for plain HTTP if the CA bundle fails to load. */
struct net_ctx *net_init(const char *ca_bundle_path, int timeout_ms, bool insecure);
void net_free(struct net_ctx *ctx);

/* Performs an HTTP/1.1 GET with redirects, chunked decoding and a size cap.
 * Returns 0 when an HTTP response was received (including 4xx/5xx); negative
 * on transport, TLS, URL or protocol errors, with a message in err. */
int http_get(struct net_ctx *ctx, const char *url, const struct http_opts *opts,
             struct http_response *resp, char *err, size_t errlen);

void http_response_free(struct http_response *resp);

#endif
