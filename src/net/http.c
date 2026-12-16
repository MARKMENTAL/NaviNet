#include "platform/dmfm.h"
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

struct bio_ctx {
    int fd;
    int64_t deadline_ms;
};

struct tls_conn {
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    struct bio_ctx bio;
    bool active;
};

struct stream {
    int fd;
    bool tls;
    mbedtls_ssl_context *ssl;
    int64_t deadline_ms;
    int timeout_ms;
    char error[200];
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

static int remaining_ms(int64_t deadline)
{
    int64_t rem = deadline - now_ms();
    if (rem <= 0) {
        return 0;
    }
    if (rem > 600000) {
        return 600000;
    }
    return (int)rem;
}

/* Returns 1 ready, 0 timeout, -1 error. */
static int wait_fd(int fd, short events, int64_t deadline)
{
    for (;;) {
        int rem = remaining_ms(deadline);
        if (rem <= 0) {
            return 0;
        }
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = events;
        pfd.revents = 0;
        int r = poll(&pfd, 1, rem);
        if (r > 0) {
            return 1;
        }
        if (r == 0) {
            return 0;
        }
        if (errno != EINTR) {
            return -1;
        }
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

static int connect_host(const struct url *u, int timeout_ms, char *err, size_t errlen)
{
    char port[16];
    snprintf(port, sizeof(port), "%d", u->port);

    struct addrinfo hints;
    dmfm_memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *res = NULL;
    int gai = getaddrinfo(u->host, port, &hints, &res);
    if (gai != 0) {
        set_err(err, errlen, "cannot resolve %s: %s", u->host, gai_strerror(gai));
        return -1;
    }

    int fd = -1;
    int last_errno = ECONNREFUSED;
    for (struct addrinfo *ai = res; ai != NULL; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s < 0) {
            last_errno = errno;
            continue;
        }
        int flags = fcntl(s, F_GETFL, 0);
        if (flags >= 0) {
            fcntl(s, F_SETFL, flags | O_NONBLOCK);
        }
        int64_t deadline = now_ms() + timeout_ms;
        int rc = connect(s, ai->ai_addr, ai->ai_addrlen);
        if (rc != 0) {
            if (errno == EINPROGRESS) {
                int w = wait_fd(s, POLLOUT, deadline);
                if (w == 1) {
                    int soerr = 0;
                    socklen_t slen = sizeof(soerr);
                    if (getsockopt(s, SOL_SOCKET, SO_ERROR, &soerr, &slen) == 0 && soerr == 0) {
                        rc = 0;
                    } else {
                        last_errno = soerr != 0 ? soerr : errno;
                    }
                } else if (w == 0) {
                    last_errno = ETIMEDOUT;
                } else {
                    last_errno = errno;
                }
            } else {
                last_errno = errno;
            }
        }
        if (rc == 0) {
            fd = s;
            break;
        }
        close(s);
    }
    freeaddrinfo(res);
    if (fd < 0) {
        if (last_errno == ETIMEDOUT) {
            char tbuf[32];
            format_timeout_ms(timeout_ms, tbuf, sizeof(tbuf));
            set_err(err, errlen, "cannot connect to %s:%d: timed out after %s",
                    u->host, u->port, tbuf);
        } else {
            set_err(err, errlen, "cannot connect to %s:%d: %s", u->host, u->port,
                    strerror(last_errno));
        }
        return -1;
    }
    return fd;
}

static int bio_send(void *p, const unsigned char *buf, size_t len)
{
    struct bio_ctx *b = p;
    int w = wait_fd(b->fd, POLLOUT, b->deadline_ms);
    if (w == 0) {
        return MBEDTLS_ERR_SSL_TIMEOUT;
    }
    if (w < 0) {
        return MBEDTLS_ERR_NET_SEND_FAILED;
    }
    ssize_t n = send(b->fd, buf, len, MSG_NOSIGNAL);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
            return MBEDTLS_ERR_SSL_WANT_WRITE;
        }
        return MBEDTLS_ERR_NET_SEND_FAILED;
    }
    return (int)n;
}

static int bio_recv(void *p, unsigned char *buf, size_t len)
{
    struct bio_ctx *b = p;
    int w = wait_fd(b->fd, POLLIN, b->deadline_ms);
    if (w == 0) {
        return MBEDTLS_ERR_SSL_TIMEOUT;
    }
    if (w < 0) {
        return MBEDTLS_ERR_NET_RECV_FAILED;
    }
    ssize_t n = recv(b->fd, buf, len, 0);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
            return MBEDTLS_ERR_SSL_WANT_READ;
        }
        return MBEDTLS_ERR_NET_RECV_FAILED;
    }
    return (int)n;
}

static void tls_stop(struct tls_conn *conn)
{
    if (!conn->active) {
        return;
    }
    (void)mbedtls_ssl_close_notify(&conn->ssl);
    mbedtls_ssl_free(&conn->ssl);
    mbedtls_ssl_config_free(&conn->conf);
    conn->active = false;
}

static int tls_start(struct net_ctx *ctx, int fd, const char *host, int64_t deadline_ms,
                     int timeout_ms, struct tls_conn *conn, char *err, size_t errlen)
{
    dmfm_memset(conn, 0, sizeof(*conn));
    if (!ctx->tls_ready) {
        set_err(err, errlen, "TLS unavailable: %s",
                ctx->tls_error[0] ? ctx->tls_error : "no CA bundle");
        return -1;
    }

    mbedtls_ssl_init(&conn->ssl);
    mbedtls_ssl_config_init(&conn->conf);
    conn->bio.fd = fd;
    conn->bio.deadline_ms = deadline_ms;

    int ret = mbedtls_ssl_config_defaults(&conn->conf, MBEDTLS_SSL_IS_CLIENT,
                                          MBEDTLS_SSL_TRANSPORT_STREAM,
                                          MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret != 0) {
        char mbuf[128];
        mbed_error_string(ret, mbuf, sizeof(mbuf));
        set_err(err, errlen, "TLS config failed: %s", mbuf);
        goto fail;
    }

    mbedtls_ssl_conf_authmode(&conn->conf,
                              ctx->insecure ? MBEDTLS_SSL_VERIFY_NONE : MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&conn->conf, &ctx->ca, NULL);
    mbedtls_ssl_conf_rng(&conn->conf, mbedtls_ctr_drbg_random, &ctx->ctr_drbg);
    mbedtls_ssl_conf_min_tls_version(&conn->conf, MBEDTLS_SSL_VERSION_TLS1_2);

    ret = mbedtls_ssl_setup(&conn->ssl, &conn->conf);
    if (ret != 0) {
        char mbuf[128];
        mbed_error_string(ret, mbuf, sizeof(mbuf));
        set_err(err, errlen, "TLS setup failed: %s", mbuf);
        goto fail;
    }
    ret = mbedtls_ssl_set_hostname(&conn->ssl, host);
    if (ret != 0) {
        set_err(err, errlen, "TLS hostname setup failed");
        goto fail;
    }
    mbedtls_ssl_set_bio(&conn->ssl, &conn->bio, bio_send, bio_recv, NULL);

    while ((ret = mbedtls_ssl_handshake(&conn->ssl)) != 0) {
        if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE ||
            ret == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
            if (remaining_ms(deadline_ms) <= 0) {
                char tbuf[32];
                format_timeout_ms(timeout_ms, tbuf, sizeof(tbuf));
                set_err(err, errlen, "TLS handshake timed out after %s", tbuf);
                goto fail;
            }
            continue;
        }
        break;
    }
    if (ret != 0) {
        if (ret == MBEDTLS_ERR_SSL_TIMEOUT) {
            char tbuf[32];
            format_timeout_ms(timeout_ms, tbuf, sizeof(tbuf));
            set_err(err, errlen, "TLS handshake timed out after %s", tbuf);
            goto fail;
        }
        uint32_t flags = mbedtls_ssl_get_verify_result(&conn->ssl);
        if (flags != 0 && !ctx->insecure) {
            char info[256];
            mbedtls_x509_crt_verify_info(info, sizeof(info), "", flags);
            clean_info(info);
            set_err(err, errlen, "certificate verification failed: %s", info);
        } else {
            char mbuf[128];
            mbed_error_string(ret, mbuf, sizeof(mbuf));
            set_err(err, errlen, "TLS handshake failed: %s", mbuf);
        }
        goto fail;
    }
    if (!ctx->insecure) {
        uint32_t flags = mbedtls_ssl_get_verify_result(&conn->ssl);
        if (flags != 0) {
            char info[256];
            mbedtls_x509_crt_verify_info(info, sizeof(info), "", flags);
            clean_info(info);
            set_err(err, errlen, "certificate verification failed: %s", info);
            goto fail;
        }
    }
    conn->active = true;
    log_info("TLS %s: %s", host, mbedtls_ssl_get_version(&conn->ssl));
    return 0;

fail:
    mbedtls_ssl_free(&conn->ssl);
    mbedtls_ssl_config_free(&conn->conf);
    conn->active = false;
    return -1;
}

static void stream_set_error(struct stream *st, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(st->error, sizeof(st->error), fmt, ap);
    va_end(ap);
}

static void stream_set_timeout_error(struct stream *st)
{
    char tbuf[32];
    format_timeout_ms(st->timeout_ms, tbuf, sizeof(tbuf));
    stream_set_error(st, "timed out after %s", tbuf);
}

static int stream_read(struct stream *st, unsigned char *buf, size_t len)
{
    for (;;) {
        int rem = remaining_ms(st->deadline_ms);
        if (rem <= 0) {
            stream_set_timeout_error(st);
            return -1;
        }
        if (!st->tls) {
            int w = wait_fd(st->fd, POLLIN, st->deadline_ms);
            if (w == 0) {
                stream_set_timeout_error(st);
                return -1;
            }
            if (w < 0) {
                stream_set_error(st, "poll failed: %s", strerror(errno));
                return -1;
            }
            ssize_t n = recv(st->fd, buf, len, 0);
            if (n >= 0) {
                return (int)n;
            }
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                continue;
            }
            stream_set_error(st, "recv failed: %s", strerror(errno));
            return -1;
        }
        int ret = mbedtls_ssl_read(st->ssl, buf, len);
        if (ret > 0) {
            return ret;
        }
        if (ret == 0 || ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
            return 0;
        }
        if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
            int w = wait_fd(st->fd, ret == MBEDTLS_ERR_SSL_WANT_READ ? POLLIN : POLLOUT,
                            st->deadline_ms);
            if (w <= 0) {
                if (w == 0) {
                    stream_set_timeout_error(st);
                } else {
                    stream_set_error(st, "poll failed: %s", strerror(errno));
                }
                return -1;
            }
            continue;
        }
        if (ret == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
            continue;
        }
        if (ret == MBEDTLS_ERR_SSL_TIMEOUT) {
            stream_set_timeout_error(st);
            return -1;
        }
        char mbuf[128];
        mbed_error_string(ret, mbuf, sizeof(mbuf));
        stream_set_error(st, "TLS read failed: %s", mbuf);
        return -1;
    }
}

static int stream_write_all(struct stream *st, const unsigned char *buf, size_t len)
{
    size_t off = 0;
    while (off < len) {
        int rem = remaining_ms(st->deadline_ms);
        if (rem <= 0) {
            stream_set_timeout_error(st);
            return -1;
        }
        if (!st->tls) {
            int w = wait_fd(st->fd, POLLOUT, st->deadline_ms);
            if (w == 0) {
                stream_set_timeout_error(st);
                return -1;
            }
            if (w < 0) {
                stream_set_error(st, "poll failed: %s", strerror(errno));
                return -1;
            }
            ssize_t n = send(st->fd, buf + off, len - off, MSG_NOSIGNAL);
            if (n > 0) {
                off += (size_t)n;
                continue;
            }
            if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) {
                continue;
            }
            stream_set_error(st, "send failed: %s", strerror(errno));
            return -1;
        }
        int ret = mbedtls_ssl_write(st->ssl, buf + off, len - off);
        if (ret > 0) {
            off += (size_t)ret;
            continue;
        }
        if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
            int w = wait_fd(st->fd, ret == MBEDTLS_ERR_SSL_WANT_READ ? POLLIN : POLLOUT,
                            st->deadline_ms);
            if (w <= 0) {
                if (w == 0) {
                    stream_set_timeout_error(st);
                } else {
                    stream_set_error(st, "poll failed: %s", strerror(errno));
                }
                return -1;
            }
            continue;
        }
        if (ret == MBEDTLS_ERR_SSL_TIMEOUT) {
            stream_set_timeout_error(st);
            return -1;
        }
        char mbuf[128];
        mbed_error_string(ret, mbuf, sizeof(mbuf));
        stream_set_error(st, "TLS write failed: %s", mbuf);
        return -1;
    }
    return 0;
}

static int read_exact(struct stream *st, unsigned char *buf, size_t len, char *err, size_t errlen)
{
    size_t off = 0;
    while (off < len) {
        int r = stream_read(st, buf + off, len - off);
        if (r > 0) {
            off += (size_t)r;
        } else if (r == 0) {
            set_err(err, errlen, "connection closed early");
            return -1;
        } else {
            set_err(err, errlen, "%s", st->error);
            return -1;
        }
    }
    return 0;
}

static int read_headers(struct stream *st, char **out, char *err, size_t errlen)
{
    char *buf = dmfm_malloc(MAX_HEADER_BYTES + 1);
    if (buf == NULL) {
        set_err(err, errlen, "out of memory");
        return -1;
    }
    size_t len = 0;
    while (len < MAX_HEADER_BYTES) {
        unsigned char ch;
        int r = stream_read(st, &ch, 1);
        if (r <= 0) {
            if (r == 0) {
                set_err(err, errlen, "connection closed before response headers");
            } else {
                set_err(err, errlen, "%s", st->error);
            }
            DMFM_FREE(buf);
            return -1;
        }
        buf[len++] = (char)ch;
        if (len >= 4 && memcmp(buf + len - 4, "\r\n\r\n", 4) == 0) {
            buf[len] = '\0';
            *out = buf;
            return 0;
        }
        if (len >= 2 && buf[len - 2] == '\n' && buf[len - 1] == '\n') {
            buf[len] = '\0';
            *out = buf;
            return 0;
        }
    }
    set_err(err, errlen, "response headers too large");
    DMFM_FREE(buf);
    return -1;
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

static int body_sink_write(unsigned char **body, size_t *len, size_t *cap,
                           size_t max_body, bool streaming,
                           const struct http_response_policy *policy,
                           const unsigned char *data, size_t n, char *err,
                           size_t errlen)
{
    if (streaming) {
        if (policy == NULL || policy->on_write == NULL) {
            set_err(err, errlen, "streaming sink unavailable");
            return -1;
        }
        if (n == 0) {
            return 0;
        }
        return policy->on_write(policy->ctx, data, n, err, errlen);
    }
    return append_bytes(body, len, cap, data, n, max_body, err, errlen);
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

static int do_request(struct net_ctx *ctx, const struct url *u,
                      enum http_method method, const char *req_content_type,
                      const char *req_body, size_t req_body_len,
                      const struct http_opts *opts,
                      const struct http_response_policy *policy,
                      const char *current_url, struct http_response *resp,
                      char **redirect_out, char *err, size_t errlen)
{
    dmfm_memset(resp, 0, sizeof(*resp));
    if (redirect_out != NULL) {
        *redirect_out = NULL;
    }

    int timeout_ms = opts->timeout_ms > 0 ? opts->timeout_ms : ctx->timeout_ms;
    size_t max_body = opts->max_body > 0 ? opts->max_body : DEFAULT_MAX_BODY;

    int fd = connect_host(u, timeout_ms, err, errlen);
    if (fd < 0) {
        return -1;
    }

    int64_t deadline = now_ms() + timeout_ms;
    struct tls_conn tls;
    dmfm_memset(&tls, 0, sizeof(tls));
    bool use_tls = strcmp(u->scheme, "https") == 0;
    if (use_tls) {
        if (tls_start(ctx, fd, u->host, deadline, timeout_ms, &tls, err, errlen) != 0) {
            close(fd);
            return -1;
        }
    }

    char *header = NULL;
    struct stream st;
    dmfm_memset(&st, 0, sizeof(st));
    st.fd = fd;
    st.tls = use_tls;
    st.ssl = use_tls ? &tls.ssl : NULL;
    st.deadline_ms = deadline;
    st.timeout_ms = timeout_ms;

    char host_header[340];
    format_host_header(u, host_header, sizeof(host_header));
    const char *path = u->path[0] != '\0' ? u->path : "/";

    bool is_post = method == HTTP_METHOD_POST;
    const char *ct = req_content_type;
    if (ct == NULL || ct[0] == '\0') {
        ct = "application/x-www-form-urlencoded";
    }
    char cookie_value[NET_COOKIE_HEADER_MAX];
    char cookie_line[NET_COOKIE_HEADER_MAX + 16];
    size_t cookie_len = net_cookie_build_header(&ctx->cookies, u->host, path, use_tls,
                                                cookie_value, sizeof(cookie_value));
    if (cookie_len > 0) {
        snprintf(cookie_line, sizeof(cookie_line), "Cookie: %s\r\n", cookie_value);
    } else {
        cookie_line[0] = '\0';
    }
    size_t req_cap = strlen(path) + strlen(host_header) + strlen(ct) +
                     strlen(cookie_line) + 256;
    char *request = dmfm_malloc(req_cap);
    if (request == NULL) {
        set_err(err, errlen, "out of memory");
        goto fail;
    }
    int req_len;
    if (is_post) {
        req_len = snprintf(request, req_cap,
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
                           path, host_header, cookie_line, ct, req_body_len);
    } else {
        req_len = snprintf(request, req_cap,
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
        set_err(err, errlen, "request is too long");
        DMFM_FREE(request);
        goto fail;
    }
    if (stream_write_all(&st, (const unsigned char *)request, (size_t)req_len) != 0) {
        set_err(err, errlen, "%s", st.error);
        DMFM_FREE(request);
        goto fail;
    }
    DMFM_FREE(request);
    if (is_post && req_body_len > 0) {
        if (req_body == NULL) {
            set_err(err, errlen, "missing request body");
            goto fail;
        }
        if (stream_write_all(&st, (const unsigned char *)req_body, req_body_len) != 0) {
            set_err(err, errlen, "%s", st.error);
            goto fail;
        }
    }

    if (read_headers(&st, &header, err, errlen) != 0) {
        goto fail;
    }

    /* Status line. */
    char *line_end = strchr(header, '\n');
    if (line_end == NULL) {
        set_err(err, errlen, "malformed HTTP response");
        goto fail;
    }
    char *p = line_end + 1;
    if (line_end > header && line_end[-1] == '\r') {
        line_end[-1] = '\0';
    } else {
        *line_end = '\0';
    }
    if (strncmp(header, "HTTP/", 5) != 0) {
        set_err(err, errlen, "not an HTTP response");
        goto fail;
    }
    char *sp = strchr(header, ' ');
    if (sp == NULL) {
        set_err(err, errlen, "malformed HTTP status line");
        goto fail;
    }
    int status = atoi(sp + 1);
    if (status < 100 || status > 999) {
        set_err(err, errlen, "invalid HTTP status code");
        goto fail;
    }
    resp->status = status;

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
                DMFM_FREE(resp->content_type);
                resp->content_type = dmfm_strdup(value);
            } else if (strcasecmp(name, "content-disposition") == 0) {
                DMFM_FREE(resp->content_disposition);
                resp->content_disposition = dmfm_strdup(value);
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
                net_cookie_jar_store(&ctx->cookies, u->host, path, use_tls, value);
            }
        }
        p = next + 1;
    }
    DMFM_FREE(header);
    header = NULL;

    bool is_redirect = (status == 301 || status == 302 || status == 303 ||
                        status == 307 || status == 308);
    if (is_redirect && location[0] != '\0') {
        if (redirect_out != NULL) {
            *redirect_out = dmfm_strdup(location);
            if (*redirect_out == NULL) {
                set_err(err, errlen, "out of memory");
                goto fail;
            }
        }
        goto done;
    }

    if (content_encoding[0] != '\0' && strcasecmp(content_encoding, "identity") != 0) {
        set_err(err, errlen, "unsupported Content-Encoding: %s", content_encoding);
        goto fail;
    }

    bool streaming = false;
    if (policy != NULL && policy->on_headers != NULL) {
        int mode = policy->on_headers(policy->ctx, current_url, resp, err, errlen);
        if (mode < 0) {
            goto fail;
        }
        streaming = mode != 0;
        if (streaming && policy->on_write == NULL) {
            set_err(err, errlen, "streaming sink unavailable");
            goto fail;
        }
    }

    unsigned char *body = NULL;
    size_t body_len = 0;
    size_t body_cap = 0;

    if (chunked) {
        for (;;) {
            char line[128];
            size_t ll = 0;
            for (;;) {
                unsigned char ch;
                int r = stream_read(&st, &ch, 1);
                if (r <= 0) {
                    set_err(err, errlen, "%s", r == 0 ? "connection closed in chunked body" : st.error);
                    DMFM_FREE(body);
                    goto fail;
                }
                if (ch == '\n') {
                    break;
                }
                if (ch != '\r' && ll + 1 < sizeof(line)) {
                    line[ll++] = (char)ch;
                }
            }
            line[ll] = '\0';
            char *semi = strchr(line, ';');
            if (semi != NULL) {
                *semi = '\0';
            }
            char *endp = NULL;
            unsigned long chunk = strtoul(line, &endp, 16);
            if (endp == line) {
                set_err(err, errlen, "invalid chunk size");
                DMFM_FREE(body);
                goto fail;
            }
            if (chunk == 0) {
                break;
            }
            if (!streaming) {
                if (chunk > max_body - body_len) {
                    set_err(err, errlen, "page too large");
                    DMFM_FREE(body);
                    goto fail;
                }
                if (body_len + chunk + 2 > body_cap) {
                    size_t new_cap = body_cap ? body_cap : 1024;
                    while (new_cap < body_len + chunk + 2) {
                        new_cap *= 2;
                    }
                    if (new_cap > max_body + 2) {
                        new_cap = max_body + 2;
                    }
                    unsigned char *nb = dmfm_realloc(body, new_cap);
                    if (nb == NULL) {
                        set_err(err, errlen, "out of memory");
                        DMFM_FREE(body);
                        goto fail;
                    }
                    body = nb;
                    body_cap = new_cap;
                }
                if (read_exact(&st, body + body_len, chunk, err, errlen) != 0) {
                    DMFM_FREE(body);
                    goto fail;
                }
                body_len += chunk;
            } else {
                size_t remaining = (size_t)chunk;
                while (remaining > 0) {
                    unsigned char tmp[4096];
                    size_t take = remaining < sizeof(tmp) ? remaining : sizeof(tmp);
                    if (read_exact(&st, tmp, take, err, errlen) != 0) {
                        goto fail;
                    }
                    if (body_sink_write(&body, &body_len, &body_cap, max_body,
                                        streaming, policy, tmp, take, err,
                                        errlen) != 0) {
                        goto fail;
                    }
                    remaining -= take;
                }
            }
            unsigned char crlf[2];
            if (read_exact(&st, crlf, 2, err, errlen) != 0) {
                DMFM_FREE(body);
                goto fail;
            }
        }
        if (!streaming) {
            if (body == NULL) {
                body = dmfm_calloc(1, 1);
            } else {
                body[body_len] = '\0';
            }
        }
    } else if (content_length >= 0) {
        if ((unsigned long long)content_length > (unsigned long long)(size_t)-1) {
            set_err(err, errlen, "page too large");
            goto fail;
        }
        if (streaming) {
            size_t remaining = (size_t)content_length;
            while (remaining > 0) {
                unsigned char tmp[4096];
                size_t take = remaining < sizeof(tmp) ? remaining : sizeof(tmp);
                if (read_exact(&st, tmp, take, err, errlen) != 0) {
                    goto fail;
                }
                if (body_sink_write(&body, &body_len, &body_cap, max_body,
                                    streaming, policy, tmp, take, err,
                                    errlen) != 0) {
                    goto fail;
                }
                remaining -= take;
            }
        } else {
            if ((unsigned long long)content_length > max_body) {
                set_err(err, errlen, "page too large (%lld bytes)", content_length);
                goto fail;
            }
            body = dmfm_malloc((size_t)content_length + 1);
            if (body == NULL) {
                set_err(err, errlen, "out of memory");
                goto fail;
            }
            if (content_length > 0 &&
                read_exact(&st, body, (size_t)content_length, err, errlen) != 0) {
                DMFM_FREE(body);
                goto fail;
            }
            body_len = (size_t)content_length;
            body[body_len] = '\0';
        }
    } else {
        for (;;) {
            unsigned char tmp[4096];
            int r = stream_read(&st, tmp, sizeof(tmp));
            if (r > 0) {
                if (body_sink_write(&body, &body_len, &body_cap, max_body,
                                    streaming, policy, tmp, (size_t)r, err,
                                    errlen) != 0) {
                    DMFM_FREE(body);
                    goto fail;
                }
            } else if (r == 0) {
                break;
            } else {
                set_err(err, errlen, "%s", st.error);
                DMFM_FREE(body);
                goto fail;
            }
        }
        if (!streaming) {
            if (body == NULL) {
                body = dmfm_calloc(1, 1);
            } else {
                body[body_len] = '\0';
            }
        }
    }

    resp->body = body;
    resp->body_len = body_len;

done:
    tls_stop(&tls);
    close(fd);
    return 0;

fail:
    if (header != NULL) {
        DMFM_FREE(header);
    }
    tls_stop(&tls);
    close(fd);
    return -1;
}

int http_request_ex(struct net_ctx *ctx, enum http_method method,
                    const char *url, const char *content_type, const char *body,
                    size_t body_len, const struct http_opts *opts,
                    const struct http_response_policy *policy,
                    struct http_response *resp, char *err, size_t errlen)
{
    if (ctx == NULL || url == NULL || resp == NULL) {
        set_err(err, errlen, "invalid request");
        return -1;
    }
    if (method != HTTP_METHOD_GET && method != HTTP_METHOD_POST) {
        set_err(err, errlen, "unsupported HTTP method");
        return -1;
    }
    dmfm_memset(resp, 0, sizeof(*resp));

    const char *req_body = NULL;
    size_t req_body_len = 0;
    const char *req_ct = NULL;
    if (method == HTTP_METHOD_POST) {
        if (body_len > 0 && body == NULL) {
            set_err(err, errlen, "missing request body");
            return -1;
        }
        req_ct = (content_type != NULL && content_type[0] != '\0')
                     ? content_type
                     : "application/x-www-form-urlencoded";
        if (strchr(req_ct, '\r') != NULL || strchr(req_ct, '\n') != NULL) {
            set_err(err, errlen, "invalid Content-Type");
            return -1;
        }
        req_body = body;
        req_body_len = body_len;
    }

    struct http_opts defaults;
    dmfm_memset(&defaults, 0, sizeof(defaults));
    defaults.timeout_ms = ctx->timeout_ms;
    defaults.max_body = DEFAULT_MAX_BODY;
    defaults.insecure = ctx->insecure;
    if (opts == NULL) {
        opts = &defaults;
    }

    char *current = dmfm_strdup(url);
    if (current == NULL) {
        set_err(err, errlen, "out of memory");
        return -1;
    }

    enum http_method req_method = method;
    for (int hop = 0; hop < MAX_REDIRECTS; hop++) {
        struct url u;
        if (url_parse_absolute(current, &u, err, errlen) != 0) {
            DMFM_FREE(current);
            return -1;
        }
        if (!url_is_http(&u)) {
            set_err(err, errlen, "unsupported scheme: %s", u.scheme);
            DMFM_FREE(current);
            return -1;
        }

        struct http_response hop_resp;
        char *location = NULL;
        if (do_request(ctx, &u, req_method, req_ct, req_body, req_body_len, opts,
                       policy, current, &hop_resp, &location, err, errlen) != 0) {
            DMFM_FREE(current);
            http_response_free(&hop_resp);
            return -1;
        }
        if (location != NULL) {
            int redirect_status = hop_resp.status;
            struct url next;
            if (url_resolve(current, location, &next, err, errlen) != 0) {
                DMFM_FREE(location);
                http_response_free(&hop_resp);
                DMFM_FREE(current);
                return -1;
            }
            char next_str[URL_MAX];
            if (url_to_string(&next, next_str, sizeof(next_str)) != 0) {
                set_err(err, errlen, "redirect URL is too long");
                DMFM_FREE(location);
                http_response_free(&hop_resp);
                DMFM_FREE(current);
                return -1;
            }
            DMFM_FREE(location);
            http_response_free(&hop_resp);
            DMFM_FREE(current);
            current = dmfm_strdup(next_str);
            if (current == NULL) {
                set_err(err, errlen, "out of memory");
                return -1;
            }
            if (redirect_status == 303 ||
                ((redirect_status == 301 || redirect_status == 302) &&
                 req_method == HTTP_METHOD_POST)) {
                req_method = HTTP_METHOD_GET;
                req_body = NULL;
                req_body_len = 0;
                req_ct = NULL;
            }
            continue;
        }

        *resp = hop_resp;
        resp->final_url = current;
        bool streamed = resp->body == NULL;
        if (req_method == HTTP_METHOD_POST) {
            if (streamed) {
                log_info("HTTP POST %s -> %d (streamed)", resp->final_url, resp->status);
            } else {
                log_info("HTTP POST %s -> %d (%zu bytes)", resp->final_url,
                         resp->status, resp->body_len);
            }
        } else if (streamed) {
            log_info("HTTP %s -> %d (streamed)", resp->final_url, resp->status);
        } else {
            log_info("HTTP %s -> %d (%zu bytes)", resp->final_url, resp->status,
                     resp->body_len);
        }
        return 0;
    }

    set_err(err, errlen, "too many redirects");
    DMFM_FREE(current);
    return -1;
}

int http_request(struct net_ctx *ctx, enum http_method method, const char *url,
                 const char *content_type, const char *body, size_t body_len,
                 const struct http_opts *opts, struct http_response *resp,
                 char *err, size_t errlen)
{
    return http_request_ex(ctx, method, url, content_type, body, body_len, opts, NULL,
                           resp, err, errlen);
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
    return http_request(ctx, HTTP_METHOD_POST, url, content_type, body, body_len, opts,
                        resp, err, errlen);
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
