#include "platform/dmfm.h"
#include "net/loader.h"

#include "doc/document.h"
#include "html/html_parse.h"
#include "image/image.h"
#include "net/charset.h"
#include "net/download.h"
#include "net/http.h"
#include "net/offline_pages.h"
#include "net/url.h"
#include "platform/log.h"

#include <ctype.h>
#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static const char *own(struct document *doc, const char *text)
{
    if (text == NULL) {
        text = "";
    }
    return doc_strdup_len(doc, text, strlen(text));
}

static void add_owned(struct document *doc, enum block_kind kind, enum text_style style,
                      const char *text)
{
    const char *copy = own(doc, text);
    if (copy != NULL) {
        doc_add_text(doc, kind, style, copy);
    }
}

struct document *message_document(const char *url, const char *heading, const char *message)
{
    struct document *doc = doc_create("", "");
    if (doc == NULL) {
        return NULL;
    }
    doc->url = own(doc, url);
    doc->title = own(doc, heading);

    add_owned(doc, BLOCK_H1, STYLE_BODY, heading);
    add_owned(doc, BLOCK_P, STYLE_MUTED, url);
    doc_add_block(doc, BLOCK_HR);
    add_owned(doc, BLOCK_P, STYLE_BODY, message);
    return doc;
}

struct document *error_document(const char *url, const char *message)
{
    struct document *doc = message_document(url, "Cannot load page", message);
    if (doc == NULL) {
        return NULL;
    }
    add_owned(doc, BLOCK_P, STYLE_MUTED,
              "Press START to retry, or Y to enter another address.");
    return doc;
}

static bool contains_ci(const char *haystack, const char *needle)
{
    if (haystack == NULL) {
        return false;
    }
    return strcasestr(haystack, needle) != NULL;
}

static bool starts_with_html(const unsigned char *body, size_t len)
{
    size_t i = 0;
    while (i < len && (body[i] == ' ' || body[i] == '\t' || body[i] == '\r' ||
                       body[i] == '\n')) {
        i++;
    }
    return i < len && body[i] == '<';
}

#define IMAGE_MAX_DOWNLOAD (1536u * 1024u)
#define IMAGE_DECODED_BUDGET (8u * 1024u * 1024u)
#define IMAGE_MAX_FETCHES 20

static void load_document_images(struct document *doc, struct net_ctx *net, bool enabled)
{
    if (doc == NULL) {
        return;
    }
    size_t budget = IMAGE_DECODED_BUDGET;
    int attempts = 0;
    for (int i = 0; i < doc->nimages; i++) {
        struct image *img = doc->images[i];
        if (img == NULL) {
            continue;
        }
        if (!enabled) {
            img->failed = true;
            continue;
        }
        if (img->loaded && img->pixels != NULL) {
            continue;
        }
        if (img->url == NULL || img->url[0] == '\0') {
            img->failed = true;
            continue;
        }
        if (attempts >= IMAGE_MAX_FETCHES) {
            img->failed = true;
            continue;
        }
        attempts++;

        char ierr[160];
        ierr[0] = '\0';
        struct url parsed_img;
        bool img_offline =
            url_parse_absolute(img->url, &parsed_img, ierr, sizeof(ierr)) == 0 &&
            offline_url_is_pages(&parsed_img);
        if (img_offline) {
            unsigned char *data = NULL;
            size_t data_len = 0;
            if (offline_read_url(img->url, IMAGE_MAX_DOWNLOAD, &data, &data_len, ierr,
                                 sizeof(ierr)) != 0) {
                log_info("image %s: %s", img->url,
                         ierr[0] != '\0' ? ierr : "offline read failed");
                img->failed = true;
                continue;
            }
            int w = 0;
            int h = 0;
            if (image_probe(data, data_len, &w, &h) != 0) {
                log_info("image %s: unsupported or too large", img->url);
                img->failed = true;
                DMFM_FREE(data);
                continue;
            }
            int ow = 0;
            int oh = 0;
            if (image_plan_size(w, h, IMAGE_INLINE_MAX_WIDTH, IMAGE_INLINE_MAX_HEIGHT,
                                (size_t)IMAGE_INLINE_MAX_WIDTH *
                                    (size_t)IMAGE_INLINE_MAX_HEIGHT,
                                &ow, &oh) != 0) {
                log_info("image %s: unsupported or too large", img->url);
                img->failed = true;
                DMFM_FREE(data);
                continue;
            }
            size_t need = (size_t)ow * (size_t)oh * sizeof(uint32_t);
            if (need > budget) {
                log_info("image %s: page image budget exceeded", img->url);
                img->failed = true;
                DMFM_FREE(data);
                continue;
            }
            if (image_decode_inline(img, data, data_len, ierr, sizeof(ierr)) != 0) {
                log_info("image %s: %s", img->url,
                         ierr[0] != '\0' ? ierr : "decode failed");
                img->failed = true;
                DMFM_FREE(data);
                continue;
            }
            budget -= need;
            DMFM_FREE(data);
            continue;
        }
        if (net == NULL) {
            img->failed = true;
            continue;
        }
        struct http_opts opts;
        dmfm_memset(&opts, 0, sizeof(opts));
        opts.timeout_ms = 15000;
        opts.max_body = IMAGE_MAX_DOWNLOAD;
        struct http_response resp;
        if (http_get(net, img->url, &opts, &resp, ierr, sizeof(ierr)) != 0) {
            log_info("image %s: %s", img->url, ierr[0] != '\0' ? ierr : "fetch failed");
            img->failed = true;
            continue;
        }
        if (resp.status < 200 || resp.status >= 300) {
            log_info("image %s: HTTP %d", img->url, resp.status);
            img->failed = true;
            http_response_free(&resp);
            continue;
        }
        int w = 0;
        int h = 0;
        if (image_probe(resp.body, resp.body_len, &w, &h) != 0) {
            log_info("image %s: unsupported or too large", img->url);
            img->failed = true;
            http_response_free(&resp);
            continue;
        }
        int ow = 0;
        int oh = 0;
        if (image_plan_size(w, h, IMAGE_INLINE_MAX_WIDTH, IMAGE_INLINE_MAX_HEIGHT,
                            (size_t)IMAGE_INLINE_MAX_WIDTH *
                                (size_t)IMAGE_INLINE_MAX_HEIGHT,
                            &ow, &oh) != 0) {
            log_info("image %s: unsupported or too large", img->url);
            img->failed = true;
            http_response_free(&resp);
            continue;
        }
        size_t need = (size_t)ow * (size_t)oh * sizeof(uint32_t);
        if (need > budget) {
            log_info("image %s: page image budget exceeded", img->url);
            img->failed = true;
            http_response_free(&resp);
            continue;
        }
        if (image_decode_inline(img, resp.body, resp.body_len, ierr, sizeof(ierr)) != 0) {
            log_info("image %s: %s", img->url, ierr[0] != '\0' ? ierr : "decode failed");
            img->failed = true;
            http_response_free(&resp);
            continue;
        }
        budget -= need;
        http_response_free(&resp);
    }
}

#define SCRIPT_MAX_BYTES (64u * 1024u)
#define SCRIPT_MAX_EXTERNAL 8

static void script_set_error(struct document *doc, struct doc_script *script,
                             const char *message)
{
    script->source = NULL;
    script->error = doc_strdup_len(doc, message, strlen(message));
}

static void load_external_scripts(struct document *doc, struct net_ctx *net)
{
    if (doc == NULL) {
        return;
    }
    int fetched = 0;
    for (int i = 0; i < doc->nscripts; i++) {
        struct doc_script *script = &doc->scripts[i];
        if (!script->external) {
            continue;
        }
        fetched++;
        if (fetched > SCRIPT_MAX_EXTERNAL) {
            script_set_error(doc, script, "too many external scripts (max 8)");
            continue;
        }
        if (script->src_url == NULL) {
            script_set_error(doc, script, "missing external script URL");
            continue;
        }
        struct url parsed;
        char uerr[128];
        uerr[0] = '\0';
        if (url_parse_absolute(script->src_url, &parsed, uerr, sizeof(uerr)) != 0 ||
            (!url_is_http(&parsed) && !offline_url_is_pages(&parsed))) {
            char msg[160];
            snprintf(msg, sizeof(msg), "invalid external script URL: %s",
                     uerr[0] != '\0' ? uerr : script->src_url);
            script_set_error(doc, script, msg);
            continue;
        }
        if (offline_url_is_pages(&parsed)) {
            unsigned char *data = NULL;
            size_t len = 0;
            char herr[160];
            herr[0] = '\0';
            if (offline_read_url(script->src_url, SCRIPT_MAX_BYTES, &data, &len, herr,
                                 sizeof(herr)) != 0) {
                script_set_error(doc, script,
                                 herr[0] != '\0' ? herr : "offline script read failed");
                continue;
            }
            const char *copy = doc_strdup_len(doc, (const char *)data, len);
            DMFM_FREE(data);
            if (copy == NULL) {
                script_set_error(doc, script, "out of memory loading external script");
            } else {
                script->source = copy;
                script->error = NULL;
            }
            continue;
        }
        if (net == NULL) {
            script_set_error(doc, script, "network is not available for external script");
            continue;
        }
        struct http_opts opts;
        dmfm_memset(&opts, 0, sizeof(opts));
        opts.timeout_ms = 15000;
        opts.max_body = SCRIPT_MAX_BYTES;
        struct http_response resp;
        char herr[160];
        herr[0] = '\0';
        if (http_get(net, script->src_url, &opts, &resp, herr, sizeof(herr)) != 0) {
            char msg[200];
            snprintf(msg, sizeof(msg), "%s",
                     herr[0] != '\0' ? herr : "external script fetch failed");
            script_set_error(doc, script, msg);
            continue;
        }
        if (resp.status < 200 || resp.status >= 300) {
            char msg[80];
            snprintf(msg, sizeof(msg), "HTTP %d fetching external script", resp.status);
            script_set_error(doc, script, msg);
            http_response_free(&resp);
            continue;
        }
        if (resp.body_len > SCRIPT_MAX_BYTES) {
            script_set_error(doc, script, "external script exceeds 64 KB limit");
            http_response_free(&resp);
            continue;
        }
        if (resp.content_type != NULL && resp.content_type[0] != '\0' &&
            !contains_ci(resp.content_type, "text/crustscript") &&
            !contains_ci(resp.content_type, "text/plain") &&
            !contains_ci(resp.content_type, "application/octet-stream")) {
            char msg[160];
            snprintf(msg, sizeof(msg), "unsupported script content type: %s",
                     resp.content_type);
            script_set_error(doc, script, msg);
            http_response_free(&resp);
            continue;
        }
        const char *copy = doc_strdup_len(doc, (const char *)resp.body, resp.body_len);
        if (copy == NULL) {
            script_set_error(doc, script, "out of memory loading external script");
        } else {
            script->source = copy;
            script->error = NULL;
        }
        http_response_free(&resp);
    }
}

struct download_sink_ctx {
    bool active;
    bool force_download;
    FILE *file;
    char saved_path[DOWNLOAD_PATH_MAX];
    char temp_path[DOWNLOAD_PATH_MAX];
    char filename[DOWNLOAD_NAME_MAX];
    size_t bytes;
};

static bool disposition_is_attachment(const char *cd)
{
    if (cd == NULL) {
        return false;
    }
    while (*cd == ' ' || *cd == '\t') {
        cd++;
    }
    return strncasecmp(cd, "attachment", 10) == 0 &&
           (cd[10] == '\0' || cd[10] == ';' || cd[10] == ' ' || cd[10] == '\t');
}

static bool supported_image_type(const char *ct)
{
    if (ct == NULL || ct[0] == '\0') {
        return false;
    }
    return contains_ci(ct, "image/jpeg") || contains_ci(ct, "image/jpg") ||
           contains_ci(ct, "image/png") || contains_ci(ct, "image/gif") ||
           contains_ci(ct, "image/bmp");
}

static bool response_should_download(const struct http_response *head, bool force)
{
    if (head->status < 200 || head->status >= 300) {
        return false;
    }
    if (force || disposition_is_attachment(head->content_disposition)) {
        return true;
    }
    const char *ct = head->content_type;
    if (ct == NULL || ct[0] == '\0') {
        return false;
    }
    if (contains_ci(ct, "text/html") || contains_ci(ct, "application/xhtml") ||
        contains_ci(ct, "text/")) {
        return false;
    }
    if (supported_image_type(ct)) {
        return false;
    }
    return true;
}

static struct document *make_image_viewer_document(const char *url,
                                                   const unsigned char *body,
                                                   size_t body_len,
                                                   const char *content_type,
                                                   char *err, size_t errlen)
{
    struct document *doc = doc_create("", "");
    if (doc == NULL) {
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    struct image *img = doc_add_image(doc);
    if (img == NULL) {
        doc_free(doc);
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    char ierr[160];
    ierr[0] = '\0';
    if (image_decode(img, body, body_len, ierr, sizeof(ierr)) != 0) {
        char message[220];
        snprintf(message, sizeof(message), "Cannot view image: %s",
                 ierr[0] != '\0' ? ierr : "invalid image data");
        doc_free(doc);
        return error_document(url, message);
    }
    image_set_url(img, url);
    doc->viewer_image = img;
    doc->url = own(doc, url);
    char fname[160];
    if (download_pick_filename(url, content_type, NULL, fname, sizeof(fname)) == 0 &&
        fname[0] != '\0') {
        doc->title = own(doc, fname);
    } else {
        doc->title = own(doc, "Image");
    }
    return doc;
}

static int download_sink_headers(void *vctx, const char *final_url,
                                 const struct http_response *head, char *err,
                                 size_t errlen)
{
    struct download_sink_ctx *dc = vctx;
    if (!response_should_download(head, dc->force_download)) {
        return 0;
    }
    if (download_begin(final_url, head->content_type, head->content_disposition,
                       dc->saved_path, sizeof(dc->saved_path), dc->temp_path,
                       sizeof(dc->temp_path), dc->filename, sizeof(dc->filename),
                       &dc->file, err, errlen) != 0) {
        return -1;
    }
    dc->active = true;
    dc->bytes = 0;
    return 1;
}

static int download_sink_write(void *vctx, const unsigned char *data, size_t len,
                               char *err, size_t errlen)
{
    struct download_sink_ctx *dc = vctx;
    if (!dc->active || dc->file == NULL) {
        snprintf(err, errlen, "download sink unavailable");
        return -1;
    }
    if (len > DOWNLOAD_MAX_BYTES - dc->bytes) {
        snprintf(err, errlen, "download exceeds 64 MiB limit");
        return -1;
    }
    if (len > 0 && fwrite(data, 1, len, dc->file) != len) {
        snprintf(err, errlen, "download write failed");
        return -1;
    }
    dc->bytes += len;
    return 0;
}

static void download_sink_cleanup(struct download_sink_ctx *dc)
{
    if (dc->active || dc->file != NULL) {
        download_abort(dc->temp_path, &dc->file);
        dc->active = false;
    }
}

struct document *load_request_document(struct net_ctx *net, const char *url,
                                       const struct load_request *request,
                                       bool images_enabled, char *err, size_t errlen)
{
    enum http_method method = HTTP_METHOD_GET;
    const char *content_type = NULL;
    const char *body = NULL;
    size_t body_len = 0;
    if (request != NULL) {
        method = request->method;
        content_type = request->content_type;
        body = request->body;
        body_len = request->body_len;
    }
    struct download_sink_ctx dc;
    dmfm_memset(&dc, 0, sizeof(dc));
    struct http_response_policy policy;
    dmfm_memset(&policy, 0, sizeof(policy));
    policy.ctx = &dc;
    policy.on_headers = download_sink_headers;
    policy.on_write = download_sink_write;
    struct http_response resp;
    if (http_request_ex(net, method, url, content_type, body, body_len, NULL,
                        &policy, &resp, err, errlen) != 0) {
        download_sink_cleanup(&dc);
        return NULL;
    }

    if (dc.active) {
        if (download_commit(dc.temp_path, dc.saved_path, &dc.file, err, errlen) != 0) {
            dc.active = false;
            char message[256];
            snprintf(message, sizeof(message), "%s",
                     err[0] != '\0' ? err : "could not save download");
            struct document *doc = error_document(resp.final_url, message);
            http_response_free(&resp);
            if (doc == NULL) {
                snprintf(err, errlen, "out of memory");
            }
            return doc;
        }
        dc.active = false;
        struct document *doc =
            download_result_document(resp.final_url, dc.saved_path, dc.filename,
                                     dc.bytes);
        http_response_free(&resp);
        if (doc == NULL) {
            snprintf(err, errlen, "out of memory");
        }
        return doc;
    }
    download_sink_cleanup(&dc);

    if (resp.status >= 400) {
        char message[160];
        snprintf(message, sizeof(message),
                 "The server returned HTTP %d for this address.", resp.status);
        struct document *doc = error_document(resp.final_url, message);
        http_response_free(&resp);
        return doc;
    }

    const char *ctype = resp.content_type;
    if (supported_image_type(ctype)) {
        struct document *doc = make_image_viewer_document(
            resp.final_url, resp.body, resp.body_len, ctype, err, errlen);
        http_response_free(&resp);
        return doc;
    }
    bool is_html = false;
    bool is_plain = false;
    if (ctype == NULL || ctype[0] == '\0') {
        is_html = starts_with_html(resp.body, resp.body_len);
        int pw = 0;
        int ph = 0;
        if (!is_html && image_probe(resp.body, resp.body_len, &pw, &ph) == 0) {
            struct document *doc = make_image_viewer_document(
            resp.final_url, resp.body, resp.body_len, ctype, err, errlen);
            http_response_free(&resp);
            return doc;
        }
        is_plain = !is_html;
    } else if (contains_ci(ctype, "text/html") || contains_ci(ctype, "application/xhtml")) {
        is_html = true;
    } else if (contains_ci(ctype, "text/plain")) {
        is_plain = true;
    } else if (contains_ci(ctype, "text/")) {
        is_plain = true;
    } else {
        char message[220];
        snprintf(message, sizeof(message), "Unsupported content type: %s",
                 ctype != NULL ? ctype : "(none)");
        struct document *doc = error_document(resp.final_url, message);
        http_response_free(&resp);
        return doc;
    }

    char charset[64];
    charset_from_content_type(ctype, charset, sizeof(charset));
    if (is_html && charset[0] == '\0') {
        charset_sniff_html(resp.body, resp.body_len, charset, sizeof(charset));
    }

    size_t utf8_len = 0;
    char *utf8 = charset_to_utf8(resp.body, resp.body_len, charset, &utf8_len);
    if (utf8 == NULL) {
        snprintf(err, errlen, "out of memory");
        http_response_free(&resp);
        return NULL;
    }

    struct url parsed;
    const char *fallback_title = resp.final_url;
    if (url_parse_absolute(resp.final_url, &parsed, err, errlen) == 0 &&
        parsed.host[0] != '\0') {
        fallback_title = parsed.host;
    }

    struct document *doc;
    if (is_html) {
        doc = html_parse_document(utf8, utf8_len, resp.final_url, fallback_title);
        if (doc != NULL) {
            load_document_images(doc, net, images_enabled);
            load_external_scripts(doc, net);
        }
    } else if (is_plain) {
        doc = doc_create("", "");
        if (doc != NULL) {
            doc->url = own(doc, resp.final_url);
            doc->title = own(doc, fallback_title);
            const char *text = doc_strdup_len(doc, utf8, utf8_len);
            if (text != NULL) {
                doc_add_text(doc, BLOCK_PRE, STYLE_CODE, text);
            }
        }
    } else {
        doc = NULL;
    }

    DMFM_FREE(utf8);
    http_response_free(&resp);

    if (doc == NULL) {
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    return doc;
}

struct document *load_url_document(struct net_ctx *net, const char *url,
                                   bool images_enabled, char *err, size_t errlen)
{
    return load_request_document(net, url, NULL, images_enabled, err, errlen);
}

#define OFFLINE_MAX_PAGE_BYTES (2u * 1024u * 1024u)
#define OFFLINE_LISTING_MAX 256

static const char *offline_extension(const char *path)
{
    if (path == NULL) {
        return "";
    }
    const char *slash = strrchr(path, '/');
    const char *base = slash != NULL ? slash + 1 : path;
    const char *dot = strrchr(base, '.');
    if (dot == NULL || dot == base) {
        return "";
    }
    return dot + 1;
}

static bool offline_ext_in(const char *ext, const char *const *list, int n)
{
    for (int i = 0; i < n; i++) {
        if (strcasecmp(ext, list[i]) == 0) {
            return true;
        }
    }
    return false;
}

static const char *offline_image_mime(const char *ext)
{
    if (strcasecmp(ext, "jpg") == 0 || strcasecmp(ext, "jpeg") == 0) {
        return "image/jpeg";
    }
    if (strcasecmp(ext, "png") == 0) {
        return "image/png";
    }
    if (strcasecmp(ext, "gif") == 0) {
        return "image/gif";
    }
    if (strcasecmp(ext, "bmp") == 0) {
        return "image/bmp";
    }
    return NULL;
}

static void offline_title_from_url(const char *url, char *out, size_t cap)
{
    struct url u;
    char err[64];
    if (url_parse_absolute(url, &u, err, sizeof(err)) != 0 || cap == 0) {
        snprintf(out, cap, "%s", "Offline page");
        return;
    }
    char *query = strchr(u.path, '?');
    if (query != NULL) {
        *query = '\0';
    }
    size_t len = strlen(u.path);
    while (len > 1 && u.path[len - 1] == '/') {
        u.path[--len] = '\0';
    }
    const char *base = strrchr(u.path, '/');
    base = base != NULL ? base + 1 : u.path;
    if (base[0] == '\0') {
        base = "Offline page";
    }
    snprintf(out, cap, "%s", base);
}

static bool offline_make_dir_url(const char *input, char *out, size_t cap)
{
    struct url u;
    char err[64];
    if (url_parse_absolute(input, &u, err, sizeof(err)) != 0) {
        return false;
    }
    char *query = strchr(u.path, '?');
    if (query != NULL) {
        *query = '\0';
    }
    u.fragment[0] = '\0';
    size_t len = strlen(u.path);
    if (len == 0) {
        snprintf(u.path, sizeof(u.path), "/");
        len = 1;
    }
    if (u.path[len - 1] != '/') {
        if (len + 1 >= sizeof(u.path)) {
            return false;
        }
        u.path[len++] = '/';
        u.path[len] = '\0';
    }
    return url_to_string(&u, out, cap) == 0;
}

static bool offline_parent_url(const char *canonical, char *out, size_t cap)
{
    struct url u;
    char err[64];
    if (url_parse_absolute(canonical, &u, err, sizeof(err)) != 0) {
        return false;
    }
    size_t len = strlen(u.path);
    if (len > 1 && u.path[len - 1] == '/') {
        u.path[--len] = '\0';
    }
    if (len <= 1) {
        return false;
    }
    char *slash = strrchr(u.path, '/');
    if (slash == NULL || slash == u.path) {
        snprintf(u.path, sizeof(u.path), "/");
    } else {
        slash[1] = '\0';
    }
    return url_to_string(&u, out, cap) == 0;
}

static void offline_url_encode_segment(const char *in, char *out, size_t cap)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t used = 0;
    if (out == NULL || cap == 0) {
        return;
    }
    for (const unsigned char *p = (const unsigned char *)in; *p != '\0'; p++) {
        unsigned char c = *p;
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            if (used + 1 < cap) {
                out[used++] = (char)c;
            }
        } else if (used + 3 < cap) {
            out[used++] = '%';
            out[used++] = hex[c >> 4];
            out[used++] = hex[c & 0x0f];
        } else {
            break;
        }
    }
    out[used] = '\0';
}

static struct document *offline_load_html_file(const char *doc_url,
                                               const char *file_url,
                                               long long file_size,
                                               bool images_enabled,
                                               struct net_ctx *net, char *err,
                                               size_t errlen)
{
    if (file_size > (long long)OFFLINE_MAX_PAGE_BYTES) {
        return error_document(doc_url, "Offline page is too large");
    }
    unsigned char *raw = NULL;
    size_t raw_len = 0;
    char ierr[200];
    ierr[0] = '\0';
    if (offline_read_url(file_url, OFFLINE_MAX_PAGE_BYTES, &raw, &raw_len, ierr,
                         sizeof(ierr)) != 0) {
        return error_document(doc_url, ierr[0] != '\0' ? ierr : "cannot read offline page");
    }
    char charset[64];
    charset_sniff_html(raw, raw_len, charset, sizeof(charset));
    size_t utf8_len = 0;
    char *utf8 = charset_to_utf8(raw, raw_len, charset, &utf8_len);
    DMFM_FREE(raw);
    if (utf8 == NULL) {
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    char title[200];
    offline_title_from_url(doc_url, title, sizeof(title));
    struct document *doc = html_parse_document(utf8, utf8_len, doc_url, title);
    DMFM_FREE(utf8);
    if (doc == NULL) {
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    load_document_images(doc, net, images_enabled);
    load_external_scripts(doc, net);
    return doc;
}

static struct document *offline_load_text_file(const char *url,
                                               const char *file_url,
                                               long long file_size, char *err,
                                               size_t errlen)
{
    if (file_size > (long long)OFFLINE_MAX_PAGE_BYTES) {
        return error_document(url, "Offline page is too large");
    }
    unsigned char *raw = NULL;
    size_t raw_len = 0;
    char ierr[200];
    ierr[0] = '\0';
    if (offline_read_url(file_url, OFFLINE_MAX_PAGE_BYTES, &raw, &raw_len, ierr,
                         sizeof(ierr)) != 0) {
        return error_document(url, ierr[0] != '\0' ? ierr : "cannot read offline page");
    }
    size_t utf8_len = 0;
    char *utf8 = charset_to_utf8(raw, raw_len, NULL, &utf8_len);
    DMFM_FREE(raw);
    if (utf8 == NULL) {
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    struct document *doc = doc_create("", "");
    if (doc == NULL) {
        DMFM_FREE(utf8);
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    char title[200];
    offline_title_from_url(url, title, sizeof(title));
    doc->url = own(doc, url);
    doc->title = own(doc, title);
    const char *text = doc_strdup_len(doc, utf8, utf8_len);
    DMFM_FREE(utf8);
    if (text == NULL) {
        doc_free(doc);
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    doc_add_text(doc, BLOCK_PRE, STYLE_CODE, text);
    return doc;
}

static struct document *offline_load_image_file(const char *url,
                                                const char *file_url,
                                                long long file_size,
                                                const char *ext, char *err,
                                                size_t errlen)
{
    if (file_size > (long long)IMAGE_MAX_DOWNLOAD) {
        return error_document(url, "Offline image is too large");
    }
    unsigned char *raw = NULL;
    size_t raw_len = 0;
    char ierr[200];
    ierr[0] = '\0';
    if (offline_read_url(file_url, IMAGE_MAX_DOWNLOAD, &raw, &raw_len, ierr,
                         sizeof(ierr)) != 0) {
        return error_document(url, ierr[0] != '\0' ? ierr : "cannot read offline image");
    }
    struct document *doc =
        make_image_viewer_document(url, raw, raw_len, offline_image_mime(ext), err,
                                   errlen);
    DMFM_FREE(raw);
    return doc;
}

static int offline_name_cmp(const void *a, const void *b)
{
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    int c = strcasecmp(sa, sb);
    return c != 0 ? c : strcmp(sa, sb);
}

static struct document *offline_load_directory(const char *input_url,
                                               const char *dir_path,
                                               bool images_enabled,
                                               struct net_ctx *net, char *err,
                                               size_t errlen)
{
    char canonical[URL_MAX];
    if (!offline_make_dir_url(input_url, canonical, sizeof(canonical))) {
        return error_document(input_url, "Offline directory URL is too long");
    }
    const char *indexes[] = { "index.html", "index.htm" };
    for (size_t i = 0; i < sizeof(indexes) / sizeof(indexes[0]); i++) {
        char index_url[URL_MAX];
        int n = snprintf(index_url, sizeof(index_url), "%s%s", canonical, indexes[i]);
        if (n < 0 || (size_t)n >= sizeof(index_url)) {
            continue;
        }
        char ipath[OFFLINE_PATH_MAX];
        bool idir = false;
        long long isize = 0;
        char ierr[200];
        ierr[0] = '\0';
        if (offline_resolve_url(index_url, ipath, sizeof(ipath), &idir, &isize, ierr,
                                sizeof(ierr)) == 0 &&
            !idir) {
            return offline_load_html_file(canonical, index_url, isize, images_enabled,
                                          net, err, errlen);
        }
    }

    DIR *dir = opendir(dir_path);
    if (dir == NULL) {
        return error_document(canonical, "Cannot open offline directory");
    }
    char *names[OFFLINE_LISTING_MAX];
    int nnames = 0;
    bool truncated = false;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        if (nnames >= OFFLINE_LISTING_MAX) {
            truncated = true;
            break;
        }
        names[nnames] = dmfm_strdup(ent->d_name);
        if (names[nnames] != NULL) {
            nnames++;
        }
    }
    closedir(dir);
    qsort(names, (size_t)nnames, sizeof(names[0]), offline_name_cmp);

    struct document *doc = doc_create("", "");
    if (doc == NULL) {
        for (int i = 0; i < nnames; i++) {
            DMFM_FREE(names[i]);
        }
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    struct url canon_u;
    char uerr[64];
    char display_path[1024];
    if (url_parse_absolute(canonical, &canon_u, uerr, sizeof(uerr)) == 0) {
        snprintf(display_path, sizeof(display_path), "%s",
                 canon_u.path[0] != '\0' ? canon_u.path : "/");
    } else {
        snprintf(display_path, sizeof(display_path), "/");
    }
    char title[1100];
    if (strcmp(display_path, "/") == 0) {
        snprintf(title, sizeof(title), "Offline Pages");
    } else {
        snprintf(title, sizeof(title), "Index of %s", display_path);
    }
    doc->url = own(doc, canonical);
    doc->title = own(doc, title);
    add_owned(doc, BLOCK_H1, STYLE_BODY, title);
    add_owned(doc, BLOCK_P, STYLE_MUTED, canonical);
    doc_add_block(doc, BLOCK_HR);

    char parent[URL_MAX];
    if (offline_parent_url(canonical, parent, sizeof(parent))) {
        struct block *row = doc_add_block(doc, BLOCK_P);
        if (row != NULL) {
            block_add_styled_run(row, own(doc, ".."), STYLE_LINK, 0, true,
                                 own(doc, parent));
        }
    }
    for (int i = 0; i < nnames; i++) {
        char full_path[OFFLINE_PATH_MAX];
        int n = snprintf(full_path, sizeof(full_path), "%s/%s", dir_path, names[i]);
        if (n < 0 || (size_t)n >= sizeof(full_path)) {
            continue;
        }
        struct stat st;
        bool is_dir = stat(full_path, &st) == 0 && S_ISDIR(st.st_mode);
        char encoded[800];
        offline_url_encode_segment(names[i], encoded, sizeof(encoded));
        char href[URL_MAX];
        n = snprintf(href, sizeof(href), "%s%s%s", canonical, encoded, is_dir ? "/" : "");
        if (n < 0 || (size_t)n >= sizeof(href)) {
            continue;
        }
        char display[300];
        snprintf(display, sizeof(display), "%s%s", names[i], is_dir ? "/" : "");
        struct block *row = doc_add_block(doc, BLOCK_P);
        if (row != NULL) {
            const char *text_copy = own(doc, display);
            const char *href_copy = own(doc, href);
            if (text_copy != NULL && href_copy != NULL) {
                block_add_styled_run(row, text_copy, STYLE_LINK, 0, true, href_copy);
            }
        }
    }
    if (nnames == 0) {
        add_owned(doc, BLOCK_P, STYLE_MUTED, "(empty directory)");
    } else if (truncated) {
        add_owned(doc, BLOCK_P, STYLE_MUTED, "Directory listing truncated.");
    }
    for (int i = 0; i < nnames; i++) {
        DMFM_FREE(names[i]);
    }
    return doc;
}

struct document *load_offline_url_document(const char *url, bool images_enabled,
                                           struct net_ctx *net, char *err,
                                           size_t errlen)
{
    if (err != NULL && errlen > 0) {
        err[0] = '\0';
    }
    if (url == NULL) {
        return error_document("", "Missing offline URL");
    }
    char path[OFFLINE_PATH_MAX];
    bool is_dir = false;
    long long file_size = 0;
    char ierr[200];
    ierr[0] = '\0';
    if (offline_resolve_url(url, path, sizeof(path), &is_dir, &file_size, ierr,
                            sizeof(ierr)) != 0) {
        return error_document(url, ierr[0] != '\0' ? ierr : "Cannot load offline page");
    }
    if (is_dir) {
        return offline_load_directory(url, path, images_enabled, net, err, errlen);
    }
    const char *ext = offline_extension(path);
    static const char *const html_exts[] = { "html", "htm", "xhtml" };
    static const char *const image_exts[] = { "jpg", "jpeg", "png", "gif", "bmp" };
    if (offline_ext_in(ext, html_exts, 3)) {
        return offline_load_html_file(url, url, file_size, images_enabled, net, err,
                                      errlen);
    }
    if (strcasecmp(ext, "txt") == 0) {
        return offline_load_text_file(url, url, file_size, err, errlen);
    }
    if (offline_ext_in(ext, image_exts, 5)) {
        return offline_load_image_file(url, url, file_size, ext, err, errlen);
    }
    char message[200];
    if (ext[0] != '\0') {
        snprintf(message, sizeof(message), "Unsupported offline file type: .%s", ext);
    } else {
        snprintf(message, sizeof(message), "Unsupported offline file type");
    }
    return error_document(url, message);
}

int download_url_request(struct net_ctx *net, const char *url,
                         struct download_result *result, char *err, size_t errlen)
{
    if (net == NULL || url == NULL || result == NULL) {
        snprintf(err, errlen, "invalid download request");
        return -1;
    }
    dmfm_memset(result, 0, sizeof(*result));
    struct download_sink_ctx dc;
    dmfm_memset(&dc, 0, sizeof(dc));
    dc.force_download = true;
    struct http_response_policy policy;
    dmfm_memset(&policy, 0, sizeof(policy));
    policy.ctx = &dc;
    policy.on_headers = download_sink_headers;
    policy.on_write = download_sink_write;
    struct http_response resp;
    if (http_request_ex(net, HTTP_METHOD_GET, url, NULL, NULL, 0, NULL, &policy,
                        &resp, err, errlen) != 0) {
        download_sink_cleanup(&dc);
        return -1;
    }
    if (resp.status < 200 || resp.status >= 300) {
        download_sink_cleanup(&dc);
        snprintf(err, errlen, "HTTP %d", resp.status);
        http_response_free(&resp);
        return -1;
    }
    if (!dc.active) {
        download_sink_cleanup(&dc);
        snprintf(err, errlen, "download was not started");
        http_response_free(&resp);
        return -1;
    }
    if (download_commit(dc.temp_path, dc.saved_path, &dc.file, err, errlen) != 0) {
        download_sink_cleanup(&dc);
        http_response_free(&resp);
        return -1;
    }
    dc.active = false;
    snprintf(result->filename, sizeof(result->filename), "%s", dc.filename);
    snprintf(result->saved_path, sizeof(result->saved_path), "%s", dc.saved_path);
    result->bytes = dc.bytes;
    http_response_free(&resp);
    return 0;
}
