#include "platform/dmfm.h"
#include "doc/document.h"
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
    int port = (int)ntohs(addr.sin_port);
    if (write_all_fd(ready_fd, &port, sizeof(port)) != (ssize_t)sizeof(port)) {
        close(listen_fd);
        return 1;
    }
    close(ready_fd);
    if (listen(listen_fd, 4) != 0) {
        close(listen_fd);
        return 1;
    }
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
    test_validation_and_limits();
    printf("test_http: ok\n");
    return 0;
}
