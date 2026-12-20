#include "platform/dmfm.h"
#include "platform/stackless.h"
#include "net/http.h"

#include "net/cookie.h"
#include "net/url.h"
#include "platform/log.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <netdb.h>
#include <poll.h>
#include <psa/crypto.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#ifndef NAVINET_VERSION
#define NAVINET_VERSION "dev"
#endif

#define DEFAULT_TIMEOUT_MS 180000
#define DEFAULT_MAX_BODY (2u * 1024u * 1024u)
#define MAX_HEADER_BYTES 65536
#define MAX_REDIRECTS 6

struct net_ctx {
    mbedtls_x509_crt ca;
    mbedtls_ctr_drbg_context ctr_drbg;
    mbedtls_entropy_context entropy;
    struct net_cookie_jar cookies;
    bool tls_ready;
    char tls_error[200];
    int timeout_ms;
    bool insecure;
};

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

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + (int64_t)(ts.tv_nsec / 1000000L);
}

static void format_timeout_ms(int timeout_ms, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return;
    }
    if (timeout_ms <= 0) {
        snprintf(out, cap, "0 ms");
    } else if (timeout_ms >= 1000) {
        if (timeout_ms % 1000 == 0) {
            snprintf(out, cap, "%d s", timeout_ms / 1000);
        } else {
            snprintf(out, cap, "%d.%03d s", timeout_ms / 1000, timeout_ms % 1000);
        }
    } else {
        snprintf(out, cap, "%d ms", timeout_ms);
    }
}

static void mbed_error_string(int code, char *buf, size_t cap)
{
    mbedtls_strerror(code, buf, cap);
}

static void clean_info(char *s)
{
    for (char *p = s; *p != '\0'; p++) {
        if (*p == '\n' || *p == '\r') {
            *p = ' ';
        }
    }
    size_t len = strlen(s);
    while (len > 0 && s[len - 1] == ' ') {
        s[--len] = '\0';
    }
}

struct net_ctx *net_init(const char *ca_bundle_path, int timeout_ms, bool insecure)
{
    struct net_ctx *ctx = dmfm_calloc(1, sizeof(*ctx));
    if (ctx == NULL) {
        return NULL;
    }
    net_cookie_jar_init(&ctx->cookies);
    ctx->timeout_ms = timeout_ms > 0 ? timeout_ms : DEFAULT_TIMEOUT_MS;
    ctx->insecure = insecure;

    mbedtls_x509_crt_init(&ctx->ca);
    mbedtls_entropy_init(&ctx->entropy);
    mbedtls_ctr_drbg_init(&ctx->ctr_drbg);

    psa_status_t ps = psa_crypto_init();
    if (ps != PSA_SUCCESS) {
        snprintf(ctx->tls_error, sizeof(ctx->tls_error), "PSA crypto init failed (%d)", (int)ps);
        log_error("%s", ctx->tls_error);
        return ctx;
    }

    static const char *pers = "navinet";
    int ret = mbedtls_ctr_drbg_seed(&ctx->ctr_drbg, mbedtls_entropy_func, &ctx->entropy,
                                    (const unsigned char *)pers, strlen(pers));
    if (ret != 0) {
        char mbuf[128];
        mbed_error_string(ret, mbuf, sizeof(mbuf));
        snprintf(ctx->tls_error, sizeof(ctx->tls_error), "RNG seed failed: %s", mbuf);
        log_error("%s", ctx->tls_error);
        return ctx;
    }

    if (ca_bundle_path == NULL || ca_bundle_path[0] == '\0') {
        snprintf(ctx->tls_error, sizeof(ctx->tls_error), "no CA bundle configured");
        log_error("%s", ctx->tls_error);
        return ctx;
    }
    {
        FILE *f = fopen(ca_bundle_path, "rb");
        if (f == NULL) {
            snprintf(ctx->tls_error, sizeof(ctx->tls_error), "cannot open CA bundle %s: %s",
                     ca_bundle_path, strerror(errno));
            log_error("%s", ctx->tls_error);
            return ctx;
        }
        size_t cap = 64 * 1024;
        size_t len = 0;
        unsigned char *buf = dmfm_malloc(cap + 1);
        if (buf == NULL) {
            fclose(f);
            snprintf(ctx->tls_error, sizeof(ctx->tls_error), "cannot allocate CA buffer");
            log_error("%s", ctx->tls_error);
            return ctx;
        }
        for (;;) {
            if (len == cap) {
                if (cap >= 2 * 1024 * 1024) {
                    DMFM_FREE(buf);
                    fclose(f);
                    snprintf(ctx->tls_error, sizeof(ctx->tls_error),
                             "CA bundle %s is too large", ca_bundle_path);
                    log_error("%s", ctx->tls_error);
                    return ctx;
                }
                cap *= 2;
                unsigned char *nbuf = dmfm_realloc(buf, cap + 1);
                if (nbuf == NULL) {
                    DMFM_FREE(buf);
                    fclose(f);
                    snprintf(ctx->tls_error, sizeof(ctx->tls_error),
                             "cannot allocate CA buffer");
                    log_error("%s", ctx->tls_error);
                    return ctx;
                }
                buf = nbuf;
            }
            size_t n = fread(buf + len, 1, cap - len, f);
            len += n;
            if (n == 0) {
                if (ferror(f)) {
                    DMFM_FREE(buf);
                    fclose(f);
                    snprintf(ctx->tls_error, sizeof(ctx->tls_error),
                             "cannot read CA bundle %s", ca_bundle_path);
                    log_error("%s", ctx->tls_error);
                    return ctx;
                }
                break;
            }
        }
        fclose(f);
        buf[len] = '\0';
        ret = mbedtls_x509_crt_parse(&ctx->ca, buf, len + 1);
        DMFM_FREE(buf);
    }
    if (ret < 0) {
        char mbuf[128];
        mbed_error_string(ret, mbuf, sizeof(mbuf));
        snprintf(ctx->tls_error, sizeof(ctx->tls_error), "cannot load CA bundle %s: %s",
                 ca_bundle_path, mbuf);
        log_error("%s", ctx->tls_error);
        return ctx;
    }
    if (ret > 0) {
        log_info("CA bundle %s: %d certificates failed to parse", ca_bundle_path, ret);
    }
    ctx->tls_ready = true;
    log_info("TLS ready (CA bundle %s, mbedTLS %s)", ca_bundle_path, MBEDTLS_VERSION_STRING);
    return ctx;
}

void net_free(struct net_ctx *ctx)
{
    if (ctx == NULL) {
        return;
    }
    mbedtls_x509_crt_free(&ctx->ca);
    mbedtls_ctr_drbg_free(&ctx->ctr_drbg);
    mbedtls_entropy_free(&ctx->entropy);
    DMFM_FREE(ctx);
}

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' ||
                       s[len - 1] == '\r' || s[len - 1] == '\n')) {
        s[--len] = '\0';
    }
    return s;
}

static int append_bytes(unsigned char **body, size_t *len, size_t *cap,
                        const unsigned char *data, size_t n, size_t max_body,
                        char *err, size_t errlen)
{
    if (n > max_body - *len) {
        set_err(err, errlen, "page too large");
        return -1;
    }
    if (*len + n + 1 > *cap) {
        size_t new_cap = *cap ? *cap : 1024;
        while (new_cap < *len + n + 1) {
            new_cap *= 2;
        }
        if (new_cap > max_body + 1) {
            new_cap = max_body + 1;
        }
        unsigned char *p = dmfm_realloc(*body, new_cap);
        if (p == NULL) {
            set_err(err, errlen, "out of memory");
            return -1;
        }
        *body = p;
        *cap = new_cap;
    }
    dmfm_memcpy(*body + *len, data, n);
    *len += n;
    return 0;
}

static void format_host_header(const struct url *u, char *out, size_t cap)
{
    char host[300];
    if (strchr(u->host, ':') != NULL) {
        snprintf(host, sizeof(host), "[%s]", u->host);
    } else {
        snprintf(host, sizeof(host), "%s", u->host);
    }
    int def = url_default_port(u->scheme);
    if (u->port > 0 && u->port != def) {
        snprintf(out, cap, "%s:%d", host, u->port);
    } else {
        snprintf(out, cap, "%s", host);
    }
}

struct bio_ctx {
    int fd;
};

struct tls_conn {
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    struct bio_ctx bio;
    bool active;
};

struct http_job {
    struct sl_task task;
    int result;
    bool finished;

    struct net_ctx *ctx;
    int timeout_ms;
    size_t max_body;
    struct http_response_policy policy;
    bool has_policy;
    char errbuf[256];

    char *current;
    enum http_method req_method;
    const char *req_ct;
    const char *req_body;
    size_t req_body_len;
    char *ct_own;
    unsigned char *body_own;
    int hop;

    struct url u;
    struct addrinfo *addrs;
    struct addrinfo *ai;
    int fd;
    int connect_socket;
    bool connect_ok;
    int last_errno;
    int64_t connect_deadline;
    int64_t deadline;
    struct tls_conn tls;
    bool tls_contexts;
    bool use_tls;

    unsigned char inbuf[4096];
    size_t in_len;
    size_t in_pos;

    char *header;
    size_t header_len;
    char *request;
    size_t request_len;
    size_t send_pos;

    struct http_response resp;
    size_t body_cap;
    size_t body_pos;
    size_t body_remaining;
    bool chunked;
    bool streaming;
    long long content_length;
    char chunk_line[128];
    size_t chunk_line_len;
    int64_t budget_deadline;
};


static void http_close_connection(struct http_job *job)
{
    if (job->addrs != NULL) {
        freeaddrinfo(job->addrs);
        job->addrs = NULL;
    }
    job->ai = NULL;
    if (job->tls_contexts) {
        if (job->tls.active) {
            (void)mbedtls_ssl_close_notify(&job->tls.ssl);
        }
        mbedtls_ssl_free(&job->tls.ssl);
        mbedtls_ssl_config_free(&job->tls.conf);
        job->tls_contexts = false;
        job->tls.active = false;
    }
    if (job->fd >= 0) {
        close(job->fd);
        job->fd = -1;
    }
    if (job->request != NULL) {
        DMFM_FREE(job->request);
        job->request = NULL;
    }
    job->request_len = 0;
    job->send_pos = 0;
    if (job->header != NULL) {
        DMFM_FREE(job->header);
        job->header = NULL;
    }
    job->header_len = 0;
    job->in_len = 0;
    job->in_pos = 0;
    job->use_tls = false;
}

static void http_stream_timeout(struct http_job *job)
{
    char tbuf[32];
    format_timeout_ms(job->timeout_ms, tbuf, sizeof(tbuf));
    set_err(job->errbuf, sizeof(job->errbuf), "timed out after %s", tbuf);
}

static int bio_send(void *p, const unsigned char *buf, size_t len)
{
    struct bio_ctx *b = p;
    ssize_t n = send(b->fd, buf, len, MSG_NOSIGNAL);
    if (n >= 0) {
        return (int)n;
    }
    if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
        return MBEDTLS_ERR_SSL_WANT_WRITE;
    }
    return MBEDTLS_ERR_NET_SEND_FAILED;
}

static int bio_recv(void *p, unsigned char *buf, size_t len)
{
    struct bio_ctx *b = p;
    ssize_t n = recv(b->fd, buf, len, 0);
    if (n >= 0) {
        return (int)n;
    }
    if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
        return MBEDTLS_ERR_SSL_WANT_READ;
    }
    return MBEDTLS_ERR_NET_RECV_FAILED;
}

static int http_tls_prepare(struct http_job *job, const char *host)
{
    if (!job->ctx->tls_ready) {
        set_err(job->errbuf, sizeof(job->errbuf), "TLS unavailable: %s",
                job->ctx->tls_error[0] ? job->ctx->tls_error : "no CA bundle");
        return -1;
    }
    dmfm_memset(&job->tls, 0, sizeof(job->tls));
    mbedtls_ssl_init(&job->tls.ssl);
    mbedtls_ssl_config_init(&job->tls.conf);
    job->tls_contexts = true;
    job->tls.bio.fd = job->fd;

    int ret = mbedtls_ssl_config_defaults(&job->tls.conf, MBEDTLS_SSL_IS_CLIENT,
                                          MBEDTLS_SSL_TRANSPORT_STREAM,
                                          MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret != 0) {
        char mbuf[128];
        mbed_error_string(ret, mbuf, sizeof(mbuf));
        set_err(job->errbuf, sizeof(job->errbuf), "TLS config failed: %s", mbuf);
        return -1;
    }
    mbedtls_ssl_conf_authmode(&job->tls.conf,
                              job->ctx->insecure ? MBEDTLS_SSL_VERIFY_NONE
                                                 : MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&job->tls.conf, &job->ctx->ca, NULL);
    mbedtls_ssl_conf_rng(&job->tls.conf, mbedtls_ctr_drbg_random,
                         &job->ctx->ctr_drbg);
    mbedtls_ssl_conf_min_tls_version(&job->tls.conf, MBEDTLS_SSL_VERSION_TLS1_2);

    ret = mbedtls_ssl_setup(&job->tls.ssl, &job->tls.conf);
    if (ret != 0) {
        char mbuf[128];
        mbed_error_string(ret, mbuf, sizeof(mbuf));
        set_err(job->errbuf, sizeof(job->errbuf), "TLS setup failed: %s", mbuf);
        return -1;
    }
    ret = mbedtls_ssl_set_hostname(&job->tls.ssl, host);
    if (ret != 0) {
        set_err(job->errbuf, sizeof(job->errbuf), "TLS hostname setup failed");
        return -1;
    }
    mbedtls_ssl_set_bio(&job->tls.ssl, &job->tls.bio, bio_send, bio_recv, NULL);
    return 0;
}

/* Returns bytes > 0, 0 for EOF, -2 for would-block (sets *want), or -1. */
static int http_stream_read(struct http_job *job, unsigned char *buf, size_t len,
                            int *want)
{
    if (!job->use_tls) {
        ssize_t n = recv(job->fd, buf, len, 0);
        if (n >= 0) {
            return (int)n;
        }
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
            *want = POLLIN;
            return -2;
        }
        set_err(job->errbuf, sizeof(job->errbuf), "recv failed: %s",
                strerror(errno));
        return -1;
    }
    for (;;) {
        int ret = mbedtls_ssl_read(&job->tls.ssl, buf, len);
        if (ret > 0) {
            return ret;
        }
        if (ret == 0 || ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
            return 0;
        }
        if (ret == MBEDTLS_ERR_SSL_WANT_READ ||
            ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
            *want = ret == MBEDTLS_ERR_SSL_WANT_READ ? POLLIN : POLLOUT;
            return -2;
        }
        if (ret == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
            continue;
        }
        if (ret == MBEDTLS_ERR_SSL_TIMEOUT) {
            http_stream_timeout(job);
            return -1;
        }
        char mbuf[128];
        mbed_error_string(ret, mbuf, sizeof(mbuf));
        set_err(job->errbuf, sizeof(job->errbuf), "TLS read failed: %s", mbuf);
        return -1;
    }
}

/* Returns bytes > 0, -2 for would-block (sets *want), or -1. */
static int http_stream_write(struct http_job *job, const unsigned char *buf,
                             size_t len, int *want)
{
    if (!job->use_tls) {
        ssize_t n = send(job->fd, buf, len, MSG_NOSIGNAL);
        if (n > 0) {
            return (int)n;
        }
        if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) {
            *want = POLLOUT;
            return -2;
        }
        set_err(job->errbuf, sizeof(job->errbuf), "send failed: %s",
                errno != 0 ? strerror(errno) : "connection closed");
        return -1;
    }
    for (;;) {
        int ret = mbedtls_ssl_write(&job->tls.ssl, buf, len);
        if (ret > 0) {
            return ret;
        }
        if (ret == MBEDTLS_ERR_SSL_WANT_READ ||
            ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
            *want = ret == MBEDTLS_ERR_SSL_WANT_READ ? POLLIN : POLLOUT;
            return -2;
        }
        if (ret == MBEDTLS_ERR_SSL_TIMEOUT) {
            http_stream_timeout(job);
            return -1;
        }
        char mbuf[128];
        mbed_error_string(ret, mbuf, sizeof(mbuf));
        set_err(job->errbuf, sizeof(job->errbuf), "TLS write failed: %s", mbuf);
        return -1;
    }
}

static bool http_budget_expired(const struct http_job *job)
{
    return job->budget_deadline > 0 && now_ms() >= job->budget_deadline;
}

static bool http_header_complete(const struct http_job *job)
{
    size_t len = job->header_len;
    if (len >= 4 && memcmp(job->header + len - 4, "\r\n\r\n", 4) == 0) {
        return true;
    }
    return len >= 2 && job->header[len - 2] == '\n' &&
           job->header[len - 1] == '\n';
}

struct http_job *http_job_start(struct net_ctx *ctx, enum http_method method,
                                const char *url, const char *content_type,
                                const char *body, size_t body_len,
                                const struct http_opts *opts,
                                const struct http_response_policy *policy,
                                char *err, size_t errlen)
{
    if (err != NULL && errlen > 0) {
        err[0] = '\0';
    }
    if (ctx == NULL || url == NULL) {
        set_err(err, errlen, "invalid request");
        return NULL;
    }
    if (method != HTTP_METHOD_GET && method != HTTP_METHOD_POST) {
        set_err(err, errlen, "unsupported HTTP method");
        return NULL;
    }
    const char *ct = NULL;
    if (method == HTTP_METHOD_POST) {
        if (body_len > 0 && body == NULL) {
            set_err(err, errlen, "missing request body");
            return NULL;
        }
        ct = (content_type != NULL && content_type[0] != '\0')
                 ? content_type
                 : "application/x-www-form-urlencoded";
        if (strchr(ct, '\r') != NULL || strchr(ct, '\n') != NULL) {
            set_err(err, errlen, "invalid Content-Type");
            return NULL;
        }
    }

    struct http_job *job = dmfm_calloc(1, sizeof(*job));
    if (job == NULL) {
        set_err(err, errlen, "out of memory");
        return NULL;
    }
    sl_task_init(&job->task);
    job->ctx = ctx;
    job->timeout_ms = ctx->timeout_ms;
    job->max_body = DEFAULT_MAX_BODY;
    if (opts != NULL) {
        if (opts->timeout_ms > 0) {
            job->timeout_ms = opts->timeout_ms;
        }
        if (opts->max_body > 0) {
            job->max_body = opts->max_body;
        }
    }
    if (policy != NULL) {
        job->policy = *policy;
        job->has_policy = true;
    }
    job->req_method = method;
    job->fd = -1;
    job->current = dmfm_strdup(url);
    if (job->current == NULL) {
        http_job_free(job);
        set_err(err, errlen, "out of memory");
        return NULL;
    }
    if (method == HTTP_METHOD_POST) {
        job->ct_own = dmfm_strdup(ct);
        if (job->ct_own == NULL) {
            http_job_free(job);
            set_err(err, errlen, "out of memory");
            return NULL;
        }
        job->req_ct = job->ct_own;
        if (body_len > 0) {
            job->body_own = dmfm_malloc(body_len);
            if (job->body_own == NULL) {
                http_job_free(job);
                set_err(err, errlen, "out of memory");
                return NULL;
            }
            dmfm_memcpy(job->body_own, body, body_len);
            job->req_body = (const char *)job->body_own;
            job->req_body_len = body_len;
        }
    }
    return job;
}

const struct sl_task *http_job_task(const struct http_job *job)
{
    return job != NULL ? &job->task : NULL;
}

static int http_job_step_inner(struct http_job *job)
{
    SL_BEGIN(&job->task);
    for (;;) {
        if (job->hop >= MAX_REDIRECTS) {
            set_err(job->errbuf, sizeof(job->errbuf), "too many redirects");
            return SL_ERROR;
        }
        if (url_parse_absolute(job->current, &job->u, job->errbuf,
                               sizeof(job->errbuf)) != 0) {
            return SL_ERROR;
        }
        if (!url_is_http(&job->u)) {
            set_err(job->errbuf, sizeof(job->errbuf), "unsupported scheme: %s",
                    job->u.scheme);
            return SL_ERROR;
        }
        job->use_tls = strcmp(job->u.scheme, "https") == 0;

        char port[16];
        snprintf(port, sizeof(port), "%d", job->u.port);
        struct addrinfo hints;
        dmfm_memset(&hints, 0, sizeof(hints));
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        int gai = getaddrinfo(job->u.host, port, &hints, &job->addrs);
        if (gai != 0) {
            set_err(job->errbuf, sizeof(job->errbuf), "cannot resolve %s: %s",
                    job->u.host, gai_strerror(gai));
            return SL_ERROR;
        }

        job->fd = -1;
        job->last_errno = ECONNREFUSED;
        for (job->ai = job->addrs; job->ai != NULL; job->ai = job->ai->ai_next) {
            job->connect_socket = socket(job->ai->ai_family, job->ai->ai_socktype,
                                         job->ai->ai_protocol);
            if (job->connect_socket < 0) {
                job->last_errno = errno;
                continue;
            }
            int flags = fcntl(job->connect_socket, F_GETFL, 0);
            if (flags >= 0) {
                fcntl(job->connect_socket, F_SETFL, flags | O_NONBLOCK);
            }
            job->connect_deadline = now_ms() + job->timeout_ms;
            int rc = connect(job->connect_socket, job->ai->ai_addr,
                             job->ai->ai_addrlen);
            job->connect_ok = rc == 0;
            if (rc != 0 && errno == EINPROGRESS) {
                for (;;) {
                    if (now_ms() >= job->connect_deadline) {
                        job->last_errno = ETIMEDOUT;
                        break;
                    }
                    struct pollfd pfd;
                    pfd.fd = job->connect_socket;
                    pfd.events = POLLOUT;
                    pfd.revents = 0;
                    int pr = poll(&pfd, 1, 0);
                    if (pr > 0) {
                        int soerr = 0;
                        socklen_t slen = sizeof(soerr);
                        if (getsockopt(job->connect_socket, SOL_SOCKET, SO_ERROR,
                                       &soerr, &slen) == 0 &&
                            soerr == 0) {
                            job->connect_ok = true;
                        } else {
                            job->last_errno = soerr != 0 ? soerr : errno;
                        }
                        break;
                    }
                    if (pr < 0 && errno != EINTR) {
                        job->last_errno = errno;
                        break;
                    }
                    SL_WAIT_FD(&job->task, job->connect_socket, POLLOUT,
                               job->connect_deadline);
                }
            } else if (rc != 0) {
                job->last_errno = errno;
            }
            if (job->connect_ok) {
                job->fd = job->connect_socket;
                break;
            }
            close(job->connect_socket);
            job->connect_socket = -1;
        }
        if (job->addrs != NULL) {
            freeaddrinfo(job->addrs);
            job->addrs = NULL;
        }
        job->ai = NULL;
        if (job->fd < 0) {
            if (job->last_errno == ETIMEDOUT) {
                char tbuf[32];
                format_timeout_ms(job->timeout_ms, tbuf, sizeof(tbuf));
                set_err(job->errbuf, sizeof(job->errbuf),
                        "cannot connect to %s:%d: timed out after %s",
                        job->u.host, job->u.port, tbuf);
            } else {
                set_err(job->errbuf, sizeof(job->errbuf),
                        "cannot connect to %s:%d: %s", job->u.host, job->u.port,
                        strerror(job->last_errno));
            }
            return SL_ERROR;
        }

        job->deadline = now_ms() + job->timeout_ms;
        if (job->use_tls) {
            if (http_tls_prepare(job, job->u.host) != 0) {
                return SL_ERROR;
            }
            int ret = 0;
            for (;;) {
                ret = mbedtls_ssl_handshake(&job->tls.ssl);
                if (ret == 0) {
                    break;
                }
                if (ret == MBEDTLS_ERR_SSL_WANT_READ ||
                    ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
                    if (now_ms() >= job->deadline) {
                        char tbuf[32];
                        format_timeout_ms(job->timeout_ms, tbuf, sizeof(tbuf));
                        set_err(job->errbuf, sizeof(job->errbuf),
                                "TLS handshake timed out after %s", tbuf);
                        return SL_ERROR;
                    }
                    short ev = ret == MBEDTLS_ERR_SSL_WANT_READ ? POLLIN : POLLOUT;
                    SL_WAIT_FD(&job->task, job->fd, ev, job->deadline);
                    continue;
                }
                if (ret == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
                    continue;
                }
                break;
            }
            if (ret != 0) {
                if (ret == MBEDTLS_ERR_SSL_TIMEOUT) {
                    char tbuf[32];
                    format_timeout_ms(job->timeout_ms, tbuf, sizeof(tbuf));
                    set_err(job->errbuf, sizeof(job->errbuf),
                            "TLS handshake timed out after %s", tbuf);
                } else {
                    uint32_t flags = mbedtls_ssl_get_verify_result(&job->tls.ssl);
                    if (flags != 0 && !job->ctx->insecure) {
                        char info[256];
                        mbedtls_x509_crt_verify_info(info, sizeof(info), "", flags);
                        clean_info(info);
                        set_err(job->errbuf, sizeof(job->errbuf),
                                "certificate verification failed: %s", info);
                    } else {
                        char mbuf[128];
                        mbed_error_string(ret, mbuf, sizeof(mbuf));
                        set_err(job->errbuf, sizeof(job->errbuf),
                                "TLS handshake failed: %s", mbuf);
                    }
                }
                return SL_ERROR;
            }
            if (!job->ctx->insecure) {
                uint32_t flags = mbedtls_ssl_get_verify_result(&job->tls.ssl);
                if (flags != 0) {
                    char info[256];
                    mbedtls_x509_crt_verify_info(info, sizeof(info), "", flags);
                    clean_info(info);
                    set_err(job->errbuf, sizeof(job->errbuf),
                            "certificate verification failed: %s", info);
                    return SL_ERROR;
                }
            }
            job->tls.active = true;
            log_info("TLS %s: %s", job->u.host,
                     mbedtls_ssl_get_version(&job->tls.ssl));
        }

        char host_header[340];
        format_host_header(&job->u, host_header, sizeof(host_header));
        const char *path = job->u.path[0] != '\0' ? job->u.path : "/";
        const char *ct = job->req_ct;
        if (ct == NULL || ct[0] == '\0') {
            ct = "application/x-www-form-urlencoded";
        }
        char cookie_value[NET_COOKIE_HEADER_MAX];
        char cookie_line[NET_COOKIE_HEADER_MAX + 16];
        size_t cookie_len = net_cookie_build_header(
            &job->ctx->cookies, job->u.host, path, job->use_tls, cookie_value,
            sizeof(cookie_value));
        if (cookie_len > 0) {
            snprintf(cookie_line, sizeof(cookie_line), "Cookie: %s\r\n", cookie_value);
        } else {
            cookie_line[0] = '\0';
        }
        size_t req_cap = strlen(path) + strlen(host_header) + strlen(ct) +
                         strlen(cookie_line) + 256;
        job->request = dmfm_malloc(req_cap);
        if (job->request == NULL) {
            set_err(job->errbuf, sizeof(job->errbuf), "out of memory");
            return SL_ERROR;
        }
        int req_len;
        if (job->req_method == HTTP_METHOD_POST) {
            req_len = snprintf(job->request, req_cap,
                               "POST %s HTTP/1.1\r\n"
                               "Host: %s\r\n"
                               "User-Agent: NaviNet/" NAVINET_VERSION
                               " (Miyoo Mini Plus; HTML 3.2)\r\n"
                               "Accept: text/html, text/plain;q=0.9, */*;q=0.1\r\n"
                               "Accept-Encoding: identity\r\n"
                               "%s"
                               "Content-Type: %s\r\n"
                               "Content-Length: %zu\r\n"
                               "Connection: close\r\n"
                               "\r\n",
                               path, host_header, cookie_line, ct, job->req_body_len);
        } else {
            req_len = snprintf(job->request, req_cap,
                               "GET %s HTTP/1.1\r\n"
                               "Host: %s\r\n"
                               "User-Agent: NaviNet/" NAVINET_VERSION
                               " (Miyoo Mini Plus; HTML 3.2)\r\n"
                               "Accept: text/html, text/plain;q=0.9, */*;q=0.1\r\n"
                               "Accept-Encoding: identity\r\n"
                               "%s"
                               "Connection: close\r\n"
                               "\r\n",
                               path, host_header, cookie_line);
        }
        if (req_len < 0 || (size_t)req_len >= req_cap) {
            set_err(job->errbuf, sizeof(job->errbuf), "request is too long");
            return SL_ERROR;
        }
        job->request_len = (size_t)req_len;
        job->send_pos = 0;
        while (job->send_pos < job->request_len) {
            if (now_ms() >= job->deadline) {
                http_stream_timeout(job);
                return SL_ERROR;
            }
            int want = 0;
            int n = http_stream_write(
                job, (const unsigned char *)job->request + job->send_pos,
                job->request_len - job->send_pos, &want);
            if (n == -2) {
                SL_WAIT_FD(&job->task, job->fd, (short)want, job->deadline);
                continue;
            }
            if (n < 0) {
                return SL_ERROR;
            }
            job->send_pos += (size_t)n;
            if (http_budget_expired(job)) {
                SL_PAUSE(&job->task);
            }
        }
        DMFM_FREE(job->request);
        job->request = NULL;
        if (job->req_method == HTTP_METHOD_POST && job->req_body_len > 0) {
            job->send_pos = 0;
            while (job->send_pos < job->req_body_len) {
                if (now_ms() >= job->deadline) {
                    http_stream_timeout(job);
                    return SL_ERROR;
                }
                int want = 0;
                int n = http_stream_write(
                    job, (const unsigned char *)job->req_body + job->send_pos,
                    job->req_body_len - job->send_pos, &want);
                if (n == -2) {
                    SL_WAIT_FD(&job->task, job->fd, (short)want, job->deadline);
                    continue;
                }
                if (n < 0) {
                    return SL_ERROR;
                }
                job->send_pos += (size_t)n;
                if (http_budget_expired(job)) {
                    SL_PAUSE(&job->task);
                }
            }
        }

        job->header = dmfm_malloc(MAX_HEADER_BYTES + 1);
        if (job->header == NULL) {
            set_err(job->errbuf, sizeof(job->errbuf), "out of memory");
            return SL_ERROR;
        }
        job->header_len = 0;
        for (;;) {
            if (http_header_complete(job)) {
                break;
            }
            if (job->header_len >= MAX_HEADER_BYTES) {
                set_err(job->errbuf, sizeof(job->errbuf),
                        "response headers too large");
                return SL_ERROR;
            }
            if (job->in_pos >= job->in_len) {
                if (now_ms() >= job->deadline) {
                    http_stream_timeout(job);
                    return SL_ERROR;
                }
                int want = 0;
                int n = http_stream_read(job, job->inbuf, sizeof(job->inbuf), &want);
                if (n == -2) {
                    SL_WAIT_FD(&job->task, job->fd, (short)want, job->deadline);
                    continue;
                }
                if (n < 0) {
                    return SL_ERROR;
                }
                if (n == 0) {
                    set_err(job->errbuf, sizeof(job->errbuf),
                            "connection closed before response headers");
                    return SL_ERROR;
                }
                job->in_len = (size_t)n;
                job->in_pos = 0;
            }
            while (job->in_pos < job->in_len &&
                   job->header_len < MAX_HEADER_BYTES) {
                char ch = (char)job->inbuf[job->in_pos++];
                job->header[job->header_len++] = ch;
                if (http_header_complete(job)) {
                    break;
                }
            }
            if (http_header_complete(job)) {
                break;
            }
            if (job->header_len >= MAX_HEADER_BYTES) {
                set_err(job->errbuf, sizeof(job->errbuf),
                        "response headers too large");
                return SL_ERROR;
            }
            if (http_budget_expired(job)) {
                SL_PAUSE(&job->task);
            }
        }
        job->header[job->header_len] = '\0';

        char *line_end = strchr(job->header, '\n');
        if (line_end == NULL) {
            set_err(job->errbuf, sizeof(job->errbuf), "malformed HTTP response");
            return SL_ERROR;
        }
        char *p = line_end + 1;
        if (line_end > job->header && line_end[-1] == '\r') {
            line_end[-1] = '\0';
        } else {
            *line_end = '\0';
        }
        if (strncmp(job->header, "HTTP/", 5) != 0) {
            set_err(job->errbuf, sizeof(job->errbuf), "not an HTTP response");
            return SL_ERROR;
        }
        char *sp = strchr(job->header, ' ');
        if (sp == NULL) {
            set_err(job->errbuf, sizeof(job->errbuf),
                    "malformed HTTP status line");
            return SL_ERROR;
        }
        int status = atoi(sp + 1);
        if (status < 100 || status > 999) {
            set_err(job->errbuf, sizeof(job->errbuf), "invalid HTTP status code");
            return SL_ERROR;
        }
        job->resp.status = status;
        const char *path_hdr = job->u.path[0] != '\0' ? job->u.path : "/";

        char location[URL_MAX];
        location[0] = '\0';
        char content_encoding[64];
        content_encoding[0] = '\0';
        long long content_length = -1;
        bool chunked = false;
        while (*p != '\0') {
            char *next = strchr(p, '\n');
            if (next == NULL) {
                break;
            }
            char *end = next;
            if (end > p && end[-1] == '\r') {
                end--;
            }
            *end = '\0';
            if (*p == '\0') {
                break;
            }
            char *colon = strchr(p, ':');
            if (colon != NULL) {
                *colon = '\0';
                char *name = trim(p);
                char *value = trim(colon + 1);
                if (strcasecmp(name, "content-type") == 0) {
                    DMFM_FREE(job->resp.content_type);
                    job->resp.content_type = dmfm_strdup(value);
                } else if (strcasecmp(name, "content-disposition") == 0) {
                    DMFM_FREE(job->resp.content_disposition);
                    job->resp.content_disposition = dmfm_strdup(value);
                } else if (strcasecmp(name, "location") == 0) {
                    snprintf(location, sizeof(location), "%s", value);
                } else if (strcasecmp(name, "content-length") == 0) {
                    char *endp = NULL;
                    long long v = strtoll(value, &endp, 10);
                    if (endp != value && v >= 0) {
                        content_length = v;
                    }
                } else if (strcasecmp(name, "transfer-encoding") == 0) {
                    if (strcasestr(value, "chunked") != NULL) {
                        chunked = true;
                    }
                } else if (strcasecmp(name, "content-encoding") == 0) {
                    snprintf(content_encoding, sizeof(content_encoding), "%s", value);
                } else if (strcasecmp(name, "set-cookie") == 0) {
                    net_cookie_jar_store(&job->ctx->cookies, job->u.host, path_hdr,
                                         job->use_tls, value);
                }
            }
            p = next + 1;
        }
        DMFM_FREE(job->header);
        job->header = NULL;
        job->header_len = 0;

        bool is_redirect = (status == 301 || status == 302 || status == 303 ||
                            status == 307 || status == 308);
        if (is_redirect && location[0] != '\0') {
            int redirect_status = job->resp.status;
            struct url next;
            if (url_resolve(job->current, location, &next, job->errbuf,
                            sizeof(job->errbuf)) != 0) {
                return SL_ERROR;
            }
            char next_str[URL_MAX];
            if (url_to_string(&next, next_str, sizeof(next_str)) != 0) {
                set_err(job->errbuf, sizeof(job->errbuf),
                        "redirect URL is too long");
                return SL_ERROR;
            }
            char *new_current = dmfm_strdup(next_str);
            if (new_current == NULL) {
                set_err(job->errbuf, sizeof(job->errbuf), "out of memory");
                return SL_ERROR;
            }
            DMFM_FREE(job->current);
            job->current = new_current;
            if (redirect_status == 303 ||
                ((redirect_status == 301 || redirect_status == 302) &&
                 job->req_method == HTTP_METHOD_POST)) {
                job->req_method = HTTP_METHOD_GET;
                job->req_body = NULL;
                job->req_body_len = 0;
                job->req_ct = NULL;
            }
            http_response_free(&job->resp);
            http_close_connection(job);
            job->hop++;
            continue;
        }

        if (content_encoding[0] != '\0' &&
            strcasecmp(content_encoding, "identity") != 0) {
            set_err(job->errbuf, sizeof(job->errbuf),
                    "unsupported Content-Encoding: %s", content_encoding);
            return SL_ERROR;
        }

        job->streaming = false;
        if (job->has_policy && job->policy.on_headers != NULL) {
            int mode = job->policy.on_headers(job->policy.ctx, job->current,
                                               &job->resp, job->errbuf,
                                               sizeof(job->errbuf));
            if (mode < 0) {
                return SL_ERROR;
            }
            job->streaming = mode != 0;
            if (job->streaming && job->policy.on_write == NULL) {
                set_err(job->errbuf, sizeof(job->errbuf),
                        "streaming sink unavailable");
                return SL_ERROR;
            }
        }
        job->chunked = chunked;
        job->content_length = content_length;
        job->body_cap = 0;
        job->body_pos = 0;
        job->body_remaining = 0;

        if (job->chunked) {
            for (;;) {
                job->chunk_line_len = 0;
                for (;;) {
                    if (job->in_pos >= job->in_len) {
                        if (now_ms() >= job->deadline) {
                            http_stream_timeout(job);
                            return SL_ERROR;
                        }
                        int want = 0;
                        int n = http_stream_read(job, job->inbuf,
                                                 sizeof(job->inbuf), &want);
                        if (n == -2) {
                            SL_WAIT_FD(&job->task, job->fd, (short)want,
                                       job->deadline);
                            continue;
                        }
                        if (n < 0) {
                            return SL_ERROR;
                        }
                        if (n == 0) {
                            set_err(job->errbuf, sizeof(job->errbuf),
                                    "connection closed in chunked body");
                            return SL_ERROR;
                        }
                        job->in_len = (size_t)n;
                        job->in_pos = 0;
                    }
                    unsigned char ch = job->inbuf[job->in_pos++];
                    if (ch == '\n') {
                        break;
                    }
                    if (ch != '\r' &&
                        job->chunk_line_len + 1 < sizeof(job->chunk_line)) {
                        job->chunk_line[job->chunk_line_len++] = (char)ch;
                    }
                    if (http_budget_expired(job)) {
                        SL_PAUSE(&job->task);
                    }
                }
                job->chunk_line[job->chunk_line_len] = '\0';
                char *semi = strchr(job->chunk_line, ';');
                if (semi != NULL) {
                    *semi = '\0';
                }
                char *endp = NULL;
                unsigned long chunk = strtoul(job->chunk_line, &endp, 16);
                if (endp == job->chunk_line) {
                    set_err(job->errbuf, sizeof(job->errbuf),
                            "invalid chunk size");
                    return SL_ERROR;
                }
                if (chunk == 0) {
                    break;
                }
                if (!job->streaming &&
                    (size_t)chunk > job->max_body - job->resp.body_len) {
                    set_err(job->errbuf, sizeof(job->errbuf), "page too large");
                    return SL_ERROR;
                }
                job->body_remaining = (size_t)chunk;
                while (job->body_remaining > 0) {
                    if (job->in_pos >= job->in_len) {
                        if (now_ms() >= job->deadline) {
                            http_stream_timeout(job);
                            return SL_ERROR;
                        }
                        int want = 0;
                        int n = http_stream_read(job, job->inbuf,
                                                 sizeof(job->inbuf), &want);
                        if (n == -2) {
                            SL_WAIT_FD(&job->task, job->fd, (short)want,
                                       job->deadline);
                            continue;
                        }
                        if (n < 0) {
                            return SL_ERROR;
                        }
                        if (n == 0) {
                            set_err(job->errbuf, sizeof(job->errbuf),
                                    "connection closed early");
                            return SL_ERROR;
                        }
                        job->in_len = (size_t)n;
                        job->in_pos = 0;
                    }
                    size_t avail = job->in_len - job->in_pos;
                    if (avail > job->body_remaining) {
                        avail = job->body_remaining;
                    }
                    if (job->streaming) {
                        if (job->policy.on_write(job->policy.ctx,
                                                 job->inbuf + job->in_pos,
                                                 avail, job->errbuf,
                                                 sizeof(job->errbuf)) != 0) {
                            return SL_ERROR;
                        }
                    } else if (append_bytes(&job->resp.body, &job->resp.body_len,
                                            &job->body_cap,
                                            job->inbuf + job->in_pos, avail,
                                            job->max_body, job->errbuf,
                                            sizeof(job->errbuf)) != 0) {
                        return SL_ERROR;
                    }
                    job->in_pos += avail;
                    job->body_remaining -= avail;
                    if (http_budget_expired(job)) {
                        SL_PAUSE(&job->task);
                    }
                }
                job->body_remaining = 2;
                while (job->body_remaining > 0) {
                    if (job->in_pos >= job->in_len) {
                        if (now_ms() >= job->deadline) {
                            http_stream_timeout(job);
                            return SL_ERROR;
                        }
                        int want = 0;
                        int n = http_stream_read(job, job->inbuf,
                                                 sizeof(job->inbuf), &want);
                        if (n == -2) {
                            SL_WAIT_FD(&job->task, job->fd, (short)want,
                                       job->deadline);
                            continue;
                        }
                        if (n < 0) {
                            return SL_ERROR;
                        }
                        if (n == 0) {
                            set_err(job->errbuf, sizeof(job->errbuf),
                                    "connection closed early");
                            return SL_ERROR;
                        }
                        job->in_len = (size_t)n;
                        job->in_pos = 0;
                    }
                    size_t avail = job->in_len - job->in_pos;
                    if (avail > job->body_remaining) {
                        avail = job->body_remaining;
                    }
                    job->in_pos += avail;
                    job->body_remaining -= avail;
                }
            }
            if (!job->streaming) {
                if (job->resp.body == NULL) {
                    job->resp.body = dmfm_calloc(1, 1);
                    if (job->resp.body == NULL) {
                        set_err(job->errbuf, sizeof(job->errbuf),
                                "out of memory");
                        return SL_ERROR;
                    }
                } else {
                    job->resp.body[job->resp.body_len] = '\0';
                }
            }
        } else if (job->content_length >= 0) {
            if ((unsigned long long)job->content_length >
                (unsigned long long)(size_t)-1) {
                set_err(job->errbuf, sizeof(job->errbuf), "page too large");
                return SL_ERROR;
            }
            if (job->streaming) {
                job->body_remaining = (size_t)job->content_length;
                while (job->body_remaining > 0) {
                    if (job->in_pos >= job->in_len) {
                        if (now_ms() >= job->deadline) {
                            http_stream_timeout(job);
                            return SL_ERROR;
                        }
                        int want = 0;
                        int n = http_stream_read(job, job->inbuf,
                                                 sizeof(job->inbuf), &want);
                        if (n == -2) {
                            SL_WAIT_FD(&job->task, job->fd, (short)want,
                                       job->deadline);
                            continue;
                        }
                        if (n < 0) {
                            return SL_ERROR;
                        }
                        if (n == 0) {
                            set_err(job->errbuf, sizeof(job->errbuf),
                                    "connection closed early");
                            return SL_ERROR;
                        }
                        job->in_len = (size_t)n;
                        job->in_pos = 0;
                    }
                    size_t avail = job->in_len - job->in_pos;
                    if (avail > job->body_remaining) {
                        avail = job->body_remaining;
                    }
                    if (job->policy.on_write(job->policy.ctx,
                                             job->inbuf + job->in_pos, avail,
                                             job->errbuf,
                                             sizeof(job->errbuf)) != 0) {
                        return SL_ERROR;
                    }
                    job->in_pos += avail;
                    job->body_remaining -= avail;
                    if (http_budget_expired(job)) {
                        SL_PAUSE(&job->task);
                    }
                }
            } else {
                if ((unsigned long long)job->content_length >
                    (unsigned long long)job->max_body) {
                    set_err(job->errbuf, sizeof(job->errbuf),
                            "page too large (%lld bytes)", job->content_length);
                    return SL_ERROR;
                }
                job->resp.body = dmfm_malloc((size_t)job->content_length + 1);
                if (job->resp.body == NULL) {
                    set_err(job->errbuf, sizeof(job->errbuf), "out of memory");
                    return SL_ERROR;
                }
                job->body_pos = 0;
                job->body_remaining = (size_t)job->content_length;
                while (job->body_remaining > 0) {
                    if (job->in_pos >= job->in_len) {
                        if (now_ms() >= job->deadline) {
                            http_stream_timeout(job);
                            return SL_ERROR;
                        }
                        int want = 0;
                        int n = http_stream_read(job, job->inbuf,
                                                 sizeof(job->inbuf), &want);
                        if (n == -2) {
                            SL_WAIT_FD(&job->task, job->fd, (short)want,
                                       job->deadline);
                            continue;
                        }
                        if (n < 0) {
                            return SL_ERROR;
                        }
                        if (n == 0) {
                            set_err(job->errbuf, sizeof(job->errbuf),
                                    "connection closed early");
                            return SL_ERROR;
                        }
                        job->in_len = (size_t)n;
                        job->in_pos = 0;
                    }
                    size_t avail = job->in_len - job->in_pos;
                    if (avail > job->body_remaining) {
                        avail = job->body_remaining;
                    }
                    dmfm_memcpy(job->resp.body + job->body_pos,
                                job->inbuf + job->in_pos, avail);
                    job->in_pos += avail;
                    job->body_pos += avail;
                    job->body_remaining -= avail;
                    if (http_budget_expired(job)) {
                        SL_PAUSE(&job->task);
                    }
                }
                job->resp.body[(size_t)job->content_length] = '\0';
                job->resp.body_len = (size_t)job->content_length;
            }
        } else {
            for (;;) {
                if (job->in_pos >= job->in_len) {
                    if (now_ms() >= job->deadline) {
                        http_stream_timeout(job);
                        return SL_ERROR;
                    }
                    int want = 0;
                    int n = http_stream_read(job, job->inbuf,
                                             sizeof(job->inbuf), &want);
                    if (n == -2) {
                        SL_WAIT_FD(&job->task, job->fd, (short)want,
                                   job->deadline);
                        continue;
                    }
                    if (n < 0) {
                        return SL_ERROR;
                    }
                    if (n == 0) {
                        break;
                    }
                    job->in_len = (size_t)n;
                    job->in_pos = 0;
                }
                size_t avail = job->in_len - job->in_pos;
                if (job->streaming) {
                    if (job->policy.on_write(job->policy.ctx,
                                             job->inbuf + job->in_pos, avail,
                                             job->errbuf,
                                             sizeof(job->errbuf)) != 0) {
                        return SL_ERROR;
                    }
                } else if (append_bytes(&job->resp.body, &job->resp.body_len,
                                        &job->body_cap,
                                        job->inbuf + job->in_pos, avail,
                                        job->max_body, job->errbuf,
                                        sizeof(job->errbuf)) != 0) {
                    return SL_ERROR;
                }
                job->in_pos += avail;
                if (http_budget_expired(job)) {
                    SL_PAUSE(&job->task);
                }
            }
            if (!job->streaming) {
                if (job->resp.body == NULL) {
                    job->resp.body = dmfm_calloc(1, 1);
                    if (job->resp.body == NULL) {
                        set_err(job->errbuf, sizeof(job->errbuf),
                                "out of memory");
                        return SL_ERROR;
                    }
                } else {
                    job->resp.body[job->resp.body_len] = '\0';
                }
            }
        }

        job->resp.body_len = job->streaming ? 0 : job->resp.body_len;
        job->resp.final_url = job->current;
        job->current = NULL;
        bool streamed = job->resp.body == NULL;
        if (job->req_method == HTTP_METHOD_POST) {
            if (streamed) {
                log_info("HTTP POST %s -> %d (streamed)", job->resp.final_url,
                         job->resp.status);
            } else {
                log_info("HTTP POST %s -> %d (%zu bytes)", job->resp.final_url,
                         job->resp.status, job->resp.body_len);
            }
        } else if (streamed) {
            log_info("HTTP %s -> %d (streamed)", job->resp.final_url,
                     job->resp.status);
        } else {
            log_info("HTTP %s -> %d (%zu bytes)", job->resp.final_url,
                     job->resp.status, job->resp.body_len);
        }
        http_close_connection(job);
        return SL_DONE;
    }
    SL_END(&job->task);
}

int http_job_step(struct http_job *job, int budget_ms)
{
    if (job == NULL) {
        return SL_ERROR;
    }
    if (job->finished) {
        return job->result;
    }
    job->budget_deadline = budget_ms > 0 ? now_ms() + budget_ms : 0;
    int rc = http_job_step_inner(job);
    if (rc != SL_PENDING) {
        job->finished = true;
        job->result = rc;
        sl_task_set_run(&job->task);
    }
    return rc;
}

int http_job_take(struct http_job *job, struct http_response *resp, char *err,
                  size_t errlen)
{
    if (resp != NULL) {
        dmfm_memset(resp, 0, sizeof(*resp));
    }
    if (err != NULL && errlen > 0) {
        err[0] = '\0';
    }
    if (job == NULL || !job->finished) {
        set_err(err, errlen, "request is still pending");
        return -1;
    }
    if (job->result == SL_DONE && resp != NULL) {
        *resp = job->resp;
        dmfm_memset(&job->resp, 0, sizeof(job->resp));
        return 0;
    }
    if (job->errbuf[0] != '\0') {
        set_err(err, errlen, "%s", job->errbuf);
    } else if (job->result != SL_DONE) {
        set_err(err, errlen, "request failed");
    }
    return -1;
}

void http_job_free(struct http_job *job)
{
    if (job == NULL) {
        return;
    }
    http_close_connection(job);
    http_response_free(&job->resp);
    DMFM_FREE(job->current);
    DMFM_FREE(job->ct_own);
    DMFM_FREE(job->body_own);
    DMFM_FREE(job);
}

static int http_job_wait_sync(struct http_job *job)
{
    for (;;) {
        int rc = http_job_step(job, 0);
        if (rc != SL_PENDING) {
            return rc;
        }
        const struct sl_task *task = http_job_task(job);
        if (task->wait_kind == SL_WAIT_FD) {
            int64_t now = now_ms();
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
            if (pr < 0) {
                set_err(job->errbuf, sizeof(job->errbuf), "poll failed: %s",
                        strerror(errno));
                job->finished = true;
                job->result = SL_ERROR;
                return SL_ERROR;
            }
        }
    }
}

int http_request_ex(struct net_ctx *ctx, enum http_method method,
                    const char *url, const char *content_type, const char *body,
                    size_t body_len, const struct http_opts *opts,
                    const struct http_response_policy *policy,
                    struct http_response *resp, char *err, size_t errlen)
{
    if (err != NULL && errlen > 0) {
        err[0] = '\0';
    }
    if (resp != NULL) {
        dmfm_memset(resp, 0, sizeof(*resp));
    }
    if (ctx == NULL || url == NULL || resp == NULL) {
        set_err(err, errlen, "invalid request");
        return -1;
    }
    struct http_job *job = http_job_start(ctx, method, url, content_type, body,
                                          body_len, opts, policy, err, errlen);
    if (job == NULL) {
        return -1;
    }
    (void)http_job_wait_sync(job);
    int rc = http_job_take(job, resp, err, errlen);
    http_job_free(job);
    return rc;
}

int http_request(struct net_ctx *ctx, enum http_method method, const char *url,
                 const char *content_type, const char *body, size_t body_len,
                 const struct http_opts *opts, struct http_response *resp,
                 char *err, size_t errlen)
{
    return http_request_ex(ctx, method, url, content_type, body, body_len, opts,
                           NULL, resp, err, errlen);
}

int http_get(struct net_ctx *ctx, const char *url, const struct http_opts *opts,
             struct http_response *resp, char *err, size_t errlen)
{
    return http_request(ctx, HTTP_METHOD_GET, url, NULL, NULL, 0, opts, resp, err,
                        errlen);
}

int http_post(struct net_ctx *ctx, const char *url, const char *content_type,
              const char *body, size_t body_len, const struct http_opts *opts,
              struct http_response *resp, char *err, size_t errlen)
{
    return http_request(ctx, HTTP_METHOD_POST, url, content_type, body, body_len,
                        opts, resp, err, errlen);
}

void http_response_free(struct http_response *resp)
{
    if (resp == NULL) {
        return;
    }
    DMFM_FREE(resp->final_url);
    DMFM_FREE(resp->content_type);
    DMFM_FREE(resp->content_disposition);
    DMFM_FREE(resp->body);
    dmfm_memset(resp, 0, sizeof(*resp));
}
