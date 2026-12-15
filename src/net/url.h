#ifndef NAVINET_NET_URL_H
#define NAVINET_NET_URL_H

#include <stddef.h>

#define URL_MAX 2048

struct url {
    char scheme[8];
    char host[256];
    int port;
    char path[1024]; /* includes query, starts with '/' for http(s) */
    char fragment[256];
};

/* Parse an absolute URL such as https://example.com/a?b#c. */
int url_parse_absolute(const char *input, struct url *out, char *err, size_t errlen);

/* Resolve ref (absolute or relative) against base. */
int url_resolve(const char *base, const char *ref, struct url *out, char *err, size_t errlen);

/* Turn user input ("example.com", "http://x/", "navinet://start") into an
 * absolute URL. Adds https:// when no scheme is present. */
int url_normalize_input(const char *input, struct url *out, char *err, size_t errlen);

/* Serialize back to a string. Returns 0 on success. */
int url_to_string(const struct url *url, char *out, size_t outlen);

int url_is_http(const struct url *url);
int url_default_port(const char *scheme);

#endif
