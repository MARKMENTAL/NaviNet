#include "platform/dmfm.h"
#include "platform/stackless.h"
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
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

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
#define IMAGE_DOWNLOAD_BUDGET (16u * 1024u * 1024u)

static void load_document_images(struct document *doc, struct net_ctx *net, bool enabled)
{
    if (doc == NULL) {
        return;
    }
    size_t budget = IMAGE_DECODED_BUDGET;
    size_t download_budget = IMAGE_DOWNLOAD_BUDGET;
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
            if (data_len > download_budget) {
                log_info("image %s: page image download budget exceeded", img->url);
                img->failed = true;
                DMFM_FREE(data);
                continue;
            }
            download_budget -= data_len;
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
                log_info("image %s: page image decoded budget exceeded", img->url);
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
            size_t actual = image_decoded_bytes(img);
            if (actual > budget) {
                log_info("image %s: page image decoded budget exceeded", img->url);
                img->failed = true;
                image_unload(img);
                DMFM_FREE(data);
                continue;
            }
            budget -= actual;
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
        if (resp.body_len > download_budget) {
            log_info("image %s: page image download budget exceeded", img->url);
            img->failed = true;
            http_response_free(&resp);
            continue;
        }
        download_budget -= resp.body_len;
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
            log_info("image %s: page image decoded budget exceeded", img->url);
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
        size_t actual = image_decoded_bytes(img);
        if (actual > budget) {
            log_info("image %s: page image decoded budget exceeded", img->url);
            img->failed = true;
            image_unload(img);
            http_response_free(&resp);
            continue;
        }
        budget -= actual;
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
        struct url parsed_script;
        char uerr[128];
        uerr[0] = '\0';
        if (url_parse_absolute(script->src_url, &parsed_script, uerr,
                               sizeof(uerr)) != 0 ||
            (!url_is_http(&parsed_script) &&
             !offline_url_is_pages(&parsed_script))) {
            char msg[160];
            snprintf(msg, sizeof(msg), "invalid external script URL: %s",
                     uerr[0] != '\0' ? uerr : script->src_url);
            script_set_error(doc, script, msg);
            continue;
        }
        if (offline_url_is_pages(&parsed_script)) {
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

struct page_load_job {
    struct sl_task task;
    int result_status;
    bool finished;

    struct net_ctx *net;
    bool images_enabled;
    char *url;
    enum http_method method;
    char *content_type;
    unsigned char *body;
    size_t body_len;
    char errbuf[256];

    struct http_job *http;
    struct download_sink_ctx dc;
    struct http_response resp;
    struct http_response asset_resp;
    struct document *doc;
    struct image *asset_image;
    struct doc_script *asset_script;
    int image_index;
    size_t image_budget;
    size_t image_download_budget;
    int script_index;
    int script_fetched;
    int child_rc;
};

struct download_job {
    struct sl_task task;
    int result_status;
    bool finished;

    struct net_ctx *net;
    char *url;
    char errbuf[256];
    struct http_job *http;
    struct download_sink_ctx dc;
    struct http_response resp;
    struct download_result result;
};

static int64_t loader_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + (int64_t)(ts.tv_nsec / 1000000L);
}

struct page_load_job *page_load_job_start(struct net_ctx *net, const char *url,
                                          const struct load_request *request,
                                          bool images_enabled, char *err,
                                          size_t errlen)
{
    if (err != NULL && errlen > 0) {
        err[0] = '\0';
    }
    if (url == NULL) {
        snprintf(err, errlen, "invalid request");
        return NULL;
    }
    struct page_load_job *job = dmfm_calloc(1, sizeof(*job));
    if (job == NULL) {
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    sl_task_init(&job->task);
    job->net = net;
    job->images_enabled = images_enabled;
    job->method = HTTP_METHOD_GET;
    job->url = dmfm_strdup(url);
    if (job->url == NULL) {
        page_load_job_free(job);
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    if (request != NULL) {
        job->method = request->method;
        job->body_len = request->body_len;
        if (request->content_type != NULL) {
            job->content_type = dmfm_strdup(request->content_type);
            if (job->content_type == NULL) {
                page_load_job_free(job);
                snprintf(err, errlen, "out of memory");
                return NULL;
            }
        }
        if (request->body != NULL && request->body_len > 0) {
            job->body = dmfm_malloc(request->body_len);
            if (job->body == NULL) {
                page_load_job_free(job);
                snprintf(err, errlen, "out of memory");
                return NULL;
            }
            dmfm_memcpy(job->body, request->body, request->body_len);
        }
    }
    return job;
}

const struct sl_task *page_load_job_task(const struct page_load_job *job)
{
    return job != NULL ? &job->task : NULL;
}

const char *page_load_job_url(const struct page_load_job *job)
{
    return job != NULL && job->url != NULL ? job->url : "";
}

static int page_load_job_step_inner(struct page_load_job *job, int budget_ms)
{
    SL_BEGIN(&job->task);

    job->dc.force_download = false;
    struct http_response_policy policy;
    dmfm_memset(&policy, 0, sizeof(policy));
    policy.ctx = &job->dc;
    policy.on_headers = download_sink_headers;
    policy.on_write = download_sink_write;
    job->http = http_job_start(job->net, job->method, job->url,
                               job->content_type, (const char *)job->body,
                               job->body_len, NULL, &policy, job->errbuf,
                               sizeof(job->errbuf));
    if (job->http == NULL) {
        return SL_ERROR;
    }
    SL_AWAIT(&job->task, http_job_task(job->http),
             http_job_step(job->http, budget_ms), job->child_rc);
    int take_rc = http_job_take(job->http, &job->resp, job->errbuf,
                                sizeof(job->errbuf));
    http_job_free(job->http);
    job->http = NULL;
    if (take_rc != 0) {
        download_sink_cleanup(&job->dc);
        return SL_ERROR;
    }

    if (job->dc.active) {
        if (download_commit(job->dc.temp_path, job->dc.saved_path, &job->dc.file,
                            job->errbuf, sizeof(job->errbuf)) != 0) {
            job->dc.active = false;
            char message[256];
            snprintf(message, sizeof(message), "%s",
                     job->errbuf[0] != '\0' ? job->errbuf
                                            : "could not save download");
            job->doc = error_document(job->resp.final_url, message);
            http_response_free(&job->resp);
            if (job->doc == NULL) {
                snprintf(job->errbuf, sizeof(job->errbuf), "out of memory");
                return SL_ERROR;
            }
            return SL_DONE;
        }
        job->dc.active = false;
        job->doc = download_result_document(
            job->resp.final_url, job->dc.saved_path, job->dc.filename,
            job->dc.bytes);
        http_response_free(&job->resp);
        if (job->doc == NULL) {
            snprintf(job->errbuf, sizeof(job->errbuf), "out of memory");
            return SL_ERROR;
        }
        return SL_DONE;
    }
    download_sink_cleanup(&job->dc);

    if (job->resp.status >= 400) {
        char message[160];
        snprintf(message, sizeof(message),
                 "The server returned HTTP %d for this address.",
                 job->resp.status);
        job->doc = error_document(job->resp.final_url, message);
        http_response_free(&job->resp);
        if (job->doc == NULL) {
            snprintf(job->errbuf, sizeof(job->errbuf), "out of memory");
            return SL_ERROR;
        }
        return SL_DONE;
    }

    const char *ctype = job->resp.content_type;
    if (supported_image_type(ctype)) {
        job->doc = make_image_viewer_document(
            job->resp.final_url, job->resp.body, job->resp.body_len, ctype,
            job->errbuf, sizeof(job->errbuf));
        http_response_free(&job->resp);
        return job->doc != NULL ? SL_DONE : SL_ERROR;
    }
    bool is_html = false;
    bool is_plain = false;
    if (ctype == NULL || ctype[0] == '\0') {
        is_html = starts_with_html(job->resp.body, job->resp.body_len);
        int pw = 0;
        int ph = 0;
        if (!is_html &&
            image_probe(job->resp.body, job->resp.body_len, &pw, &ph) == 0) {
            job->doc = make_image_viewer_document(
                job->resp.final_url, job->resp.body, job->resp.body_len, ctype,
                job->errbuf, sizeof(job->errbuf));
            http_response_free(&job->resp);
            return job->doc != NULL ? SL_DONE : SL_ERROR;
        }
        is_plain = !is_html;
    } else if (contains_ci(ctype, "text/html") ||
               contains_ci(ctype, "application/xhtml")) {
        is_html = true;
    } else if (contains_ci(ctype, "text/plain")) {
        is_plain = true;
    } else if (contains_ci(ctype, "text/")) {
        is_plain = true;
    } else {
        char message[220];
        snprintf(message, sizeof(message), "Unsupported content type: %s",
                 ctype != NULL ? ctype : "(none)");
        job->doc = error_document(job->resp.final_url, message);
        http_response_free(&job->resp);
        if (job->doc == NULL) {
            snprintf(job->errbuf, sizeof(job->errbuf), "out of memory");
            return SL_ERROR;
        }
        return SL_DONE;
    }

    char charset[64];
    charset_from_content_type(ctype, charset, sizeof(charset));
    if (is_html && charset[0] == '\0') {
        charset_sniff_html(job->resp.body, job->resp.body_len, charset,
                           sizeof(charset));
    }
    size_t utf8_len = 0;
    char *utf8 = charset_to_utf8(job->resp.body, job->resp.body_len, charset,
                                 &utf8_len);
    if (utf8 == NULL) {
        snprintf(job->errbuf, sizeof(job->errbuf), "out of memory");
        http_response_free(&job->resp);
        return SL_ERROR;
    }
    struct url parsed;
    const char *fallback_title = job->resp.final_url;
    if (url_parse_absolute(job->resp.final_url, &parsed, job->errbuf,
                           sizeof(job->errbuf)) == 0 &&
        parsed.host[0] != '\0') {
        fallback_title = parsed.host;
    }

    if (is_plain) {
        job->doc = doc_create("", "");
        if (job->doc != NULL) {
            job->doc->url = own(job->doc, job->resp.final_url);
            job->doc->title = own(job->doc, fallback_title);
            const char *text = doc_strdup_len(job->doc, utf8, utf8_len);
            if (text != NULL) {
                doc_add_text(job->doc, BLOCK_PRE, STYLE_CODE, text);
            }
        }
        DMFM_FREE(utf8);
        http_response_free(&job->resp);
        if (job->doc == NULL) {
            snprintf(job->errbuf, sizeof(job->errbuf), "out of memory");
            return SL_ERROR;
        }
        return SL_DONE;
    }

    job->doc = html_parse_document(utf8, utf8_len, job->resp.final_url,
                                   fallback_title);
    DMFM_FREE(utf8);
    http_response_free(&job->resp);
    if (job->doc == NULL) {
        snprintf(job->errbuf, sizeof(job->errbuf), "out of memory");
        return SL_ERROR;
    }

    /* Inline images, in document order. */
    job->image_budget = IMAGE_DECODED_BUDGET;
    job->image_download_budget = IMAGE_DOWNLOAD_BUDGET;
    for (job->image_index = 0; job->image_index < job->doc->nimages;
         job->image_index++) {
        struct image *img = job->doc->images[job->image_index];
        if (img == NULL) {
            continue;
        }
        if (!job->images_enabled) {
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
        char ierr[160];
        ierr[0] = '\0';
        struct url parsed_img;
        bool img_offline =
            url_parse_absolute(img->url, &parsed_img, ierr, sizeof(ierr)) == 0 &&
            offline_url_is_pages(&parsed_img);
        if (img_offline) {
            unsigned char *data = NULL;
            size_t data_len = 0;
            if (offline_read_url(img->url, IMAGE_MAX_DOWNLOAD, &data, &data_len,
                                 ierr, sizeof(ierr)) != 0) {
                log_info("image %s: %s", img->url,
                         ierr[0] != '\0' ? ierr : "offline read failed");
                img->failed = true;
                continue;
            }
            if (data_len > job->image_download_budget) {
                log_info("image %s: page image download budget exceeded", img->url);
                img->failed = true;
                DMFM_FREE(data);
                continue;
            }
            job->image_download_budget -= data_len;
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
            if (image_plan_size(w, h, IMAGE_INLINE_MAX_WIDTH,
                                IMAGE_INLINE_MAX_HEIGHT,
                                (size_t)IMAGE_INLINE_MAX_WIDTH *
                                    (size_t)IMAGE_INLINE_MAX_HEIGHT,
                                &ow, &oh) != 0) {
                log_info("image %s: unsupported or too large", img->url);
                img->failed = true;
                DMFM_FREE(data);
                continue;
            }
            size_t need = (size_t)ow * (size_t)oh * sizeof(uint32_t);
            if (need > job->image_budget) {
                log_info("image %s: page image decoded budget exceeded", img->url);
                img->failed = true;
                DMFM_FREE(data);
                continue;
            }
            if (image_decode_inline(img, data, data_len, ierr,
                                    sizeof(ierr)) != 0) {
                log_info("image %s: %s", img->url,
                         ierr[0] != '\0' ? ierr : "decode failed");
                img->failed = true;
                DMFM_FREE(data);
                continue;
            }
            size_t actual = image_decoded_bytes(img);
            if (actual > job->image_budget) {
                log_info("image %s: page image decoded budget exceeded", img->url);
                img->failed = true;
                image_unload(img);
                DMFM_FREE(data);
                continue;
            }
            job->image_budget -= actual;
            DMFM_FREE(data);
            continue;
        }
        if (job->net == NULL) {
            img->failed = true;
            continue;
        }
        job->asset_image = img;
        struct http_opts opts;
        dmfm_memset(&opts, 0, sizeof(opts));
        opts.timeout_ms = 15000;
        opts.max_body = IMAGE_MAX_DOWNLOAD;
        job->http = http_job_start(job->net, HTTP_METHOD_GET,
                                   job->asset_image->url, NULL, NULL, 0, &opts,
                                   NULL, job->errbuf, sizeof(job->errbuf));
        if (job->http == NULL) {
            log_info("image %s: %s", job->asset_image->url,
                     job->errbuf[0] != '\0' ? job->errbuf : "fetch failed");
            job->asset_image->failed = true;
            continue;
        }
        SL_AWAIT(&job->task, http_job_task(job->http),
                 http_job_step(job->http, budget_ms), job->child_rc);
        int asset_take_rc = http_job_take(job->http, &job->asset_resp,
                                          job->errbuf, sizeof(job->errbuf));
        http_job_free(job->http);
        job->http = NULL;
        if (asset_take_rc != 0) {
            log_info("image %s: %s", job->asset_image->url,
                     job->errbuf[0] != '\0' ? job->errbuf : "fetch failed");
            job->asset_image->failed = true;
            continue;
        }
        {
            struct image *img_cur = job->asset_image;
            if (job->asset_resp.status < 200 || job->asset_resp.status >= 300) {
                log_info("image %s: HTTP %d", img_cur->url,
                         job->asset_resp.status);
                img_cur->failed = true;
                http_response_free(&job->asset_resp);
                continue;
            }
            if (job->asset_resp.body_len > job->image_download_budget) {
                log_info("image %s: page image download budget exceeded", img_cur->url);
                img_cur->failed = true;
                http_response_free(&job->asset_resp);
                continue;
            }
            job->image_download_budget -= job->asset_resp.body_len;
            int w = 0;
            int h = 0;
            if (image_probe(job->asset_resp.body, job->asset_resp.body_len,
                            &w, &h) != 0) {
                log_info("image %s: unsupported or too large", img_cur->url);
                img_cur->failed = true;
                http_response_free(&job->asset_resp);
                continue;
            }
            int ow = 0;
            int oh = 0;
            if (image_plan_size(w, h, IMAGE_INLINE_MAX_WIDTH,
                                IMAGE_INLINE_MAX_HEIGHT,
                                (size_t)IMAGE_INLINE_MAX_WIDTH *
                                    (size_t)IMAGE_INLINE_MAX_HEIGHT,
                                &ow, &oh) != 0) {
                log_info("image %s: unsupported or too large", img_cur->url);
                img_cur->failed = true;
                http_response_free(&job->asset_resp);
                continue;
            }
            size_t need = (size_t)ow * (size_t)oh * sizeof(uint32_t);
            if (need > job->image_budget) {
                log_info("image %s: page image decoded budget exceeded", img_cur->url);
                img_cur->failed = true;
                http_response_free(&job->asset_resp);
                continue;
            }
            if (image_decode_inline(img_cur, job->asset_resp.body,
                                    job->asset_resp.body_len, ierr,
                                    sizeof(ierr)) != 0) {
                log_info("image %s: %s", img_cur->url,
                         ierr[0] != '\0' ? ierr : "decode failed");
                img_cur->failed = true;
                http_response_free(&job->asset_resp);
                continue;
            }
            size_t actual = image_decoded_bytes(img_cur);
            if (actual > job->image_budget) {
                log_info("image %s: page image decoded budget exceeded", img_cur->url);
                img_cur->failed = true;
                image_unload(img_cur);
                http_response_free(&job->asset_resp);
                continue;
            }
            job->image_budget -= actual;
            http_response_free(&job->asset_resp);
        }
    }

    /* External scripts, in document order. */
    job->script_fetched = 0;
    for (job->script_index = 0; job->script_index < job->doc->nscripts;
         job->script_index++) {
        struct doc_script *script = &job->doc->scripts[job->script_index];
        if (!script->external) {
            continue;
        }
        job->script_fetched++;
        if (job->script_fetched > SCRIPT_MAX_EXTERNAL) {
            script_set_error(job->doc, script, "too many external scripts (max 8)");
            continue;
        }
        if (script->src_url == NULL) {
            script_set_error(job->doc, script, "missing external script URL");
            continue;
        }
        struct url parsed_script;
        char uerr[128];
        uerr[0] = '\0';
        if (url_parse_absolute(script->src_url, &parsed_script, uerr,
                               sizeof(uerr)) != 0 ||
            (!url_is_http(&parsed_script) &&
             !offline_url_is_pages(&parsed_script))) {
            char msg[160];
            snprintf(msg, sizeof(msg), "invalid external script URL: %s",
                     uerr[0] != '\0' ? uerr : script->src_url);
            script_set_error(job->doc, script, msg);
            continue;
        }
        if (offline_url_is_pages(&parsed_script)) {
            unsigned char *data = NULL;
            size_t len = 0;
            char herr[160];
            herr[0] = '\0';
            if (offline_read_url(script->src_url, SCRIPT_MAX_BYTES, &data, &len,
                                 herr, sizeof(herr)) != 0) {
                script_set_error(job->doc, script,
                                 herr[0] != '\0' ? herr
                                                 : "offline script read failed");
                continue;
            }
            const char *copy = doc_strdup_len(job->doc,
                                              (const char *)data, len);
            DMFM_FREE(data);
            if (copy == NULL) {
                script_set_error(job->doc, script,
                                 "out of memory loading external script");
            } else {
                script->source = copy;
                script->error = NULL;
            }
            continue;
        }
        if (job->net == NULL) {
            script_set_error(job->doc, script,
                             "network is not available for external script");
            continue;
        }
        job->asset_script = script;
        struct http_opts opts;
        dmfm_memset(&opts, 0, sizeof(opts));
        opts.timeout_ms = 15000;
        opts.max_body = SCRIPT_MAX_BYTES;
        job->http = http_job_start(job->net, HTTP_METHOD_GET,
                                   job->asset_script->src_url, NULL, NULL, 0,
                                   &opts, NULL, job->errbuf,
                                   sizeof(job->errbuf));
        if (job->http == NULL) {
            char msg[256];
            snprintf(msg, sizeof(msg), "%s",
                     job->errbuf[0] != '\0' ? job->errbuf
                                            : "external script fetch failed");
            script_set_error(job->doc, job->asset_script, msg);
            continue;
        }
        SL_AWAIT(&job->task, http_job_task(job->http),
                 http_job_step(job->http, budget_ms), job->child_rc);
        int script_take_rc = http_job_take(job->http, &job->asset_resp,
                                           job->errbuf, sizeof(job->errbuf));
        http_job_free(job->http);
        job->http = NULL;
        if (script_take_rc != 0) {
            char msg[256];
            snprintf(msg, sizeof(msg), "%s",
                     job->errbuf[0] != '\0' ? job->errbuf
                                            : "external script fetch failed");
            script_set_error(job->doc, job->asset_script, msg);
            continue;
        }
        {
            struct doc_script *script_cur = job->asset_script;
            if (job->asset_resp.status < 200 || job->asset_resp.status >= 300) {
                char msg[80];
                snprintf(msg, sizeof(msg),
                         "HTTP %d fetching external script",
                         job->asset_resp.status);
                script_set_error(job->doc, script_cur, msg);
                http_response_free(&job->asset_resp);
                continue;
            }
            if (job->asset_resp.body_len > SCRIPT_MAX_BYTES) {
                script_set_error(job->doc, script_cur,
                                 "external script exceeds 64 KB limit");
                http_response_free(&job->asset_resp);
                continue;
            }
            if (job->asset_resp.content_type != NULL &&
                job->asset_resp.content_type[0] != '\0' &&
                !contains_ci(job->asset_resp.content_type,
                             "text/crustscript") &&
                !contains_ci(job->asset_resp.content_type, "text/plain") &&
                !contains_ci(job->asset_resp.content_type,
                             "application/octet-stream")) {
                char msg[160];
                snprintf(msg, sizeof(msg),
                         "unsupported script content type: %s",
                         job->asset_resp.content_type);
                script_set_error(job->doc, script_cur, msg);
                http_response_free(&job->asset_resp);
                continue;
            }
            const char *copy = doc_strdup_len(
                job->doc, (const char *)job->asset_resp.body,
                job->asset_resp.body_len);
            if (copy == NULL) {
                script_set_error(job->doc, script_cur,
                                 "out of memory loading external script");
            } else {
                script_cur->source = copy;
                script_cur->error = NULL;
            }
            http_response_free(&job->asset_resp);
        }
    }
    return SL_DONE;
    SL_END(&job->task);
}

int page_load_job_step(struct page_load_job *job, int budget_ms)
{
    if (job == NULL) {
        return SL_ERROR;
    }
    if (job->finished) {
        return job->result_status;
    }
    int rc = page_load_job_step_inner(job, budget_ms);
    if (rc != SL_PENDING) {
        job->finished = true;
        job->result_status = rc;
        sl_task_set_run(&job->task);
    }
    return rc;
}

int page_load_job_take(struct page_load_job *job, struct document **out,
                       char *err, size_t errlen)
{
    if (out != NULL) {
        *out = NULL;
    }
    if (err != NULL && errlen > 0) {
        err[0] = '\0';
    }
    if (job == NULL || !job->finished) {
        snprintf(err, errlen, "load is still pending");
        return -1;
    }
    if (job->result_status == SL_DONE && job->doc != NULL) {
        if (out != NULL) {
            *out = job->doc;
            job->doc = NULL;
        }
        return 0;
    }
    if (job->errbuf[0] != '\0') {
        snprintf(err, errlen, "%s", job->errbuf);
    } else {
        snprintf(err, errlen, "out of memory");
    }
    return -1;
}

void page_load_job_free(struct page_load_job *job)
{
    if (job == NULL) {
        return;
    }
    if (job->http != NULL) {
        http_job_free(job->http);
        job->http = NULL;
    }
    download_sink_cleanup(&job->dc);
    http_response_free(&job->resp);
    http_response_free(&job->asset_resp);
    if (job->doc != NULL) {
        doc_free(job->doc);
    }
    DMFM_FREE(job->url);
    DMFM_FREE(job->content_type);
    DMFM_FREE(job->body);
    DMFM_FREE(job);
}

static bool loader_wait_task_sync(const struct page_load_job *page_job,
                                  const struct download_job *download_job)
{
    const struct sl_task *task = NULL;
    if (page_job != NULL) {
        task = page_load_job_task(page_job);
    } else if (download_job != NULL) {
        task = download_job_task(download_job);
    }
    if (task == NULL || task->wait_kind != SL_WAIT_FD) {
        return true;
    }
    int64_t now = loader_now_ms();
    int64_t rem = task->wait_deadline_ms - now;
    if (rem < 0) {
        rem = 0;
    }
    if (rem > 600000) {
        rem = 600000;
    }
    struct pollfd pfd;
    pfd.fd = task->wait_fd;
    pfd.events = task->wait_events;
    pfd.revents = 0;
    int pr;
    do {
        pr = poll(&pfd, 1, (int)rem);
    } while (pr < 0 && errno == EINTR);
    return pr >= 0;
}

struct document *load_request_document(struct net_ctx *net, const char *url,
                                       const struct load_request *request,
                                       bool images_enabled, char *err, size_t errlen)
{
    if (err != NULL && errlen > 0) {
        err[0] = '\0';
    }
    struct page_load_job *job = page_load_job_start(net, url, request,
                                                    images_enabled, err, errlen);
    if (job == NULL) {
        return NULL;
    }
    for (;;) {
        int rc = page_load_job_step(job, 0);
        if (rc != SL_PENDING) {
            break;
        }
        if (!loader_wait_task_sync(job, NULL)) {
            snprintf(job->errbuf, sizeof(job->errbuf), "poll failed: %s",
                     strerror(errno));
            job->finished = true;
            job->result_status = SL_ERROR;
            break;
        }
    }
    struct document *doc = NULL;
    int rc = page_load_job_take(job, &doc, err, errlen);
    page_load_job_free(job);
    return rc == 0 ? doc : NULL;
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

struct download_job *download_job_start(struct net_ctx *net, const char *url,
                                        char *err, size_t errlen)
{
    if (err != NULL && errlen > 0) {
        err[0] = '\0';
    }
    if (net == NULL || url == NULL) {
        snprintf(err, errlen, "invalid download request");
        return NULL;
    }
    struct download_job *job = dmfm_calloc(1, sizeof(*job));
    if (job == NULL) {
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    sl_task_init(&job->task);
    job->net = net;
    job->url = dmfm_strdup(url);
    if (job->url == NULL) {
        download_job_free(job);
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    job->dc.force_download = true;
    return job;
}

const struct sl_task *download_job_task(const struct download_job *job)
{
    return job != NULL ? &job->task : NULL;
}

static int download_job_step_inner(struct download_job *job, int budget_ms)
{
    SL_BEGIN(&job->task);

    struct http_response_policy policy;
    dmfm_memset(&policy, 0, sizeof(policy));
    policy.ctx = &job->dc;
    policy.on_headers = download_sink_headers;
    policy.on_write = download_sink_write;
    job->http = http_job_start(job->net, HTTP_METHOD_GET, job->url, NULL, NULL,
                               0, NULL, &policy, job->errbuf,
                               sizeof(job->errbuf));
    if (job->http == NULL) {
        download_sink_cleanup(&job->dc);
        return SL_ERROR;
    }
    int child_rc = SL_PENDING;
    SL_AWAIT(&job->task, http_job_task(job->http),
             http_job_step(job->http, budget_ms), child_rc);
    int take_rc = http_job_take(job->http, &job->resp, job->errbuf,
                                sizeof(job->errbuf));
    http_job_free(job->http);
    job->http = NULL;
    if (take_rc != 0) {
        download_sink_cleanup(&job->dc);
        return SL_ERROR;
    }
    if (job->resp.status < 200 || job->resp.status >= 300) {
        download_sink_cleanup(&job->dc);
        snprintf(job->errbuf, sizeof(job->errbuf), "HTTP %d", job->resp.status);
        http_response_free(&job->resp);
        return SL_ERROR;
    }
    if (!job->dc.active) {
        download_sink_cleanup(&job->dc);
        snprintf(job->errbuf, sizeof(job->errbuf), "download was not started");
        http_response_free(&job->resp);
        return SL_ERROR;
    }
    if (download_commit(job->dc.temp_path, job->dc.saved_path, &job->dc.file,
                        job->errbuf, sizeof(job->errbuf)) != 0) {
        download_sink_cleanup(&job->dc);
        http_response_free(&job->resp);
        return SL_ERROR;
    }
    job->dc.active = false;
    snprintf(job->result.filename, sizeof(job->result.filename), "%s",
             job->dc.filename);
    snprintf(job->result.saved_path, sizeof(job->result.saved_path), "%s",
             job->dc.saved_path);
    job->result.bytes = job->dc.bytes;
    http_response_free(&job->resp);
    return SL_DONE;
    SL_END(&job->task);
}

int download_job_step(struct download_job *job, int budget_ms)
{
    if (job == NULL) {
        return SL_ERROR;
    }
    if (job->finished) {
        return job->result_status;
    }
    int rc = download_job_step_inner(job, budget_ms);
    if (rc != SL_PENDING) {
        job->finished = true;
        job->result_status = rc;
        sl_task_set_run(&job->task);
    }
    return rc;
}

int download_job_take(struct download_job *job, struct download_result *result,
                      char *err, size_t errlen)
{
    if (result != NULL) {
        dmfm_memset(result, 0, sizeof(*result));
    }
    if (err != NULL && errlen > 0) {
        err[0] = '\0';
    }
    if (job == NULL || !job->finished) {
        snprintf(err, errlen, "download is still pending");
        return -1;
    }
    if (job->result_status == SL_DONE) {
        if (result != NULL) {
            *result = job->result;
        }
        return 0;
    }
    if (job->errbuf[0] != '\0') {
        snprintf(err, errlen, "%s", job->errbuf);
    } else {
        snprintf(err, errlen, "download failed");
    }
    return -1;
}

void download_job_free(struct download_job *job)
{
    if (job == NULL) {
        return;
    }
    if (job->http != NULL) {
        http_job_free(job->http);
        job->http = NULL;
    }
    download_sink_cleanup(&job->dc);
    http_response_free(&job->resp);
    DMFM_FREE(job->url);
    DMFM_FREE(job);
}

int download_url_request(struct net_ctx *net, const char *url,
                         struct download_result *result, char *err, size_t errlen)
{
    if (err != NULL && errlen > 0) {
        err[0] = '\0';
    }
    if (net == NULL || url == NULL || result == NULL) {
        snprintf(err, errlen, "invalid download request");
        return -1;
    }
    dmfm_memset(result, 0, sizeof(*result));
    struct download_job *job = download_job_start(net, url, err, errlen);
    if (job == NULL) {
        return -1;
    }
    for (;;) {
        int rc = download_job_step(job, 0);
        if (rc != SL_PENDING) {
            break;
        }
        if (!loader_wait_task_sync(NULL, job)) {
            snprintf(job->errbuf, sizeof(job->errbuf), "poll failed: %s",
                     strerror(errno));
            job->finished = true;
            job->result_status = SL_ERROR;
            break;
        }
    }
    int rc = download_job_take(job, result, err, errlen);
    download_job_free(job);
    return rc == 0 ? 0 : -1;
}
