#include "platform/dmfm.h"
#include "doc/document.h"
#include "net/cookie.h"
#include "net/http.h"
#include "net/loader.h"

#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static bool starts_with_text(const char *text, const char *prefix)
{
    return text != NULL && prefix != NULL &&
           strncmp(text, prefix, strlen(prefix)) == 0;
}

#define REQ_SEP "\n--REQ--\n"
#define REQ_SEP_LEN 9
#define CAPTURE_CAP 16384

static int g_test_response_delay_ms = 0;

struct local_server {
    pid_t pid;
    int cap_fd;
};

static ssize_t send_all_fd(int fd, const void *data, size_t len)
{
    const char *p = data;
    size_t off = 0;
    while (off < len) {
        ssize_t n = send(fd, p + off, len - off, 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            return -1;
        }
        off += (size_t)n;
    }
    return (ssize_t)off;
}

static ssize_t write_all_fd(int fd, const void *data, size_t len)
{
    const char *p = data;
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, p + off, len - off);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            return -1;
        }
        off += (size_t)n;
    }
    return (ssize_t)off;
}

static int read_http_request(int fd, char *buf, size_t cap, size_t *out_len)
{
    size_t len = 0;
    char *header_end = NULL;
    for (;;) {
        if (len + 1 >= cap) {
            return -1;
        }
        ssize_t n = recv(fd, buf + len, cap - 1 - len, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) {
                continue;
            }
            return -1;
        }
        len += (size_t)n;
        buf[len] = '\0';
        header_end = strstr(buf, "\r\n\r\n");
        if (header_end != NULL) {
            break;
        }
    }
    size_t header_len = (size_t)(header_end - buf) + 4;
    size_t content_length = 0;
    char *p = buf;
    while (p < header_end) {
        char *nl = strstr(p, "\r\n");
        if (nl == NULL || nl > header_end) {
            break;
        }
        if (nl == p) {
            break;
        }
        if ((size_t)(nl - p) > 15 && strncasecmp(p, "Content-Length:", 15) == 0) {
            const char *v = p + 15;
            while (v < nl && (*v == ' ' || *v == '\t')) {
                v++;
            }
            content_length = (size_t)strtoul(v, NULL, 10);
        }
        p = nl + 2;
    }
    size_t total = header_len + content_length;
    if (total > cap - 1) {
        return -1;
    }
    while (len < total) {
        ssize_t n = recv(fd, buf + len, total - len, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) {
                continue;
            }
            return -1;
        }
        len += (size_t)n;
    }
    buf[len] = '\0';
    *out_len = len;
    return 0;
}

static int run_local_server(int ready_fd, int cap_fd, const char *const *responses,
                            int nresponses)
{
    alarm(10);
    signal(SIGPIPE, SIG_IGN);
    int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        return 1;
    }
    struct sockaddr_in addr;
    dmfm_memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(listen_fd);
        return 1;
    }
    socklen_t alen = sizeof(addr);
    if (getsockname(listen_fd, (struct sockaddr *)&addr, &alen) != 0) {
        close(listen_fd);
        return 1;
    }
    if (listen(listen_fd, 4) != 0) {
        close(listen_fd);
        return 1;
    }
    int port = (int)ntohs(addr.sin_port);
    if (write_all_fd(ready_fd, &port, sizeof(port)) != (ssize_t)sizeof(port)) {
        close(listen_fd);
        return 1;
    }
    close(ready_fd);
    for (int i = 0; i < nresponses; i++) {
        int conn = accept(listen_fd, NULL, NULL);
        if (conn < 0) {
            if (errno == EINTR) {
                i--;
                continue;
            }
            close(listen_fd);
            return 1;
        }
        char req[CAPTURE_CAP];
        size_t req_len = 0;
        if (read_http_request(conn, req, sizeof(req), &req_len) != 0) {
            close(conn);
            close(listen_fd);
            return 1;
        }
        if (write_all_fd(cap_fd, req, req_len) != (ssize_t)req_len ||
            write_all_fd(cap_fd, REQ_SEP, REQ_SEP_LEN) != (ssize_t)REQ_SEP_LEN) {
            close(conn);
            close(listen_fd);
            return 1;
        }
        if (g_test_response_delay_ms > 0) {
            usleep((useconds_t)g_test_response_delay_ms * 1000u);
        }
        const char *reply = responses[i] != NULL ? responses[i] : "";
        size_t reply_len = strlen(reply);
        if (send_all_fd(conn, reply, reply_len) != (ssize_t)reply_len) {
            close(conn);
            close(listen_fd);
            return 1;
        }
        close(conn);
    }
    close(cap_fd);
    close(listen_fd);
    return 0;
}

static bool start_local_server(struct local_server *srv, const char *const *responses,
                               int nresponses, int *port_out)
{
    int ready[2];
    int cap[2];
    if (pipe(ready) != 0 || pipe(cap) != 0) {
        return false;
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(ready[0]);
        close(ready[1]);
        close(cap[0]);
        close(cap[1]);
        return false;
    }
    if (pid == 0) {
        close(ready[0]);
        close(cap[0]);
        int rc = run_local_server(ready[1], cap[1], responses, nresponses);
        _exit(rc);
    }
    close(ready[1]);
    close(cap[1]);
    int port = 0;
    ssize_t got = read(ready[0], &port, sizeof(port));
    close(ready[0]);
    if (got != (ssize_t)sizeof(port)) {
        close(cap[0]);
        kill(pid, SIGKILL);
        waitpid(pid, NULL, 0);
        return false;
    }
    srv->pid = pid;
    srv->cap_fd = cap[0];
    *port_out = port;
    return true;
}

static void stop_local_server(struct local_server *srv)
{
    kill(srv->pid, SIGKILL);
    waitpid(srv->pid, NULL, 0);
    if (srv->cap_fd >= 0) {
        close(srv->cap_fd);
        srv->cap_fd = -1;
    }
}

static size_t finish_local_server(struct local_server *srv, char *log, size_t cap)
{
    size_t total = 0;
    log[0] = '\0';
    for (;;) {
        if (total + 1 >= cap) {
            break;
        }
        ssize_t n = read(srv->cap_fd, log + total, cap - 1 - total);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (n == 0) {
            break;
        }
        total += (size_t)n;
    }
    log[total] = '\0';
    close(srv->cap_fd);
    srv->cap_fd = -1;
    int status = 0;
    waitpid(srv->pid, &status, 0);
    assert(WIFEXITED(status));
    assert(WEXITSTATUS(status) == 0);
    return total;
}

#define REQUEST_COPY_CAP 4096


static bool copy_request(const char *log, int index, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return false;
    }
    out[0] = '\0';
    const char *p = log;
    for (int i = 0; i <= index; i++) {
        if (p == NULL) {
            return false;
        }
        if (i == index) {
            const char *sep = strstr(p, REQ_SEP);
            size_t len = sep != NULL ? (size_t)(sep - p) : strlen(p);
            if (len >= cap) {
                len = cap - 1;
            }
            dmfm_memcpy(out, p, len);
            out[len] = '\0';
            return true;
        }
        const char *sep = strstr(p, REQ_SEP);
        if (sep == NULL) {
            return false;
        }
        p = sep + REQ_SEP_LEN;
    }
    return false;
}

static struct net_ctx *test_net(void)
{
    const char *ca = NULL;
    if (access("app/res/cacert.pem", R_OK) == 0) {
        ca = "app/res/cacert.pem";
    } else if (access("res/cacert.pem", R_OK) == 0) {
        ca = "res/cacert.pem";
    }
    struct net_ctx *net = net_init(ca, 5000, false);
    assert(net != NULL);
    return net;
}

static void test_post_request(void)
{
    const char *responses[] = {
        "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 2\r\n"
        "Connection: close\r\n\r\nok",
    };
    struct local_server srv;
    int port = 0;
    assert(start_local_server(&srv, responses, 1, &port));
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/submit?old=1", port);
    const char *body = "q=hello+world&x=%26";
    size_t body_len = strlen(body);
    struct net_ctx *net = test_net();
    struct http_opts opts;
    dmfm_memset(&opts, 0, sizeof(opts));
    opts.timeout_ms = 5000;
    opts.max_body = 1024;
    struct http_response resp;
    char err[200];
    err[0] = '\0';
    int rc = http_post(net, url, NULL, body, body_len, &opts, &resp, err, sizeof(err));
    if (rc != 0) {
        fprintf(stderr, "http_post failed: %s\n", err);
        stop_local_server(&srv);
    }
    assert(rc == 0);
    assert(resp.status == 200);
    assert(resp.final_url != NULL && strcmp(resp.final_url, url) == 0);
    assert(resp.content_type != NULL && strcmp(resp.content_type, "text/plain") == 0);
    assert(resp.body_len == 2 && memcmp(resp.body, "ok", 2) == 0);
    http_response_free(&resp);

    char log[CAPTURE_CAP];
    finish_local_server(&srv, log, sizeof(log));
    assert(starts_with_text(log, "POST /submit?old=1 HTTP/1.1\r\n"));
    assert(strstr(log, "Content-Type: application/x-www-form-urlencoded\r\n") != NULL);
    char len_header[64];
    snprintf(len_header, sizeof(len_header), "Content-Length: %zu\r\n", body_len);
    assert(strstr(log, len_header) != NULL);
    char body_tail[128];
    snprintf(body_tail, sizeof(body_tail), "\r\n\r\n%s" REQ_SEP, body);
    assert(strstr(log, body_tail) != NULL);
    net_free(net);
}

static void test_post_empty_body_and_get(void)
{
    const char *responses[] = {
        "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 2\r\n"
        "Connection: close\r\n\r\nok",
        "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 5\r\n"
        "Connection: close\r\n\r\nhello",
    };
    struct local_server srv;
    int port = 0;
    assert(start_local_server(&srv, responses, 2, &port));
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/empty", port);
    struct net_ctx *net = test_net();
    struct http_opts opts;
    dmfm_memset(&opts, 0, sizeof(opts));
    opts.timeout_ms = 5000;
    struct http_response resp;
    char err[200];
    err[0] = '\0';
    int rc = http_post(net, url, NULL, NULL, 0, &opts, &resp, err, sizeof(err));
    assert(rc == 0);
    assert(resp.status == 200 && resp.body_len == 2);
    http_response_free(&resp);

    char get_url[128];
    snprintf(get_url, sizeof(get_url), "http://127.0.0.1:%d/get?a=b", port);
    rc = http_get(net, get_url, &opts, &resp, err, sizeof(err));
    assert(rc == 0);
    assert(resp.status == 200 && resp.body_len == 5 &&
           memcmp(resp.body, "hello", 5) == 0);
    assert(resp.final_url != NULL && strcmp(resp.final_url, get_url) == 0);
    http_response_free(&resp);

    char log[CAPTURE_CAP];
    finish_local_server(&srv, log, sizeof(log));
    assert(starts_with_text(log, "POST /empty HTTP/1.1\r\n"));
    const char *sep = strstr(log, REQ_SEP);
    assert(sep != NULL);
    const char *first_end = sep;
    (void)first_end;
    size_t first_len = (size_t)(sep - log);
    char first[CAPTURE_CAP];
    dmfm_memcpy(first, log, first_len);
    first[first_len] = '\0';
    assert(strstr(first, "Content-Type: application/x-www-form-urlencoded\r\n") != NULL);
    assert(strstr(first, "Content-Length: 0\r\n") != NULL);
    assert(strstr(first, "\r\n\r\n") != NULL);
    const char *first_body = strstr(first, "\r\n\r\n") + 4;
    assert(*first_body == '\0');

    const char *second = sep + REQ_SEP_LEN;
    assert(starts_with_text(second, "GET /get?a=b HTTP/1.1\r\n"));
    assert(strstr(second, "Content-Length:") == NULL);
    assert(strstr(second, "Content-Type:") == NULL);
    net_free(net);
}

static void test_redirects(void)
{
    struct redirect_case {
        const char *reply;
        bool preserve_post;
    };
    const struct redirect_case cases[] = {
        { "HTTP/1.1 302 Found\r\nLocation: /next\r\nContent-Length: 0\r\n"
          "Connection: close\r\n\r\n", false },
        { "HTTP/1.1 303 See Other\r\nLocation: /next\r\nContent-Length: 0\r\n"
          "Connection: close\r\n\r\n", false },
        { "HTTP/1.1 307 Temporary Redirect\r\nLocation: /next\r\nContent-Length: 0\r\n"
          "Connection: close\r\n\r\n", true },
        { "HTTP/1.1 308 Permanent Redirect\r\nLocation: /next\r\nContent-Length: 0\r\n"
          "Connection: close\r\n\r\n", true },
    };
    struct net_ctx *net = test_net();
    struct http_opts opts;
    dmfm_memset(&opts, 0, sizeof(opts));
    opts.timeout_ms = 5000;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const char *responses[2] = {
            cases[i].reply,
            "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 2\r\n"
            "Connection: close\r\n\r\nok",
        };
        struct local_server srv;
        int port = 0;
        assert(start_local_server(&srv, responses, 2, &port));
        char url[128];
        snprintf(url, sizeof(url), "http://127.0.0.1:%d/start", port);
        struct http_response resp;
        char err[200];
        err[0] = '\0';
        int rc = http_post(net, url, NULL, "a=1", 3, &opts, &resp, err, sizeof(err));
        if (rc != 0) {
            fprintf(stderr, "redirect %zu failed: %s\n", i, err);
            stop_local_server(&srv);
        }
        assert(rc == 0);
        assert(resp.status == 200);
        assert(resp.final_url != NULL && strstr(resp.final_url, "/next") != NULL);
        assert(resp.body_len == 2 && memcmp(resp.body, "ok", 2) == 0);
        http_response_free(&resp);

        char log[CAPTURE_CAP];
        finish_local_server(&srv, log, sizeof(log));
        assert(starts_with_text(log, "POST /start HTTP/1.1\r\n"));
        const char *sep = strstr(log, REQ_SEP);
        assert(sep != NULL);
        const char *second = sep + REQ_SEP_LEN;
        if (cases[i].preserve_post) {
            assert(starts_with_text(second, "POST /next HTTP/1.1\r\n"));
            assert(strstr(second, "Content-Type: application/x-www-form-urlencoded\r\n") != NULL);
            assert(strstr(second, "Content-Length: 3\r\n") != NULL);
            assert(strstr(second, "\r\n\r\na=1") != NULL);
        } else {
            assert(starts_with_text(second, "GET /next HTTP/1.1\r\n"));
            assert(strstr(second, "Content-Type:") == NULL);
            assert(strstr(second, "Content-Length:") == NULL);
            assert(strstr(second, "\r\n\r\n") != NULL);
        }
    }
    net_free(net);
}

static bool block_list_contains(const struct block_list *list, const char *needle)
{
    if (list == NULL) {
        return false;
    }
    for (int i = 0; i < list->nblocks; i++) {
        const struct block *b = &list->blocks[i];
        for (int r = 0; r < b->nruns; r++) {
            if (b->runs[r].text != NULL && strstr(b->runs[r].text, needle) != NULL) {
                return true;
            }
        }
        if (block_list_contains(&b->children, needle)) {
            return true;
        }
    }
    return false;
}

static void test_loader_post(void)
{
    const char *html_body = "<html><body><h1>Posted</h1></body></html>";
    char reply[512];
    snprintf(reply, sizeof(reply),
             "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: %zu\r\n"
             "Connection: close\r\n\r\n%s",
             strlen(html_body), html_body);
    const char *responses[] = { reply };
    struct local_server srv;
    int port = 0;
    assert(start_local_server(&srv, responses, 1, &port));
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/form?x=1", port);
    struct net_ctx *net = test_net();
    struct load_request req;
    dmfm_memset(&req, 0, sizeof(req));
    req.method = HTTP_METHOD_POST;
    req.content_type = "application/x-www-form-urlencoded";
    req.body = "name=Navi+Net&go=Send";
    req.body_len = strlen(req.body);
    char err[200];
    err[0] = '\0';
    struct document *doc =
        load_request_document(net, url, &req, false, err, sizeof(err));
    if (doc == NULL) {
        fprintf(stderr, "load_request_document failed: %s\n", err);
        stop_local_server(&srv);
    }
    assert(doc != NULL);
    assert(doc->url != NULL && strcmp(doc->url, url) == 0);
    assert(block_list_contains(&doc->body, "Posted"));
    doc_free(doc);

    char log[CAPTURE_CAP];
    finish_local_server(&srv, log, sizeof(log));
    assert(starts_with_text(log, "POST /form?x=1 HTTP/1.1\r\n"));
    assert(strstr(log, "\r\n\r\nname=Navi+Net&go=Send" REQ_SEP) != NULL);
    net_free(net);
}


static void test_cookie_redirect_and_paths(void)
{
    const char *responses[] = {
        "HTTP/1.1 302 Found\r\nLocation: /app/result.php\r\n"
        "Set-Cookie: PHPSESSID=abc123; path=/\r\n"
        "Content-Length: 0\r\nConnection: close\r\n\r\n",
        "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n"
        "Set-Cookie: flavor=vanilla; Path=/app\r\n"
        "Content-Length: 6\r\nConnection: close\r\n\r\nresult",
        "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n"
        "Content-Length: 4\r\nConnection: close\r\n\r\nsame",
        "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n"
        "Content-Length: 5\r\nConnection: close\r\n\r\nother",
    };
    struct local_server srv;
    int port = 0;
    assert(start_local_server(&srv, responses, 4, &port));
    struct net_ctx *net = test_net();
    struct http_opts opts;
    dmfm_memset(&opts, 0, sizeof(opts));
    opts.timeout_ms = 5000;
    char url[160];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/app/generate.php", port);
    struct http_response resp;
    char err[200];
    err[0] = '\0';
    int rc = http_post(net, url, NULL, "x=1", 3, &opts, &resp, err, sizeof(err));
    if (rc != 0) {
        fprintf(stderr, "cookie redirect request failed: %s\n", err);
        stop_local_server(&srv);
    }
    assert(rc == 0);
    assert(resp.status == 200 && resp.body_len == 6 &&
           memcmp(resp.body, "result", 6) == 0);
    assert(resp.final_url != NULL && strstr(resp.final_url, "/app/result.php") != NULL);
    http_response_free(&resp);

    snprintf(url, sizeof(url), "http://127.0.0.1:%d/app/other", port);
    rc = http_get(net, url, &opts, &resp, err, sizeof(err));
    assert(rc == 0 && resp.body_len == 4 && memcmp(resp.body, "same", 4) == 0);
    http_response_free(&resp);

    snprintf(url, sizeof(url), "http://127.0.0.1:%d/other", port);
    rc = http_get(net, url, &opts, &resp, err, sizeof(err));
    assert(rc == 0 && resp.body_len == 5 && memcmp(resp.body, "other", 5) == 0);
    http_response_free(&resp);

    char log[CAPTURE_CAP];
    finish_local_server(&srv, log, sizeof(log));
    char r0[REQUEST_COPY_CAP], r1[REQUEST_COPY_CAP];
    char r2[REQUEST_COPY_CAP], r3[REQUEST_COPY_CAP];
    assert(copy_request(log, 0, r0, sizeof(r0)));
    assert(copy_request(log, 1, r1, sizeof(r1)));
    assert(copy_request(log, 2, r2, sizeof(r2)));
    assert(copy_request(log, 3, r3, sizeof(r3)));
    assert(starts_with_text(r0, "POST /app/generate.php HTTP/1.1\r\n"));
    assert(strstr(r0, "\r\nCookie:") == NULL);
    assert(starts_with_text(r1, "GET /app/result.php HTTP/1.1\r\n"));
    assert(strstr(r1, "\r\nCookie: PHPSESSID=abc123\r\n") != NULL);
    assert(strstr(r1, "flavor=") == NULL);
    assert(starts_with_text(r2, "GET /app/other HTTP/1.1\r\n"));
    assert(strstr(r2, "\r\nCookie: PHPSESSID=abc123; flavor=vanilla\r\n") != NULL);
    assert(starts_with_text(r3, "GET /other HTTP/1.1\r\n"));
    assert(strstr(r3, "\r\nCookie: PHPSESSID=abc123\r\n") != NULL);
    assert(strstr(r3, "flavor=") == NULL);
    net_free(net);
}

static void test_cookie_attributes(void)
{
    char long_value[380];
    dmfm_memset(long_value, 'x', 300);
    long_value[300] = '\0';
    char reply1[512];
    snprintf(reply1, sizeof(reply1),
             "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n"
             "Set-Cookie: sec=1; Path=/; Secure\r\n"
             "Set-Cookie: tok=old; Path=/\r\n"
             "Content-Length: 1\r\nConnection: close\r\n\r\na");
    char reply2[1024];
    snprintf(reply2, sizeof(reply2),
             "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n"
             "Set-Cookie: tok=new; Path=/\r\n"
             "Set-Cookie: bad name=x; Path=/\r\n"
             "Set-Cookie: toolong=%s; Path=/\r\n"
             "Content-Length: 1\r\nConnection: close\r\n\r\nb",
             long_value);
    const char *responses[] = {
        reply1,
        reply2,
        "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 1\r\n"
        "Connection: close\r\n\r\nc",
        "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n"
        "Set-Cookie: tok=gone; Max-Age=0; Path=/\r\n"
        "Content-Length: 1\r\nConnection: close\r\n\r\nd",
        "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 1\r\n"
        "Connection: close\r\n\r\ne",
    };
    struct local_server srv;
    int port = 0;
    assert(start_local_server(&srv, responses, 5, &port));
    struct net_ctx *net = test_net();
    struct http_opts opts;
    dmfm_memset(&opts, 0, sizeof(opts));
    opts.timeout_ms = 5000;
    struct http_response resp;
    char err[200];
    char url[160];
    for (int i = 0; i < 5; i++) {
        snprintf(url, sizeof(url), "http://127.0.0.1:%d/c%d", port, i);
        err[0] = '\0';
        int rc = http_get(net, url, &opts, &resp, err, sizeof(err));
        assert(rc == 0);
        http_response_free(&resp);
    }
    char log[CAPTURE_CAP];
    finish_local_server(&srv, log, sizeof(log));
    char r0[REQUEST_COPY_CAP], r1[REQUEST_COPY_CAP];
    char r2[REQUEST_COPY_CAP], r4[REQUEST_COPY_CAP];
    assert(copy_request(log, 0, r0, sizeof(r0)));
    assert(copy_request(log, 1, r1, sizeof(r1)));
    assert(copy_request(log, 2, r2, sizeof(r2)));
    assert(copy_request(log, 4, r4, sizeof(r4)));
    assert(strstr(r0, "\r\nCookie:") == NULL);
    assert(strstr(r1, "\r\nCookie: tok=old\r\n") != NULL);
    assert(strstr(r1, "sec=1") == NULL);
    assert(strstr(r2, "\r\nCookie: tok=new\r\n") != NULL);
    assert(strstr(r2, "sec=1") == NULL);
    assert(strstr(r2, "bad") == NULL);
    assert(strstr(r2, "toolong") == NULL);
    assert(strstr(r4, "\r\nCookie:") == NULL);
    net_free(net);
}

static void test_cookie_bounds(void)
{
    char set_reply[2048];
    size_t used = 0;
    used += (size_t)snprintf(set_reply + used, sizeof(set_reply) - used,
                             "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n");
    for (int i = 0; i < NET_COOKIE_MAX + 4; i++) {
        used += (size_t)snprintf(set_reply + used, sizeof(set_reply) - used,
                                 "Set-Cookie: c%d=v%d; Path=/\r\n", i, i);
    }
    snprintf(set_reply + used, sizeof(set_reply) - used,
             "Content-Length: 1\r\nConnection: close\r\n\r\na");
    const char *responses[] = {
        set_reply,
        "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 1\r\n"
        "Connection: close\r\n\r\nb",
    };
    struct local_server srv;
    int port = 0;
    assert(start_local_server(&srv, responses, 2, &port));
    struct net_ctx *net = test_net();
    struct http_opts opts;
    dmfm_memset(&opts, 0, sizeof(opts));
    opts.timeout_ms = 5000;
    struct http_response resp;
    char err[200];
    char url[160];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/set", port);
    assert(http_get(net, url, &opts, &resp, err, sizeof(err)) == 0);
    http_response_free(&resp);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/check", port);
    assert(http_get(net, url, &opts, &resp, err, sizeof(err)) == 0);
    http_response_free(&resp);
    char log[CAPTURE_CAP];
    finish_local_server(&srv, log, sizeof(log));
    char r1[REQUEST_COPY_CAP];
    assert(copy_request(log, 1, r1, sizeof(r1)));
    assert(strstr(r1, "\r\nCookie:") != NULL);
    assert(strstr(r1, "c0=v0") != NULL);
    assert(strstr(r1, "c15=v15") != NULL);
    assert(strstr(r1, "c16=") == NULL);
    net_free(net);
}


static void setup_download_dir(char *out, size_t cap, const char *suffix)
{
    const char *base = getenv("NAVINET_TEST_DOWNLOAD_DIR");
    if (base == NULL || base[0] == '\0') {
        base = "build/host/dli1-downloads";
    }
    static int seq = 0;
    snprintf(out, cap, "%s/%s-%ld-%d", base, suffix, (long)getpid(), seq++);
    assert(setenv("NAVINET_DOWNLOAD_DIR", out, 1) == 0);
}

static bool file_exists(const char *path)
{
    return access(path, F_OK) == 0;
}

static bool read_file_bytes(const char *path, unsigned char *buf, size_t cap,
                            size_t *out_len)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return false;
    }
    size_t n = fread(buf, 1, cap, f);
    int extra = fgetc(f);
    fclose(f);
    if (extra != EOF) {
        return false;
    }
    if (out_len != NULL) {
        *out_len = n;
    }
    return true;
}

static bool file_contains(const char *path, const char *needle)
{
    unsigned char buf[8192];
    size_t len = 0;
    if (!read_file_bytes(path, buf, sizeof(buf) - 1, &len)) {
        return false;
    }
    buf[len] = '\0';
    return strstr((char *)buf, needle) != NULL;
}

static void test_download_filename_picker(void)
{
    char name[DOWNLOAD_NAME_MAX];
    assert(download_pick_filename("http://example.com/a/files/Photo.JPG?x=1",
                                  "image/jpeg", NULL, name, sizeof(name)) == 0);
    assert(strcmp(name, "Photo.JPG") == 0);
    assert(download_pick_filename("http://example.com/", "image/png", NULL, name,
                                  sizeof(name)) == 0);
    assert(strcmp(name, "download.png") == 0);
    assert(download_pick_filename("http://example.com/files/..%2F..%2Fevil%20name.png",
                                  "image/png", NULL, name, sizeof(name)) == 0);
    assert(strcmp(name, "evil name.png") == 0);
    assert(download_pick_filename("http://example.com/a", "application/pdf",
                                  "attachment; filename=\"my report.pdf\"", name,
                                  sizeof(name)) == 0);
    assert(strcmp(name, "my report.pdf") == 0);
    assert(download_pick_filename("http://example.com/a", "text/plain",
                                  "attachment; filename=bad:name?.txt", name,
                                  sizeof(name)) == 0);
    assert(strcmp(name, "bad_name_.txt") == 0);
    char long_url[512];
    snprintf(long_url, sizeof(long_url), "http://example.com/%0300d.png", 0);
    assert(download_pick_filename(long_url, "image/png", NULL, name, sizeof(name)) == 0);
    assert(strlen(name) > 0 && strlen(name) < DOWNLOAD_NAME_MAX);
    assert(strstr(name, "/") == NULL && strstr(name, "..") == NULL);
}

static void test_download_automatic(void)
{
    char dir[DOWNLOAD_PATH_MAX];
    setup_download_dir(dir, sizeof(dir), "auto");
    const char *responses[] = {
        "HTTP/1.1 200 OK\r\nContent-Type: application/zip\r\nContent-Length: 4\r\n"
        "Connection: close\r\n\r\nZIP!",
        "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 5\r\n"
        "Connection: close\r\n\r\nhello",
        "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nConnection: close\r\n\r\n"
        "<html><body><h1>Page</h1></body></html>",
        "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n"
        "Content-Disposition: attachment; filename=\"saved.html\"\r\n"
        "Connection: close\r\n\r\n<html><body>Attached</body></html>",
        "HTTP/1.1 404 Not Found\r\nContent-Type: text/html\r\nConnection: close\r\n\r\n"
        "<html><body>No</body></html>",
        "HTTP/1.1 302 Found\r\nLocation: /final.pdf\r\n"
        "Set-Cookie: dltest=1; path=/\r\nContent-Length: 0\r\nConnection: close\r\n\r\n",
        "HTTP/1.1 200 OK\r\nContent-Type: application/pdf\r\nContent-Length: 3\r\n"
        "Connection: close\r\n\r\nPDF",
    };
    struct local_server srv;
    int port = 0;
    assert(start_local_server(&srv, responses, 7, &port));
    struct net_ctx *net = test_net();
    char url[160];
    char err[200];
    char path[DOWNLOAD_PATH_MAX + 64];
    unsigned char buf[64];
    size_t len = 0;

    snprintf(url, sizeof(url), "http://127.0.0.1:%d/pics/archive.zip?x=1", port);
    struct document *doc = load_request_document(net, url, NULL, false, err, sizeof(err));
    assert(doc != NULL && block_list_contains(&doc->body, "Download complete"));
    assert(doc->url != NULL && strcmp(doc->url, url) == 0);
    snprintf(path, sizeof(path), "%s/archive.zip", dir);
    assert(read_file_bytes(path, buf, sizeof(buf), &len));
    assert(len == 4 && memcmp(buf, "ZIP!", 4) == 0);
    doc_free(doc);

    snprintf(url, sizeof(url), "http://127.0.0.1:%d/note.txt", port);
    doc = load_request_document(net, url, NULL, false, err, sizeof(err));
    assert(doc != NULL && block_list_contains(&doc->body, "hello"));
    assert(!block_list_contains(&doc->body, "Download complete"));
    snprintf(path, sizeof(path), "%s/note.txt", dir);
    assert(!file_exists(path));
    doc_free(doc);

    snprintf(url, sizeof(url), "http://127.0.0.1:%d/page.html", port);
    doc = load_request_document(net, url, NULL, false, err, sizeof(err));
    assert(doc != NULL && block_list_contains(&doc->body, "Page"));
    snprintf(path, sizeof(path), "%s/page.html", dir);
    assert(!file_exists(path));
    doc_free(doc);

    snprintf(url, sizeof(url), "http://127.0.0.1:%d/attach", port);
    doc = load_request_document(net, url, NULL, false, err, sizeof(err));
    assert(doc != NULL && block_list_contains(&doc->body, "Download complete"));
    snprintf(path, sizeof(path), "%s/saved.html", dir);
    assert(file_contains(path, "Attached"));
    doc_free(doc);

    snprintf(url, sizeof(url), "http://127.0.0.1:%d/notfound.pdf", port);
    doc = load_request_document(net, url, NULL, false, err, sizeof(err));
    assert(doc != NULL && !block_list_contains(&doc->body, "Download complete"));
    snprintf(path, sizeof(path), "%s/notfound.pdf", dir);
    assert(!file_exists(path));
    doc_free(doc);

    snprintf(url, sizeof(url), "http://127.0.0.1:%d/start-redirect", port);
    doc = load_request_document(net, url, NULL, false, err, sizeof(err));
    assert(doc != NULL && block_list_contains(&doc->body, "Download complete"));
    assert(doc->url != NULL && strstr(doc->url, "/final.pdf") != NULL);
    snprintf(path, sizeof(path), "%s/final.pdf", dir);
    assert(file_contains(path, "PDF"));
    doc_free(doc);

    char log[CAPTURE_CAP];
    finish_local_server(&srv, log, sizeof(log));
    char r5[REQUEST_COPY_CAP], r6[REQUEST_COPY_CAP];
    assert(copy_request(log, 5, r5, sizeof(r5)));
    assert(copy_request(log, 6, r6, sizeof(r6)));
    assert(starts_with_text(r5, "GET /start-redirect HTTP/1.1\r\n"));
    assert(starts_with_text(r6, "GET /final.pdf HTTP/1.1\r\n"));
    assert(strstr(r6, "\r\nCookie: dltest=1\r\n") != NULL);
    net_free(net);
}

static void test_download_chunked_collision_and_errors(void)
{
    char dir[DOWNLOAD_PATH_MAX];
    setup_download_dir(dir, sizeof(dir), "chunk");
    const char *responses[] = {
        "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\n"
        "Transfer-Encoding: chunked\r\nConnection: close\r\n\r\n"
        "4\r\nABCD\r\n2\r\nEF\r\n0\r\n\r\n",
        "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: 3\r\n"
        "Connection: close\r\n\r\nXYZ",
        "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: 10\r\n"
        "Connection: close\r\n\r\n1234",
    };
    struct local_server srv;
    int port = 0;
    assert(start_local_server(&srv, responses, 3, &port));
    struct net_ctx *net = test_net();
    char url[160];
    char err[200];
    err[0] = '\0';
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/dup.bin", port);
    struct document *doc = load_request_document(net, url, NULL, false, err, sizeof(err));
    assert(doc != NULL && block_list_contains(&doc->body, "Download complete"));
    doc_free(doc);
    doc = load_request_document(net, url, NULL, false, err, sizeof(err));
    assert(doc != NULL && block_list_contains(&doc->body, "Download complete"));
    doc_free(doc);
    char path[DOWNLOAD_PATH_MAX + 64];
    snprintf(path, sizeof(path), "%s/dup.bin", dir);
    assert(file_contains(path, "ABCDEF"));
    snprintf(path, sizeof(path), "%s/dup-1.bin", dir);
    assert(file_contains(path, "XYZ"));

    snprintf(url, sizeof(url), "http://127.0.0.1:%d/bad.bin", port);
    err[0] = '\0';
    doc = load_request_document(net, url, NULL, false, err, sizeof(err));
    assert(doc == NULL);
    assert(strstr(err, "closed") != NULL);
    snprintf(path, sizeof(path), "%s/bad.bin", dir);
    assert(!file_exists(path));
    snprintf(path, sizeof(path), "%s/bad.bin.part", dir);
    assert(!file_exists(path));
    char log[CAPTURE_CAP];
    finish_local_server(&srv, log, sizeof(log));
    net_free(net);
}

static void test_download_large_stream(void)
{
    char dir[DOWNLOAD_PATH_MAX];
    setup_download_dir(dir, sizeof(dir), "large");
    const size_t payload = 2500u * 1024u;
    char *reply = malloc(payload + 256);
    assert(reply != NULL);
    int hdr = snprintf(reply, 256,
                       "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\n"
                       "Content-Length: %zu\r\nConnection: close\r\n\r\n",
                       payload);
    assert(hdr > 0);
    dmfm_memset(reply + hdr, 'Q', payload);
    reply[hdr + payload] = '\0';
    const char *responses[] = { reply };
    struct local_server srv;
    int port = 0;
    assert(start_local_server(&srv, responses, 1, &port));
    struct net_ctx *net = test_net();
    char url[160];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/big.bin", port);
    char err[200];
    err[0] = '\0';
    struct document *doc = load_request_document(net, url, NULL, false, err, sizeof(err));
    assert(doc != NULL && block_list_contains(&doc->body, "Download complete"));
    doc_free(doc);
    char path[DOWNLOAD_PATH_MAX + 64];
    snprintf(path, sizeof(path), "%s/big.bin", dir);
    FILE *f = fopen(path, "rb");
    assert(f != NULL);
    assert(fseek(f, 0, SEEK_END) == 0);
    long size = ftell(f);
    assert(size == (long)payload);
    assert(fseek(f, 0, SEEK_SET) == 0);
    int first = fgetc(f);
    assert(first == 'Q');
    fclose(f);
    char log[CAPTURE_CAP];
    finish_local_server(&srv, log, sizeof(log));
    free(reply);
    net_free(net);
}

static void test_download_manual_force(void)
{
    char dir[DOWNLOAD_PATH_MAX];
    setup_download_dir(dir, sizeof(dir), "manual");
    const char *responses[] = {
        "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nConnection: close\r\n\r\n"
        "<html><body>Manual</body></html>",
        "HTTP/1.1 404 Not Found\r\nContent-Type: text/plain\r\nContent-Length: 2\r\n"
        "Connection: close\r\n\r\nno",
    };
    struct local_server srv;
    int port = 0;
    assert(start_local_server(&srv, responses, 2, &port));
    struct net_ctx *net = test_net();
    char url[160];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/manual", port);
    struct download_result result;
    char err[200];
    err[0] = '\0';
    int rc = download_url_request(net, url, &result, err, sizeof(err));
    if (rc != 0) {
        fprintf(stderr, "manual download failed: %s\n", err);
        stop_local_server(&srv);
    }
    assert(rc == 0);
    assert(strcmp(result.filename, "manual.html") == 0);
    assert(file_contains(result.saved_path, "Manual"));
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/missing.txt", port);
    err[0] = '\0';
    rc = download_url_request(net, url, &result, err, sizeof(err));
    assert(rc != 0 && strstr(err, "HTTP 404") != NULL);
    char path[DOWNLOAD_PATH_MAX + 64];
    snprintf(path, sizeof(path), "%s/missing.txt", dir);
    assert(!file_exists(path));
    char log[CAPTURE_CAP];
    finish_local_server(&srv, log, sizeof(log));
    net_free(net);
}

static void test_timeout_error(void)
{
    const char *responses[] = {
        "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 2\r\n"
        "Connection: close\r\n\r\nok",
    };
    struct net_ctx *net = test_net();
    struct http_response resp;
    char err[200];
    char url[128];
    struct http_opts opts;

    struct local_server srv;
    int port = 0;
    g_test_response_delay_ms = 400;
    assert(start_local_server(&srv, responses, 1, &port));
    g_test_response_delay_ms = 0;
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/slow", port);
    dmfm_memset(&opts, 0, sizeof(opts));
    opts.timeout_ms = 100;
    err[0] = '\0';
    int rc = http_get(net, url, &opts, &resp, err, sizeof(err));
    if (rc == 0) {
        fprintf(stderr, "expected timeout error\n");
        stop_local_server(&srv);
    }
    assert(rc != 0);
    assert(strstr(err, "timed out after 100 ms") != NULL);
    stop_local_server(&srv);

    g_test_response_delay_ms = 200;
    assert(start_local_server(&srv, responses, 1, &port));
    g_test_response_delay_ms = 0;
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/delayed", port);
    dmfm_memset(&opts, 0, sizeof(opts));
    opts.timeout_ms = 1000;
    err[0] = '\0';
    rc = http_get(net, url, &opts, &resp, err, sizeof(err));
    if (rc != 0) {
        fprintf(stderr, "delayed response failed: %s\n", err);
        stop_local_server(&srv);
    }
    assert(rc == 0);
    assert(resp.status == 200 && resp.body_len == 2 && memcmp(resp.body, "ok", 2) == 0);
    http_response_free(&resp);
    char log[CAPTURE_CAP];
    finish_local_server(&srv, log, sizeof(log));
    assert(starts_with_text(log, "GET /delayed HTTP/1.1\r\n"));
    net_free(net);
}

static void test_validation_and_limits(void)
{
    struct net_ctx *net = test_net();
    struct http_response resp;
    char err[200];
    err[0] = '\0';
    int rc = http_post(net, "http://127.0.0.1:1/", "bad\r\nX: y", "a=1", 3, NULL,
                       &resp, err, sizeof(err));
    assert(rc != 0 && strstr(err, "Content-Type") != NULL);
    err[0] = '\0';
    rc = http_post(net, "http://127.0.0.1:1/", NULL, NULL, 4, NULL, &resp, err,
                   sizeof(err));
    assert(rc != 0 && strstr(err, "missing request body") != NULL);

    const char *responses[] = {
        "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 11\r\n"
        "Connection: close\r\n\r\nhello world",
    };
    struct local_server srv;
    int port = 0;
    assert(start_local_server(&srv, responses, 1, &port));
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/big", port);
    struct http_opts opts;
    dmfm_memset(&opts, 0, sizeof(opts));
    opts.timeout_ms = 5000;
    opts.max_body = 4;
    err[0] = '\0';
    rc = http_post(net, url, NULL, "a=1", 3, &opts, &resp, err, sizeof(err));
    assert(rc != 0 && strstr(err, "page too large") != NULL);
    char log[CAPTURE_CAP];
    finish_local_server(&srv, log, sizeof(log));
    net_free(net);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    test_post_request();
    test_post_empty_body_and_get();
    test_redirects();
    test_loader_post();
    test_cookie_redirect_and_paths();
    test_cookie_attributes();
    test_cookie_bounds();
    test_timeout_error();
    test_download_filename_picker();
    test_download_automatic();
    test_download_chunked_collision_and_errors();
    test_download_large_stream();
    test_download_manual_force();
    test_validation_and_limits();
    printf("test_http: ok\n");
    return 0;
}
