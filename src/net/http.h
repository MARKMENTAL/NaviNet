#ifndef NAVINET_NET_HTTP_H
#define NAVINET_NET_HTTP_H

#include <stdbool.h>
#include <stddef.h>

struct net_ctx;

struct http_response {
    int status;
    char *final_url;
    char *content_type;
    char *content_disposition;
    unsigned char *body;
    size_t body_len;
};

struct http_opts {
    int timeout_ms;
    size_t max_body;
    bool insecure;
};

struct http_response_policy {
    void *ctx;
    /* Called after final non-redirect response headers are parsed. Return 0
     * to buffer the body into resp->body, or nonzero to stream it through
     * on_write. Return negative to abort with an error. */
    int (*on_headers)(void *ctx, const char *final_url,
                      const struct http_response *head, char *err,
                      size_t errlen);
    /* Called repeatedly when on_headers requested streaming. Return 0 on
     * success, negative on error. */
    int (*on_write)(void *ctx, const unsigned char *data, size_t len, char *err,
                    size_t errlen);
};

/* Loads the CA bundle and initialises TLS (mbedTLS + PSA crypto). The context
 * is still usable for plain HTTP if the CA bundle fails to load. */
struct net_ctx *net_init(const char *ca_bundle_path, int timeout_ms, bool insecure);
void net_free(struct net_ctx *ctx);

enum http_method {
    HTTP_METHOD_GET = 0,
    HTTP_METHOD_POST,
};

/* Performs an HTTP/1.1 request (GET or POST) with redirects, chunked decoding
 * and a size cap. For POST, content_type defaults to
 * application/x-www-form-urlencoded when NULL/empty, and body/body_len are
 * sent verbatim after the headers. Returns 0 when an HTTP response was
 * received (including 4xx/5xx); negative on transport, TLS, URL or protocol
 * errors, with a message in err. */
int http_request_ex(struct net_ctx *ctx, enum http_method method,
                    const char *url, const char *content_type, const char *body,
                    size_t body_len, const struct http_opts *opts,
                    const struct http_response_policy *policy,
                    struct http_response *resp, char *err, size_t errlen);

int http_request(struct net_ctx *ctx, enum http_method method, const char *url,
                 const char *content_type, const char *body, size_t body_len,
                 const struct http_opts *opts, struct http_response *resp,
                 char *err, size_t errlen);

int http_get(struct net_ctx *ctx, const char *url, const struct http_opts *opts,
             struct http_response *resp, char *err, size_t errlen);

int http_post(struct net_ctx *ctx, const char *url, const char *content_type,
              const char *body, size_t body_len, const struct http_opts *opts,
              struct http_response *resp, char *err, size_t errlen);

void http_response_free(struct http_response *resp);

/* Incremental (stackless) request driver used by the cooperative loader.
 * http_job_start() copies the request URL/body and options; the policy is
 * copied by value, but its context must remain alive until the job is freed.
 * Step returns SL_PENDING while waiting, SL_DONE on a response, or SL_ERROR.
 * A terminal job must be drained with http_job_take() before http_job_free(). */
struct http_job;
struct sl_task;
struct http_job *http_job_start(struct net_ctx *ctx, enum http_method method,
                                const char *url, const char *content_type,
                                const char *body, size_t body_len,
                                const struct http_opts *opts,
                                const struct http_response_policy *policy,
                                char *err, size_t errlen);
int http_job_step(struct http_job *job, int budget_ms);
const struct sl_task *http_job_task(const struct http_job *job);
int http_job_take(struct http_job *job, struct http_response *resp, char *err,
                  size_t errlen);
void http_job_free(struct http_job *job);

#endif
