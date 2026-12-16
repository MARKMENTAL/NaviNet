#include "net/cookie.h"

#include "platform/dmfm.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static size_t request_path_length(const char *path)
{
    if (path == NULL) {
        return 0;
    }
    const char *query = strchr(path, '?');
    return query != NULL ? (size_t)(query - path) : strlen(path);
}

static void trim_span(const char **start, const char **end)
{
    while (*start < *end && (**start == ' ' || **start == '\t')) {
        (*start)++;
    }
    while (*end > *start && ((*end)[-1] == ' ' || (*end)[-1] == '\t')) {
        (*end)--;
    }
}

static bool valid_cookie_name(const char *name, size_t len)
{
    if (len == 0 || len >= NET_COOKIE_NAME_MAX) {
        return false;
    }
    static const char separators[] = "()<>@,;:\\\"/[]?={}";
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c <= 0x20 || c >= 0x7f || c == '=' || strchr(separators, (int)c) != NULL) {
            return false;
        }
    }
    return true;
}

static bool valid_cookie_value(const char *value, size_t len)
{
    if (len >= NET_COOKIE_VALUE_MAX) {
        return false;
    }
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)value[i];
        if (c < 0x21 || c > 0x7e || c == ';') {
            return false;
        }
    }
    return true;
}

static void copy_host_lower(const char *host, char *out, size_t cap)
{
    size_t i = 0;
    while (host[i] != '\0' && i + 1 < cap) {
        out[i] = (char)tolower((unsigned char)host[i]);
        i++;
    }
    out[i] = '\0';
}

static void default_cookie_path(const char *request_path, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return;
    }
    size_t len = request_path_length(request_path);
    if (len == 0 || request_path == NULL || request_path[0] != '/') {
        out[0] = '/';
        out[1] = '\0';
        return;
    }
    size_t last_slash = 0;
    for (size_t i = 0; i < len; i++) {
        if (request_path[i] == '/') {
            last_slash = i;
        }
    }
    if (last_slash == 0) {
        out[0] = '/';
        out[1] = '\0';
        return;
    }
    size_t plen = last_slash;
    if (plen >= cap) {
        plen = cap - 1;
    }
    dmfm_memcpy(out, request_path, plen);
    out[plen] = '\0';
}

void net_cookie_jar_init(struct net_cookie_jar *jar)
{
    if (jar != NULL) {
        dmfm_memset(jar, 0, sizeof(*jar));
    }
}

void net_cookie_jar_store(struct net_cookie_jar *jar, const char *host,
                          const char *request_path, bool secure_transport,
                          const char *set_cookie_value)
{
    (void)secure_transport;
    if (jar == NULL || host == NULL || host[0] == '\0' || set_cookie_value == NULL) {
        return;
    }
    const char *semi = strchr(set_cookie_value, ';');
    const char *pair_end = semi != NULL ? semi : set_cookie_value + strlen(set_cookie_value);
    const char *eq = memchr(set_cookie_value, '=', (size_t)(pair_end - set_cookie_value));
    if (eq == NULL || eq == set_cookie_value) {
        return;
    }
    const char *name_start = set_cookie_value;
    const char *name_end = eq;
    trim_span(&name_start, &name_end);
    const char *value_start = eq + 1;
    const char *value_end = pair_end;
    trim_span(&value_start, &value_end);
    size_t name_len = (size_t)(name_end - name_start);
    size_t value_len = (size_t)(value_end - value_start);
    if (!valid_cookie_name(name_start, name_len) ||
        !valid_cookie_value(value_start, value_len)) {
        return;
    }

    char path[NET_COOKIE_PATH_MAX];
    char host_copy[NET_COOKIE_HOST_MAX];
    default_cookie_path(request_path, path, sizeof(path));
    if (strlen(host) >= sizeof(host_copy)) {
        return;
    }
    copy_host_lower(host, host_copy, sizeof(host_copy));

    bool secure = false;
    bool remove = false;
    const char *seg = semi != NULL ? semi + 1 : NULL;
    while (seg != NULL && *seg != '\0') {
        const char *next = strchr(seg, ';');
        const char *seg_end = next != NULL ? next : seg + strlen(seg);
        const char *s = seg;
        const char *e = seg_end;
        trim_span(&s, &e);
        size_t slen = (size_t)(e - s);
        if (slen == 6 && strncasecmp(s, "secure", 6) == 0) {
            secure = true;
        } else if (slen >= 7 && strncasecmp(s, "max-age", 7) == 0) {
            const char *eqp = memchr(s, '=', slen);
            if (eqp != NULL) {
                char numbuf[32];
                const char *ns = eqp + 1;
                const char *ne = e;
                trim_span(&ns, &ne);
                size_t nlen = (size_t)(ne - ns);
                if (nlen > 0 && nlen < sizeof(numbuf)) {
                    dmfm_memcpy(numbuf, ns, nlen);
                    numbuf[nlen] = '\0';
                    char *endp = NULL;
                    long age = strtol(numbuf, &endp, 10);
                    if (endp != numbuf && *endp == '\0' && age <= 0) {
                        remove = true;
                    }
                }
            }
        } else if (slen >= 4 && strncasecmp(s, "path", 4) == 0) {
            const char *eqp = memchr(s, '=', slen);
            if (eqp != NULL) {
                const char *ps = eqp + 1;
                const char *pe = e;
                trim_span(&ps, &pe);
                size_t plen = (size_t)(pe - ps);
                if (plen > 0 && *ps == '/' && plen < sizeof(path)) {
                    dmfm_memcpy(path, ps, plen);
                    path[plen] = '\0';
                }
            }
        }
        if (next == NULL) {
            break;
        }
        seg = next + 1;
    }

    int match = -1;
    int free_slot = -1;
    for (int i = 0; i < NET_COOKIE_MAX; i++) {
        struct net_cookie *c = &jar->cookies[i];
        if (!c->used) {
            if (free_slot < 0) {
                free_slot = i;
            }
            continue;
        }
        if (strcasecmp(c->host, host_copy) == 0 && strcmp(c->path, path) == 0 &&
            strncmp(c->name, name_start, name_len) == 0 && c->name[name_len] == '\0') {
            match = i;
            break;
        }
    }
    if (remove) {
        if (match >= 0) {
            jar->cookies[match].used = false;
        }
        return;
    }
    int slot = match >= 0 ? match : free_slot;
    if (slot < 0) {
        return;
    }
    struct net_cookie *c = &jar->cookies[slot];
    dmfm_memset(c, 0, sizeof(*c));
    c->used = true;
    c->secure = secure;
    snprintf(c->host, sizeof(c->host), "%s", host_copy);
    snprintf(c->path, sizeof(c->path), "%s", path);
    dmfm_memcpy(c->name, name_start, name_len);
    c->name[name_len] = '\0';
    dmfm_memcpy(c->value, value_start, value_len);
    c->value[value_len] = '\0';
}

static bool cookie_path_matches(const char *cookie_path, const char *request_path,
                                size_t request_path_len)
{
    size_t cplen = strlen(cookie_path);
    if (cplen == 0 || cplen > request_path_len) {
        return false;
    }
    if (strncmp(request_path, cookie_path, cplen) != 0) {
        return false;
    }
    if (cplen == request_path_len) {
        return true;
    }
    if (cookie_path[cplen - 1] == '/') {
        return true;
    }
    return request_path[cplen] == '/';
}

size_t net_cookie_build_header(const struct net_cookie_jar *jar, const char *host,
                               const char *request_path, bool secure_transport,
                               char *out, size_t out_cap)
{
    if (out == NULL || out_cap == 0) {
        return 0;
    }
    out[0] = '\0';
    if (jar == NULL || host == NULL || host[0] == '\0' || request_path == NULL) {
        return 0;
    }
    size_t path_len = request_path_length(request_path);
    size_t used = 0;
    for (int i = 0; i < NET_COOKIE_MAX; i++) {
        const struct net_cookie *c = &jar->cookies[i];
        if (!c->used) {
            continue;
        }
        if (c->secure && !secure_transport) {
            continue;
        }
        if (strcasecmp(c->host, host) != 0) {
            continue;
        }
        if (!cookie_path_matches(c->path, request_path, path_len)) {
            continue;
        }
        size_t nlen = strlen(c->name);
        size_t vlen = strlen(c->value);
        size_t need = nlen + 1 + vlen + (used > 0 ? 2 : 0);
        if (used + need + 1 > out_cap) {
            break;
        }
        if (used > 0) {
            out[used++] = ';';
            out[used++] = ' ';
        }
        dmfm_memcpy(out + used, c->name, nlen);
        used += nlen;
        out[used++] = '=';
        dmfm_memcpy(out + used, c->value, vlen);
        used += vlen;
        out[used] = '\0';
    }
    return used;
}
