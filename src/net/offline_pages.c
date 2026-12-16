#include "net/offline_pages.h"

#include "platform/dmfm.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

static void set_err(char *err, size_t errlen, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

static void set_err(char *err, size_t errlen, const char *fmt, ...)
{
    if (err == NULL || errlen == 0) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errlen, fmt, ap);
    va_end(ap);
}

const char *offline_pages_dir(void)
{
    const char *env = getenv("NAVINET_PAGES_DIR");
    if (env != NULL && env[0] != '\0') {
        return env;
    }
    return OFFLINE_PAGES_DIR_DEFAULT;
}

bool offline_url_is_pages(const struct url *u)
{
    return u != NULL && strcmp(u->scheme, "navinet") == 0 &&
           strcmp(u->host, "pages") == 0;
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static void append_path(char *out, size_t cap, size_t *used, const char *segment,
                        size_t len, char *err, size_t errlen)
{
    if (*used > 0 && out[*used - 1] != '/') {
        if (*used + 1 >= cap) {
            set_err(err, errlen, "offline page path is too long");
            *used = cap;
            return;
        }
        out[(*used)++] = '/';
    }
    if (*used + len >= cap) {
        set_err(err, errlen, "offline page path is too long");
        *used = cap;
        return;
    }
    dmfm_memcpy(out + *used, segment, len);
    *used += len;
    out[*used] = '\0';
}

int offline_url_to_path(const char *url, char *out, size_t cap, char *err,
                        size_t errlen)
{
    if (out == NULL || cap == 0) {
        return -1;
    }
    out[0] = '\0';
    if (err != NULL && errlen > 0) {
        err[0] = '\0';
    }
    struct url u;
    char uerr[128];
    if (url_parse_absolute(url, &u, uerr, sizeof(uerr)) != 0) {
        set_err(err, errlen, "invalid offline URL: %s",
                uerr[0] != '\0' ? uerr : "parse error");
        return -1;
    }
    if (!offline_url_is_pages(&u)) {
        set_err(err, errlen, "not an offline pages URL");
        return -1;
    }
    const char *root = offline_pages_dir();
    int n = snprintf(out, cap, "%s", root);
    if (n < 0 || (size_t)n >= cap) {
        set_err(err, errlen, "offline pages directory path is too long");
        return -1;
    }
    size_t used = (size_t)n;
    while (used > 1 && out[used - 1] == '/') {
        out[--used] = '\0';
    }

    const char *path = u.path;
    if (path == NULL || path[0] == '\0') {
        return 0;
    }
    const char *query = strchr(path, '?');
    size_t path_len = query != NULL ? (size_t)(query - path) : strlen(path);
    size_t i = 0;
    while (i < path_len) {
        while (i < path_len && path[i] == '/') {
            i++;
        }
        if (i >= path_len) {
            break;
        }
        size_t start = i;
        while (i < path_len && path[i] != '/') {
            i++;
        }
        size_t raw_len = i - start;
        char segment[256];
        size_t seg_len = 0;
        for (size_t j = 0; j < raw_len; j++) {
            unsigned char c = (unsigned char)path[start + j];
            if (c == '%' && j + 2 < raw_len &&
                hex_value(path[start + j + 1]) >= 0 &&
                hex_value(path[start + j + 2]) >= 0) {
                c = (unsigned char)((hex_value(path[start + j + 1]) << 4) |
                                    hex_value(path[start + j + 2]));
                j += 2;
            }
            if (c == 0 || c == '/' || c == '\\' || c < 0x20 || c == 0x7f) {
                set_err(err, errlen, "invalid character in offline page path");
                return -1;
            }
            if (seg_len + 1 >= sizeof(segment)) {
                set_err(err, errlen, "offline path segment is too long");
                return -1;
            }
            segment[seg_len++] = (char)c;
        }
        segment[seg_len] = '\0';
        if (strcmp(segment, ".") == 0) {
            continue;
        }
        if (strcmp(segment, "..") == 0) {
            set_err(err, errlen, "offline page path traversal is not allowed");
            return -1;
        }
        append_path(out, cap, &used, segment, seg_len, err, errlen);
        if (used >= cap) {
            return -1;
        }
    }
    return 0;
}

int offline_resolve_url(const char *url, char *out_path, size_t cap, bool *is_dir,
                        long long *file_size, char *err, size_t errlen)
{
    char built[OFFLINE_PATH_MAX];
    if (offline_url_to_path(url, built, sizeof(built), err, errlen) != 0) {
        return -1;
    }
    char root_real[PATH_MAX];
    if (realpath(offline_pages_dir(), root_real) == NULL) {
        set_err(err, errlen, "offline pages directory not found: %s",
                strerror(errno));
        return -1;
    }
    char resolved[PATH_MAX];
    if (realpath(built, resolved) == NULL) {
        if (errno == ENOENT) {
            set_err(err, errlen, "Offline page not found: %s", url);
        } else {
            set_err(err, errlen, "Cannot resolve offline page: %s", strerror(errno));
        }
        return -1;
    }
    size_t rlen = strlen(root_real);
    bool root_is_fsroot = rlen == 1 && root_real[0] == '/';
    bool inside = false;
    if (root_is_fsroot) {
        inside = resolved[0] == '/';
    } else if (strncmp(resolved, root_real, rlen) == 0 &&
               (resolved[rlen] == '/' || resolved[rlen] == '\0')) {
        inside = true;
    }
    if (!inside) {
        set_err(err, errlen, "offline path escapes pages directory");
        return -1;
    }
    struct stat st;
    if (stat(resolved, &st) != 0) {
        set_err(err, errlen, "Cannot read offline page: %s", strerror(errno));
        return -1;
    }
    if (out_path != NULL && cap > 0) {
        if (strlen(resolved) >= cap) {
            set_err(err, errlen, "offline page path is too long");
            return -1;
        }
        snprintf(out_path, cap, "%s", resolved);
    }
    if (is_dir != NULL) {
        *is_dir = S_ISDIR(st.st_mode);
    }
    if (file_size != NULL) {
        *file_size = (long long)st.st_size;
    }
    return 0;
}

int offline_read_url(const char *url, size_t max_bytes, unsigned char **out,
                     size_t *out_len, char *err, size_t errlen)
{
    if (out == NULL || out_len == NULL) {
        set_err(err, errlen, "invalid offline read request");
        return -1;
    }
    *out = NULL;
    *out_len = 0;
    char path[OFFLINE_PATH_MAX];
    bool is_dir = false;
    long long size = -1;
    if (offline_resolve_url(url, path, sizeof(path), &is_dir, &size, err, errlen) != 0) {
        return -1;
    }
    if (is_dir) {
        set_err(err, errlen, "Offline path is a directory");
        return -1;
    }
    if (size < 0 || (unsigned long long)size > max_bytes) {
        set_err(err, errlen, "Offline file is too large");
        return -1;
    }
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        set_err(err, errlen, "Cannot open offline file: %s", strerror(errno));
        return -1;
    }
    unsigned char *data = dmfm_malloc((size_t)size + 1);
    if (data == NULL) {
        fclose(f);
        set_err(err, errlen, "out of memory");
        return -1;
    }
    size_t got = 0;
    if (size > 0 && fread(data, 1, (size_t)size, f) != (size_t)size) {
        DMFM_FREE(data);
        fclose(f);
        set_err(err, errlen, "Cannot read offline file");
        return -1;
    }
    got = (size_t)size;
    fclose(f);
    data[got] = '\0';
    *out = data;
    *out_len = got;
    return 0;
}
