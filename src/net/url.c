#include "platform/dmfm.h"
#include "net/url.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_err(char *err, size_t errlen, const char *msg)
{
    if (err != NULL && errlen > 0) {
        snprintf(err, errlen, "%s", msg);
    }
}

static void copy_str(char *dst, size_t cap, const char *src, size_t len)
{
    if (cap == 0) {
        return;
    }
    if (len >= cap) {
        len = cap - 1;
    }
    dmfm_memcpy(dst, src, len);
    dst[len] = '\0';
}

static int normalize_scheme(const char *s, size_t len, char *out, size_t cap)
{
    if (len == 0 || len >= cap) {
        return -1;
    }
    if (!isalpha((unsigned char)s[0])) {
        return -1;
    }
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (!(isalnum(c) || c == '+' || c == '-' || c == '.')) {
            return -1;
        }
        out[i] = (char)tolower(c);
    }
    out[len] = '\0';
    return 0;
}

static int allowed_scheme(const char *scheme)
{
    return strcmp(scheme, "http") == 0 || strcmp(scheme, "https") == 0 ||
           strcmp(scheme, "navinet") == 0 || strcmp(scheme, "file") == 0;
}

static int parse_port(const char *s, int *port)
{
    if (*s == '\0') {
        return -1;
    }
    long value = 0;
    for (const char *p = s; *p != '\0'; p++) {
        if (!isdigit((unsigned char)*p)) {
            return -1;
        }
        value = value * 10 + (*p - '0');
        if (value > 65535) {
            return -1;
        }
    }
    if (value <= 0) {
        return -1;
    }
    *port = (int)value;
    return 0;
}

static int parse_authority(const char *auth, size_t auth_len, struct url *out,
                           char *err, size_t errlen)
{
    char tmp[512];
    if (auth_len >= sizeof(tmp)) {
        set_err(err, errlen, "host is too long");
        return -1;
    }
    dmfm_memcpy(tmp, auth, auth_len);
    tmp[auth_len] = '\0';

    /* Strip userinfo. */
    char *at = strrchr(tmp, '@');
    const char *hostport = at != NULL ? at + 1 : tmp;
    if (*hostport == '\0') {
        set_err(err, errlen, "URL has no host");
        return -1;
    }

    char host[256];
    int port = -1;

    if (hostport[0] == '[') {
        const char *end = strchr(hostport, ']');
        if (end == NULL) {
            set_err(err, errlen, "unterminated IPv6 address");
            return -1;
        }
        size_t hlen = (size_t)(end - hostport - 1);
        if (hlen == 0 || hlen >= sizeof(host)) {
            set_err(err, errlen, "invalid IPv6 address");
            return -1;
        }
        copy_str(host, sizeof(host), hostport + 1, hlen);
        if (end[1] != '\0') {
            if (end[1] != ':' || parse_port(end + 2, &port) != 0) {
                set_err(err, errlen, "invalid port");
                return -1;
            }
        }
    } else {
        const char *colon = strrchr(hostport, ':');
        if (colon != NULL) {
            if (parse_port(colon + 1, &port) != 0) {
                set_err(err, errlen, "invalid port");
                return -1;
            }
            size_t hlen = (size_t)(colon - hostport);
            if (hlen == 0 || hlen >= sizeof(host)) {
                set_err(err, errlen, "invalid host");
                return -1;
            }
            copy_str(host, sizeof(host), hostport, hlen);
        } else {
            size_t hlen = strlen(hostport);
            if (hlen >= sizeof(host)) {
                set_err(err, errlen, "host is too long");
                return -1;
            }
            copy_str(host, sizeof(host), hostport, hlen);
        }
    }

    for (char *p = host; *p != '\0'; p++) {
        *p = (char)tolower((unsigned char)*p);
    }
    copy_str(out->host, sizeof(out->host), host, strlen(host));
    if (port > 0) {
        out->port = port;
    }
    return 0;
}

int url_default_port(const char *scheme)
{
    if (strcmp(scheme, "https") == 0) {
        return 443;
    }
    if (strcmp(scheme, "http") == 0) {
        return 80;
    }
    return 0;
}

int url_parse_absolute(const char *input, struct url *out, char *err, size_t errlen)
{
    if (out == NULL) {
        return -1;
    }
    dmfm_memset(out, 0, sizeof(*out));
    if (input == NULL) {
        set_err(err, errlen, "empty URL");
        return -1;
    }

    size_t len = strlen(input);
    if (len == 0) {
        set_err(err, errlen, "empty URL");
        return -1;
    }
    if (len >= URL_MAX) {
        set_err(err, errlen, "URL is too long");
        return -1;
    }
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)input[i];
        if (c <= 0x20 || c == 0x7f) {
            set_err(err, errlen, "URL contains whitespace or control characters");
            return -1;
        }
    }

    const char *sep = strstr(input, "://");
    if (sep == NULL || sep == input) {
        set_err(err, errlen, "URL is missing a scheme (try https://)");
        return -1;
    }
    size_t scheme_len = (size_t)(sep - input);
    if (normalize_scheme(input, scheme_len, out->scheme, sizeof(out->scheme)) != 0 ||
        !allowed_scheme(out->scheme)) {
        set_err(err, errlen, "unsupported URL scheme");
        return -1;
    }

    const char *rest = sep + 3;
    const char *authority_end = rest;
    while (*authority_end != '\0' && *authority_end != '/' &&
           *authority_end != '?' && *authority_end != '#') {
        authority_end++;
    }

    if (authority_end > rest) {
        if (parse_authority(rest, (size_t)(authority_end - rest), out, err, errlen) != 0) {
            return -1;
        }
    }
    if (strcmp(out->scheme, "http") == 0 || strcmp(out->scheme, "https") == 0) {
        if (out->host[0] == '\0') {
            set_err(err, errlen, "URL has no host");
            return -1;
        }
        if (out->port == 0) {
            out->port = url_default_port(out->scheme);
        }
    }

    const char *path_start = authority_end;
    const char *frag = strchr(path_start, '#');
    size_t path_len = frag != NULL ? (size_t)(frag - path_start) : strlen(path_start);
    if (path_len == 0) {
        if (strcmp(out->scheme, "http") == 0 || strcmp(out->scheme, "https") == 0) {
            copy_str(out->path, sizeof(out->path), "/", 1);
        }
    } else if (path_start[0] == '?') {
        if (path_len + 1 >= sizeof(out->path)) {
            set_err(err, errlen, "URL path is too long");
            return -1;
        }
        out->path[0] = '/';
        copy_str(out->path + 1, sizeof(out->path) - 1, path_start, path_len);
    } else {
        if (path_len >= sizeof(out->path)) {
            set_err(err, errlen, "URL path is too long");
            return -1;
        }
        copy_str(out->path, sizeof(out->path), path_start, path_len);
    }
    if (frag != NULL) {
        copy_str(out->fragment, sizeof(out->fragment), frag + 1, strlen(frag + 1));
    }
    return 0;
}

int url_to_string(const struct url *u, char *out, size_t outlen)
{
    if (u == NULL || out == NULL || outlen == 0) {
        return -1;
    }
    size_t used = 0;
    if (strcmp(u->scheme, "file") == 0) {
        used = (size_t)snprintf(out, outlen, "file://%s", u->path);
    } else {
        int default_port = url_default_port(u->scheme);
        int show_port = u->port > 0 && u->port != default_port;
        const char *fmt = show_port ? "%s://%s:%d%s" : "%s://%s%s";
        if (strchr(u->host, ':') != NULL) {
            char hostpart[300];
            snprintf(hostpart, sizeof(hostpart), "[%s]", u->host);
            if (show_port) {
                used = (size_t)snprintf(out, outlen, "%s://%s:%d%s", u->scheme,
                                        hostpart, u->port, u->path);
            } else {
                used = (size_t)snprintf(out, outlen, "%s://%s%s", u->scheme,
                                        hostpart, u->path);
            }
        } else if (show_port) {
            used = (size_t)snprintf(out, outlen, fmt, u->scheme, u->host, u->port, u->path);
        } else {
            used = (size_t)snprintf(out, outlen, fmt, u->scheme, u->host, u->path);
        }
    }
    if (used >= outlen) {
        return -1;
    }
    if (u->fragment[0] != '\0' && strcmp(u->scheme, "file") != 0) {
        size_t flen = strlen(u->fragment);
        if (used + 1 + flen >= outlen) {
            return -1;
        }
        out[used++] = '#';
        dmfm_memcpy(out + used, u->fragment, flen + 1);
        used += flen;
    }
    return 0;
}

int url_is_http(const struct url *u)
{
    return u != NULL &&
           (strcmp(u->scheme, "http") == 0 || strcmp(u->scheme, "https") == 0);
}

/* Remove '.' and '..' segments from a path portion, keeping a leading '/'. */
static void remove_dot_segments(const char *path, char *out, size_t cap)
{
    char work[1024];
    copy_str(work, sizeof(work), path, strlen(path));

    char *query = strchr(work, '?');
    char query_buf[512];
    query_buf[0] = '\0';
    if (query != NULL) {
        copy_str(query_buf, sizeof(query_buf), query, strlen(query));
        *query = '\0';
    }

    const char *segments[128];
    int nseg = 0;
    char *p = work;
    int absolute = (*p == '/');
    while (*p != '\0') {
        while (*p == '/') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        char *start = p;
        while (*p != '\0' && *p != '/') {
            p++;
        }
        if (*p == '/') {
            *p++ = '\0';
        }
        if (strcmp(start, ".") == 0) {
            continue;
        }
        if (strcmp(start, "..") == 0) {
            if (nseg > 0) {
                nseg--;
            }
            continue;
        }
        if (nseg < (int)(sizeof(segments) / sizeof(segments[0]))) {
            segments[nseg++] = start;
        }
    }

    size_t used = 0;
    if (absolute && used + 1 < cap) {
        out[used++] = '/';
    }
    for (int i = 0; i < nseg; i++) {
        size_t slen = strlen(segments[i]);
        if (used + slen + 2 >= cap) {
            break;
        }
        if (used > 0 && out[used - 1] != '/') {
            out[used++] = '/';
        }
        dmfm_memcpy(out + used, segments[i], slen);
        used += slen;
    }
    if (used == 0 && absolute && cap > 1) {
        out[used++] = '/';
    }
    size_t qlen = strlen(query_buf);
    if (qlen > 0 && used + qlen < cap) {
        dmfm_memcpy(out + used, query_buf, qlen);
        used += qlen;
    }
    out[used] = '\0';
}

int url_resolve(const char *base, const char *ref, struct url *out, char *err, size_t errlen)
{
    if (ref == NULL) {
        set_err(err, errlen, "empty link");
        return -1;
    }
    while (*ref == ' ' || *ref == '\t' || *ref == '\r' || *ref == '\n') {
        ref++;
    }
    size_t rlen = strlen(ref);
    while (rlen > 0 && (ref[rlen - 1] == ' ' || ref[rlen - 1] == '\t' ||
                        ref[rlen - 1] == '\r' || ref[rlen - 1] == '\n')) {
        rlen--;
    }
    if (rlen == 0 || (rlen == 1 && ref[0] == '#')) {
        return url_parse_absolute(base, out, err, errlen);
    }

    /* Does ref already have a scheme? */
    int has_scheme = 0;
    for (size_t i = 0; i < rlen; i++) {
        unsigned char c = (unsigned char)ref[i];
        if (c == ':') {
            has_scheme = i > 0;
            break;
        }
        if (!(isalnum(c) || c == '+' || c == '-' || c == '.')) {
            break;
        }
    }
    if (has_scheme) {
        char tmp[URL_MAX];
        if (rlen >= sizeof(tmp)) {
            set_err(err, errlen, "link is too long");
            return -1;
        }
        copy_str(tmp, sizeof(tmp), ref, rlen);
        return url_parse_absolute(tmp, out, err, errlen);
    }

    if (rlen >= 2 && ref[0] == '/' && ref[1] == '/') {
        struct url b;
        if (url_parse_absolute(base, &b, err, errlen) != 0) {
            return -1;
        }
        char tmp[URL_MAX];
        if (snprintf(tmp, sizeof(tmp), "%s:%.*s", b.scheme, (int)rlen, ref) >= (int)sizeof(tmp)) {
            set_err(err, errlen, "link is too long");
            return -1;
        }
        return url_parse_absolute(tmp, out, err, errlen);
    }

    struct url b;
    if (url_parse_absolute(base, &b, err, errlen) != 0) {
        return -1;
    }

    char path[1024];
    char frag[256];
    frag[0] = '\0';
    const char *hash = memchr(ref, '#', rlen);
    size_t main_len = hash != NULL ? (size_t)(hash - ref) : rlen;
    if (hash != NULL) {
        size_t flen = rlen - main_len - 1;
        copy_str(frag, sizeof(frag), hash + 1, flen);
    }

    if (main_len == 0) {
        /* Only a fragment (or empty). */
        copy_str(path, sizeof(path), b.path, strlen(b.path));
    } else if (ref[0] == '?') {
        /* Replace query, keep path. */
        const char *q = strchr(b.path, '?');
        size_t plen = q != NULL ? (size_t)(q - b.path) : strlen(b.path);
        if (plen + main_len >= sizeof(path)) {
            set_err(err, errlen, "link path is too long");
            return -1;
        }
        dmfm_memcpy(path, b.path, plen);
        dmfm_memcpy(path + plen, ref, main_len);
        path[plen + main_len] = '\0';
    } else if (ref[0] == '/') {
        if (main_len >= sizeof(path)) {
            set_err(err, errlen, "link path is too long");
            return -1;
        }
        copy_str(path, sizeof(path), ref, main_len);
    } else {
        /* Merge with the base directory. */
        char base_dir[1024];
        const char *q = strchr(b.path, '?');
        size_t bplen = q != NULL ? (size_t)(q - b.path) : strlen(b.path);
        size_t dir_len = bplen;
        while (dir_len > 0 && b.path[dir_len - 1] != '/') {
            dir_len--;
        }
        if (dir_len == 0) {
            copy_str(base_dir, sizeof(base_dir), "/", 1);
        } else {
            copy_str(base_dir, sizeof(base_dir), b.path, dir_len);
        }
        if (strlen(base_dir) + main_len >= sizeof(path)) {
            set_err(err, errlen, "link path is too long");
            return -1;
        }
        size_t blen = strlen(base_dir);
        dmfm_memcpy(path, base_dir, blen);
        dmfm_memcpy(path + blen, ref, main_len);
        path[blen + main_len] = '\0';
    }

    char clean[1024];
    remove_dot_segments(path, clean, sizeof(clean));

    struct url result = b;
    copy_str(result.path, sizeof(result.path), clean, strlen(clean));
    if (result.path[0] == '\0') {
        copy_str(result.path, sizeof(result.path), "/", 1);
    }
    copy_str(result.fragment, sizeof(result.fragment), frag, strlen(frag));
    *out = result;
    return 0;
}

int url_normalize_input(const char *input, struct url *out, char *err, size_t errlen)
{
    if (input == NULL) {
        set_err(err, errlen, "empty address");
        return -1;
    }
    while (*input == ' ' || *input == '\t' || *input == '\r' || *input == '\n') {
        input++;
    }
    size_t len = strlen(input);
    while (len > 0 && (input[len - 1] == ' ' || input[len - 1] == '\t' ||
                       input[len - 1] == '\r' || input[len - 1] == '\n')) {
        len--;
    }
    if (len == 0) {
        set_err(err, errlen, "empty address");
        return -1;
    }
    if (len >= URL_MAX) {
        set_err(err, errlen, "address is too long");
        return -1;
    }
    char tmp[URL_MAX];
    copy_str(tmp, sizeof(tmp), input, len);

    /* Leave absolute URLs with a known scheme alone. */
    const char *colon = strchr(tmp, ':');
    if (colon != NULL) {
        char scheme[16];
        size_t slen = (size_t)(colon - tmp);
        if (slen > 0 && slen < sizeof(scheme)) {
            if (normalize_scheme(tmp, slen, scheme, sizeof(scheme)) == 0 &&
                allowed_scheme(scheme) &&
                (strncmp(colon, "://", 3) == 0)) {
                return url_parse_absolute(tmp, out, err, errlen);
            }
        }
    }

    if (strncmp(tmp, "//", 2) == 0) {
        char full[URL_MAX];
        if (snprintf(full, sizeof(full), "https:%s", tmp) >= (int)sizeof(full)) {
            set_err(err, errlen, "address is too long");
            return -1;
        }
        return url_parse_absolute(full, out, err, errlen);
    }

    char full[URL_MAX];
    if (snprintf(full, sizeof(full), "https://%s", tmp) >= (int)sizeof(full)) {
        set_err(err, errlen, "address is too long");
        return -1;
    }
    return url_parse_absolute(full, out, err, errlen);
}
