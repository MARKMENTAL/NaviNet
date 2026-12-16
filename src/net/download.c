#include "net/download.h"

#include "doc/document.h"
#include "net/url.h"
#include "platform/dmfm.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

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

static bool contains_ci(const char *haystack, const char *needle)
{
    return haystack != NULL && needle != NULL &&
           strcasestr(haystack, needle) != NULL;
}

const char *download_dir(void)
{
    const char *env = getenv("NAVINET_DOWNLOAD_DIR");
    if (env != NULL && env[0] != '\0') {
        return env;
    }
    return DOWNLOAD_DIR_DEFAULT;
}

static int mkdir_p(const char *path)
{
    if (path == NULL || path[0] == '\0') {
        return -1;
    }
    char tmp[DOWNLOAD_PATH_MAX];
    if (strlen(path) >= sizeof(tmp)) {
        return -1;
    }
    snprintf(tmp, sizeof(tmp), "%s", path);
    size_t len = strlen(tmp);
    while (len > 1 && tmp[len - 1] == '/') {
        tmp[--len] = '\0';
    }
    for (char *p = tmp + 1; *p != '\0'; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) {
                return -1;
            }
            *p = '/';
        }
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) {
        return -1;
    }
    return 0;
}

int download_ensure_dir(char *err, size_t errlen)
{
    const char *dir = download_dir();
    if (mkdir_p(dir) != 0) {
        set_err(err, errlen, "cannot create download directory: %s",
                strerror(errno));
        return -1;
    }
    return 0;
}

static const char *extension_for_type(const char *ctype)
{
    if (ctype == NULL) {
        return NULL;
    }
    if (contains_ci(ctype, "text/html") || contains_ci(ctype, "application/xhtml")) {
        return "html";
    }
    if (contains_ci(ctype, "text/plain")) {
        return "txt";
    }
    if (contains_ci(ctype, "text/css")) {
        return "css";
    }
    if (contains_ci(ctype, "javascript")) {
        return "js";
    }
    if (contains_ci(ctype, "application/json")) {
        return "json";
    }
    if (contains_ci(ctype, "image/jpeg")) {
        return "jpg";
    }
    if (contains_ci(ctype, "image/png")) {
        return "png";
    }
    if (contains_ci(ctype, "image/gif")) {
        return "gif";
    }
    if (contains_ci(ctype, "image/webp")) {
        return "webp";
    }
    if (contains_ci(ctype, "image/bmp")) {
        return "bmp";
    }
    if (contains_ci(ctype, "application/pdf")) {
        return "pdf";
    }
    if (contains_ci(ctype, "video/mp4")) {
        return "mp4";
    }
    if (contains_ci(ctype, "video/webm")) {
        return "webm";
    }
    if (contains_ci(ctype, "video/quicktime")) {
        return "mov";
    }
    if (contains_ci(ctype, "audio/mpeg")) {
        return "mp3";
    }
    if (contains_ci(ctype, "audio/ogg")) {
        return "ogg";
    }
    if (contains_ci(ctype, "application/zip")) {
        return "zip";
    }
    if (contains_ci(ctype, "gzip")) {
        return "gz";
    }
    return "bin";
}

static bool disposition_filename(const char *cd, char *out, size_t cap)
{
    if (cd == NULL || out == NULL || cap == 0) {
        return false;
    }
    const char *p = cd;
    while (*p != '\0') {
        while (*p == ' ' || *p == '\t' || *p == ';') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        if (strncasecmp(p, "filename", 8) == 0) {
            const char *q = p + 8;
            while (*q == ' ' || *q == '\t') {
                q++;
            }
            if (*q == '*') {
                /* filename*= is not part of basic DLI1. */
            } else if (*q == '=') {
                q++;
                while (*q == ' ' || *q == '\t') {
                    q++;
                }
                size_t len = 0;
                if (*q == '"' || *q == '\'') {
                    char quote = *q++;
                    while (*q != '\0' && *q != quote) {
                        char c = *q++;
                        if (c == '\\' && *q != '\0') {
                            c = *q++;
                        }
                        if (len + 1 < cap) {
                            out[len++] = c;
                        }
                    }
                } else {
                    while (*q != '\0' && *q != ';') {
                        if (len + 1 < cap) {
                            out[len++] = *q;
                        }
                        q++;
                    }
                    while (len > 0 && (out[len - 1] == ' ' || out[len - 1] == '\t')) {
                        len--;
                    }
                }
                out[len] = '\0';
                if (len > 0) {
                    return true;
                }
            }
        }
        while (*p != '\0' && *p != ';') {
            p++;
        }
    }
    return false;
}

static void percent_decode_path(const char *in, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return;
    }
    size_t o = 0;
    for (const char *p = in; *p != '\0' && o + 1 < cap;) {
        if (*p == '%' && isxdigit((unsigned char)p[1]) &&
            isxdigit((unsigned char)p[2])) {
            int hi = isdigit((unsigned char)p[1]) ? p[1] - '0'
                                                  : tolower((unsigned char)p[1]) - 'a' + 10;
            int lo = isdigit((unsigned char)p[2]) ? p[2] - '0'
                                                  : tolower((unsigned char)p[2]) - 'a' + 10;
            unsigned char c = (unsigned char)((hi << 4) | lo);
            out[o++] = (char)c;
            p += 3;
        } else {
            out[o++] = *p++;
        }
    }
    out[o] = '\0';
}

static bool url_basename(const char *url, char *out, size_t cap)
{
    struct url parsed;
    char err[64];
    if (url_parse_absolute(url, &parsed, err, sizeof(err)) != 0) {
        return false;
    }
    char *query = strchr(parsed.path, '?');
    if (query != NULL) {
        *query = '\0';
    }
    const char *last = strrchr(parsed.path, '/');
    const char *base = last != NULL ? last + 1 : parsed.path;
    if (base[0] == '\0') {
        return false;
    }
    char decoded[DOWNLOAD_NAME_MAX * 2];
    percent_decode_path(base, decoded, sizeof(decoded));
    const char *d_base = decoded;
    const char *slash = strrchr(decoded, '/');
    if (slash != NULL) {
        d_base = slash + 1;
    }
    const char *backslash = strrchr(d_base, '\\');
    if (backslash != NULL) {
        d_base = backslash + 1;
    }
    if (d_base[0] == '\0') {
        return false;
    }
    size_t dlen = strlen(d_base);
    if (dlen >= cap) {
        dlen = cap - 1;
    }
    dmfm_memcpy(out, d_base, dlen);
    out[dlen] = '\0';
    return true;
}

static void sanitize_filename(const char *in, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return;
    }
    const char *base = in != NULL ? in : "";
    const char *last_slash = strrchr(base, '/');
    if (last_slash != NULL) {
        base = last_slash + 1;
    }
    const char *last_backslash = strrchr(base, '\\');
    if (last_backslash != NULL) {
        base = last_backslash + 1;
    }
    size_t o = 0;
    while (*base != '\0' && o + 1 < cap) {
        unsigned char c = (unsigned char)*base++;
        if (c < 0x20 || c == 0x7f) {
            c = '_';
        } else if (strchr("<>:\"/\\|?*", (int)c) != NULL) {
            c = '_';
        }
        out[o++] = (char)c;
    }
    while (o > 0 && (out[o - 1] == '.' || out[o - 1] == ' ')) {
        o--;
    }
    size_t start = 0;
    while (start < o && out[start] == ' ') {
        start++;
    }
    if (start > 0 && o > start) {
        dmfm_memmove(out, out + start, o - start);
        o -= start;
    }
    out[o] = '\0';
    if (o == 0 || strcmp(out, ".") == 0 || strcmp(out, "..") == 0) {
        snprintf(out, cap, "download");
    }
}

int download_pick_filename(const char *url, const char *content_type,
                           const char *content_disposition, char *out,
                           size_t out_cap)
{
    if (out == NULL || out_cap == 0) {
        return -1;
    }
    char candidate[DOWNLOAD_NAME_MAX];
    candidate[0] = '\0';
    if (!disposition_filename(content_disposition, candidate, sizeof(candidate))) {
        if (!url_basename(url, candidate, sizeof(candidate))) {
            candidate[0] = '\0';
        }
    }
    char clean[DOWNLOAD_NAME_MAX];
    sanitize_filename(candidate, clean, sizeof(clean));
    const char *ext = extension_for_type(content_type);
    size_t len = strlen(clean);
    if (ext != NULL && strchr(clean, '.') == NULL) {
        size_t elen = strlen(ext);
        if (len + 1 + elen < sizeof(clean)) {
            clean[len++] = '.';
            dmfm_memcpy(clean + len, ext, elen);
            len += elen;
            clean[len] = '\0';
        }
    }
    if (len >= out_cap) {
        len = out_cap - 1;
    }
    dmfm_memcpy(out, clean, len);
    out[len] = '\0';
    return 0;
}

int download_begin(const char *url, const char *content_type,
                   const char *content_disposition, char *saved_path,
                   size_t saved_cap, char *temp_path, size_t temp_cap,
                   char *filename, size_t filename_cap, FILE **file, char *err,
                   size_t errlen)
{
    if (file == NULL || saved_path == NULL || temp_path == NULL ||
        filename == NULL) {
        set_err(err, errlen, "invalid download destination");
        return -1;
    }
    *file = NULL;
    saved_path[0] = '\0';
    temp_path[0] = '\0';
    filename[0] = '\0';
    if (download_ensure_dir(err, errlen) != 0) {
        return -1;
    }
    char name[DOWNLOAD_NAME_MAX];
    if (download_pick_filename(url, content_type, content_disposition, name,
                               sizeof(name)) != 0) {
        set_err(err, errlen, "cannot determine download filename");
        return -1;
    }
    const char *dir = download_dir();
    char final_path[DOWNLOAD_PATH_MAX];
    int n = snprintf(final_path, sizeof(final_path), "%s/%s", dir, name);
    if (n < 0 || (size_t)n >= sizeof(final_path)) {
        set_err(err, errlen, "download path is too long");
        return -1;
    }
    if (access(final_path, F_OK) == 0) {
        const char *dot = strrchr(name, '.');
        size_t base_len = strlen(name);
        const char *ext = "";
        if (dot != NULL && dot != name) {
            base_len = (size_t)(dot - name);
            ext = dot;
        }
        bool found = false;
        for (int i = 1; i < 10000; i++) {
            n = snprintf(final_path, sizeof(final_path), "%s/%.*s-%d%s", dir,
                         (int)base_len, name, i, ext);
            if (n < 0 || (size_t)n >= sizeof(final_path)) {
                set_err(err, errlen, "download path is too long");
                return -1;
            }
            if (access(final_path, F_OK) != 0) {
                found = true;
                break;
            }
        }
        if (!found) {
            set_err(err, errlen, "too many downloads with this filename");
            return -1;
        }
    }
    n = snprintf(temp_path, temp_cap, "%s.part", final_path);
    if (n < 0 || (size_t)n >= temp_cap) {
        set_err(err, errlen, "download temp path is too long");
        return -1;
    }
    FILE *fp = fopen(temp_path, "wb");
    if (fp == NULL) {
        set_err(err, errlen, "cannot create download file: %s", strerror(errno));
        temp_path[0] = '\0';
        return -1;
    }
    snprintf(saved_path, saved_cap, "%s", final_path);
    snprintf(filename, filename_cap, "%s", name);
    *file = fp;
    return 0;
}

void download_abort(const char *temp_path, FILE **file)
{
    if (file != NULL && *file != NULL) {
        fclose(*file);
        *file = NULL;
    }
    if (temp_path != NULL && temp_path[0] != '\0') {
        remove(temp_path);
    }
}

int download_commit(const char *temp_path, const char *saved_path, FILE **file,
                    char *err, size_t errlen)
{
    if (file != NULL && *file != NULL) {
        if (fflush(*file) != 0) {
            set_err(err, errlen, "cannot flush download: %s", strerror(errno));
            fclose(*file);
            *file = NULL;
            if (temp_path != NULL) {
                remove(temp_path);
            }
            return -1;
        }
        if (fclose(*file) != 0) {
            set_err(err, errlen, "cannot close download: %s", strerror(errno));
            *file = NULL;
            if (temp_path != NULL) {
                remove(temp_path);
            }
            return -1;
        }
        *file = NULL;
    }
    if (rename(temp_path, saved_path) != 0) {
        set_err(err, errlen, "cannot save download: %s", strerror(errno));
        remove(temp_path);
        return -1;
    }
    return 0;
}

static const char *own(struct document *doc, const char *text)
{
    if (text == NULL) {
        text = "";
    }
    return doc_strdup_len(doc, text, strlen(text));
}

static void add_text(struct document *doc, enum block_kind kind, enum text_style style,
                     const char *text)
{
    const char *copy = own(doc, text);
    if (copy != NULL) {
        doc_add_text(doc, kind, style, copy);
    }
}

struct document *download_result_document(const char *url, const char *saved_path,
                                          const char *filename, size_t bytes)
{
    struct document *doc = doc_create("", "");
    if (doc == NULL) {
        return NULL;
    }
    doc->url = own(doc, url);
    doc->title = own(doc, "Download complete");
    add_text(doc, BLOCK_H1, STYLE_BODY, "Download complete");
    add_text(doc, BLOCK_P, STYLE_MUTED, url);
    doc_add_block(doc, BLOCK_HR);
    char line[DOWNLOAD_PATH_MAX + 64];
    snprintf(line, sizeof(line), "File: %s", filename != NULL ? filename : "");
    add_text(doc, BLOCK_P, STYLE_BODY, line);
    snprintf(line, sizeof(line), "Size: %zu bytes", bytes);
    add_text(doc, BLOCK_P, STYLE_BODY, line);
    snprintf(line, sizeof(line), "Saved to: %s", saved_path != NULL ? saved_path : "");
    add_text(doc, BLOCK_P, STYLE_MUTED, line);
    return doc;
}
