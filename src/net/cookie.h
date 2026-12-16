#ifndef NAVINET_NET_COOKIE_H
#define NAVINET_NET_COOKIE_H

#include <stdbool.h>
#include <stddef.h>

/* BCI1: small bounded in-memory HTTP cookie jar. */
#define NET_COOKIE_MAX 16
#define NET_COOKIE_HOST_MAX 256
#define NET_COOKIE_PATH_MAX 128
#define NET_COOKIE_NAME_MAX 64
#define NET_COOKIE_VALUE_MAX 256
#define NET_COOKIE_HEADER_MAX 2048

struct net_cookie {
    bool used;
    bool secure;
    char host[NET_COOKIE_HOST_MAX];
    char path[NET_COOKIE_PATH_MAX];
    char name[NET_COOKIE_NAME_MAX];
    char value[NET_COOKIE_VALUE_MAX];
};

struct net_cookie_jar {
    struct net_cookie cookies[NET_COOKIE_MAX];
};

void net_cookie_jar_init(struct net_cookie_jar *jar);

/* Stores/deletes a cookie from a Set-Cookie header value for the request host
 * and path. Cookies are host-only (Domain attributes are ignored) and bounded
 * in size/count. */
void net_cookie_jar_store(struct net_cookie_jar *jar, const char *host,
                          const char *request_path, bool secure_transport,
                          const char *set_cookie_value);

/* Builds the value for a Cookie request header (without the "Cookie: " prefix)
 * from cookies matching host/path/security. Returns the written length; out is
 * always NUL-terminated. Returns 0 when no cookies match. */
size_t net_cookie_build_header(const struct net_cookie_jar *jar, const char *host,
                               const char *request_path, bool secure_transport,
                               char *out, size_t out_cap);

#endif
