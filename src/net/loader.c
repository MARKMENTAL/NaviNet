#include "platform/dmfm.h"
#include "net/loader.h"

#include "doc/document.h"
#include "html/html_parse.h"
#include "image/image.h"
#include "net/charset.h"
#include "net/http.h"
#include "net/url.h"
#include "platform/log.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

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

        struct http_opts opts;
        dmfm_memset(&opts, 0, sizeof(opts));
        opts.timeout_ms = 15000;
        opts.max_body = IMAGE_MAX_DOWNLOAD;
        struct http_response resp;
        char ierr[160];
        ierr[0] = '\0';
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
        size_t need = (size_t)w * (size_t)h * sizeof(uint32_t);
        if (need > budget) {
            log_info("image %s: page image budget exceeded", img->url);
            img->failed = true;
            http_response_free(&resp);
            continue;
        }
        if (image_decode(img, resp.body, resp.body_len, ierr, sizeof(ierr)) != 0) {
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
    if (doc == NULL || net == NULL) {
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
            !url_is_http(&parsed)) {
            char msg[160];
            snprintf(msg, sizeof(msg), "invalid external script URL: %s",
                     uerr[0] != '\0' ? uerr : script->src_url);
            script_set_error(doc, script, msg);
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
    struct http_response resp;
    if (http_request(net, method, url, content_type, body, body_len, NULL, &resp,
                     err, errlen) != 0) {
        return NULL;
    }

    if (resp.status >= 400) {
        char message[160];
        snprintf(message, sizeof(message),
                 "The server returned HTTP %d for this address.", resp.status);
        struct document *doc = error_document(resp.final_url, message);
        http_response_free(&resp);
        return doc;
    }

    const char *ctype = resp.content_type;
    bool is_html = false;
    bool is_plain = false;
    if (ctype == NULL || ctype[0] == '\0') {
        is_html = starts_with_html(resp.body, resp.body_len);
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
