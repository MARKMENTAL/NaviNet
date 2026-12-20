#include "platform/dmfm.h"
#include "platform/stackless.h"
#include "doc/document.h"
#include "image/image.h"
#include "net/http.h"
#include "net/loader.h"
#include "ui/browser.h"

#include <arpa/inet.h>
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int64_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + (int64_t)(ts.tv_nsec / 1000000L);
}

static void msleep(int ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
}

static void stats_live(size_t *blocks, size_t *bytes)
{
    struct dmfm_stats st;
    dmfm_get_stats(&st);
    *blocks = st.live_blocks;
    *bytes = st.live_bytes;
}

static ssize_t write_all(int fd, const void *data, size_t len)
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

static ssize_t pipe_write_all(int fd, const void *data, size_t len)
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
        off += (size_t)n;
    }
    return (ssize_t)off;
}

struct test_response {
    const char *content_type;
    const unsigned char *body;
    size_t body_len;
    size_t declared_len;
    int header_delay_ms;
    int body_delay_ms;
    size_t partial_len;
    int stall_ms;
};

struct test_server {
    pid_t pid;
    int cap_fd;
};

static int read_request_head(int fd, char *out, size_t cap)
{
    size_t len = 0;
    while (len + 1 < cap) {
        ssize_t n = recv(fd, out + len, cap - 1 - len, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) {
                continue;
            }
            return -1;
        }
        len += (size_t)n;
        out[len] = '\0';
        if (strstr(out, "\r\n\r\n") != NULL) {
            return 0;
        }
    }
    return -1;
}

static int run_test_server(int ready_fd, int cap_fd,
                           const struct test_response *resps, int nresps)
{
    alarm(15);
    signal(SIGPIPE, SIG_IGN);
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) {
        return 1;
    }
    int one = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(lfd, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
        listen(lfd, 4) != 0) {
        close(lfd);
        return 1;
    }
    socklen_t alen = sizeof(addr);
    if (getsockname(lfd, (struct sockaddr *)&addr, &alen) != 0) {
        close(lfd);
        return 1;
    }
    int port = (int)ntohs(addr.sin_port);
    if (pipe_write_all(ready_fd, &port, sizeof(port)) != (ssize_t)sizeof(port)) {
        close(lfd);
        return 1;
    }
    close(ready_fd);
    for (int i = 0; i < nresps; i++) {
        int conn = accept(lfd, NULL, NULL);
        if (conn < 0) {
            if (errno == EINTR) {
                i--;
                continue;
            }
            close(cap_fd);
            close(lfd);
            return 1;
        }
        char req[4096];
        if (read_request_head(conn, req, sizeof(req)) != 0) {
            close(conn);
            close(cap_fd);
            close(lfd);
            return 1;
        }
        char line[512];
        size_t ll = 0;
        while (req[ll] != '\0' && req[ll] != '\r' && req[ll] != '\n' &&
               ll + 1 < sizeof(line)) {
            line[ll] = req[ll];
            ll++;
        }
        line[ll++] = '\n';
        if (pipe_write_all(cap_fd, line, ll) != (ssize_t)ll) {
            close(conn);
            close(cap_fd);
            close(lfd);
            return 1;
        }
        const struct test_response *r = &resps[i];
        if (r->header_delay_ms > 0) {
            msleep(r->header_delay_ms);
        }
        size_t declared = r->declared_len > 0 ? r->declared_len : r->body_len;
        char hdr[512];
        int hn = snprintf(hdr, sizeof(hdr),
                          "HTTP/1.1 200 OK\r\nContent-Type: %s\r\n"
                          "Content-Length: %zu\r\nConnection: close\r\n\r\n",
                          r->content_type != NULL ? r->content_type
                                                  : "application/octet-stream",
                          declared);
        if (hn <= 0 || (size_t)hn >= sizeof(hdr) ||
            write_all(conn, hdr, (size_t)hn) != hn) {
            close(conn);
            close(cap_fd);
            close(lfd);
            return 1;
        }
        if (r->body_delay_ms > 0) {
            msleep(r->body_delay_ms);
        }
        size_t send_len = r->partial_len > 0 ? r->partial_len : r->body_len;
        if (send_len > 0 && write_all(conn, r->body, send_len) != (ssize_t)send_len) {
            close(conn);
            close(cap_fd);
            close(lfd);
            return 1;
        }
        if (r->partial_len > 0 && r->stall_ms > 0) {
            msleep(r->stall_ms);
        }
        close(conn);
    }
    close(cap_fd);
    close(lfd);
    return 0;
}

static bool start_test_server(struct test_server *srv,
                              const struct test_response *resps, int nresps,
                              int *port_out)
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
        _exit(run_test_server(ready[1], cap[1], resps, nresps));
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

static void stop_test_server(struct test_server *srv)
{
    if (srv->pid > 0) {
        kill(srv->pid, SIGKILL);
        waitpid(srv->pid, NULL, 0);
        srv->pid = -1;
    }
    if (srv->cap_fd >= 0) {
        close(srv->cap_fd);
        srv->cap_fd = -1;
    }
}

static void finish_test_server(struct test_server *srv, char *log, size_t cap)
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
    srv->pid = -1;
    assert(WIFEXITED(status));
    assert(WEXITSTATUS(status) == 0);
}

static bool capture_has(struct test_server *srv, char *acc, size_t cap,
                        size_t *len, const char *needle)
{
    for (;;) {
        if (*len + 1 >= cap) {
            break;
        }
        ssize_t n = read(srv->cap_fd, acc + *len, cap - 1 - *len);
        if (n > 0) {
            *len += (size_t)n;
            acc[*len] = '\0';
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        break;
    }
    acc[*len] = '\0';
    return needle == NULL || strstr(acc, needle) != NULL;
}

static struct net_ctx *test_net(void)
{
    const char *ca = access("app/res/cacert.pem", R_OK) == 0
                         ? "app/res/cacert.pem"
                         : "res/cacert.pem";
    struct net_ctx *net = net_init(ca, 5000, false);
    assert(net != NULL);
    return net;
}

static int wait_task(const struct sl_task *task, int max_ms)
{
    if (task == NULL || task->wait_kind != SL_WAIT_FD) {
        msleep(1);
        return 1;
    }
    int64_t rem = task->wait_deadline_ms - mono_ms();
    if (rem < 0) {
        rem = 0;
    }
    if (rem > max_ms) {
        rem = max_ms;
    }
    struct pollfd pfd;
    pfd.fd = task->wait_fd;
    pfd.events = task->wait_events;
    pfd.revents = 0;
    int pr;
    do {
        pr = poll(&pfd, 1, (int)rem);
    } while (pr < 0 && errno == EINTR);
    return pr;
}

/* ---- stackless primitives ------------------------------------------------ */

struct sl_test_child {
    struct sl_task task;
    int stage;
};

struct sl_test_parent {
    struct sl_task task;
    struct sl_test_child child;
    int child_rc;
    int stage;
};

static int sl_test_child_step(struct sl_test_child *c)
{
    SL_BEGIN(&c->task);
    c->stage = 1;
    SL_WAIT_FD(&c->task, 7, POLLIN, 1234);
    c->stage = 2;
    SL_PAUSE(&c->task);
    c->stage = 3;
    return SL_DONE;
    SL_END(&c->task);
}

static int sl_test_parent_step(struct sl_test_parent *p)
{
    SL_BEGIN(&p->task);
    p->stage = 1;
    SL_AWAIT(&p->task, &p->child.task, sl_test_child_step(&p->child),
             p->child_rc);
    if (p->child_rc != SL_DONE) {
        return SL_ERROR;
    }
    p->stage = 2;
    return SL_DONE;
    SL_END(&p->task);
}

static void test_stackless_primitives(void)
{
    size_t b0 = 0;
    size_t y0 = 0;
    size_t b1 = 0;
    size_t y1 = 0;
    stats_live(&b0, &y0);
    struct sl_test_parent p;
    memset(&p, 0, sizeof(p));
    sl_task_init(&p.task);
    sl_task_init(&p.child.task);

    assert(sl_test_parent_step(&p) == SL_PENDING);
    assert(p.stage == 1 && p.child.stage == 1);
    assert(p.task.wait_kind == SL_WAIT_FD && p.task.wait_fd == 7 &&
           p.task.wait_events == POLLIN && p.task.wait_deadline_ms == 1234);

    assert(sl_test_parent_step(&p) == SL_PENDING);
    assert(p.child.stage == 2 && p.task.wait_kind == SL_WAIT_RUN);

    assert(sl_test_parent_step(&p) == SL_DONE);
    assert(p.child.stage == 3 && p.stage == 2);
    stats_live(&b1, &y1);
    assert(b0 == b1 && y0 == y1);
}

/* ---- page loader --------------------------------------------------------- */

static size_t read_fixture_into(const char *path, unsigned char *buf, size_t cap)
{
    FILE *f = fopen(path, "rb");
    assert(f != NULL);
    size_t n = fread(buf, 1, cap, f);
    fclose(f);
    assert(n > 0);
    return n;
}

static bool dir_is_empty(const char *path)
{
    DIR *d = opendir(path);
    if (d == NULL) {
        return true;
    }
    bool empty = true;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") != 0 && strcmp(ent->d_name, "..") != 0) {
            empty = false;
            break;
        }
    }
    closedir(d);
    return empty;
}

static void test_page_job_assets_and_order(void)
{
    unsigned char bmp[1024];
    size_t bmp_len =
        read_fixture_into("tests/fixtures/stream/bmp24_topdown.bmp", bmp,
                          sizeof(bmp));
    const char *html =
        "<html><body><h1>Async page</h1><p id=\"x\">before</p>"
        "<img src=\"/img1.bmp\"><img src=\"/img2.bmp\">"
        "<script type=\"text/crustscript\" src=\"/app.crs\"></script>"
        "</body></html>";
    const char *js = "document.get_element_by_id(\"x\").set_text(\"ran\");\n";
    struct test_response resps[4];
    memset(resps, 0, sizeof(resps));
    resps[0].content_type = "text/html";
    resps[0].body = (const unsigned char *)html;
    resps[0].body_len = strlen(html);
    resps[0].body_delay_ms = 20;
    resps[1].content_type = "image/bmp";
    resps[1].body = bmp;
    resps[1].body_len = bmp_len;
    resps[1].body_delay_ms = 20;
    resps[2].content_type = "image/bmp";
    resps[2].body = bmp;
    resps[2].body_len = bmp_len;
    resps[2].body_delay_ms = 20;
    resps[3].content_type = "text/plain";
    resps[3].body = (const unsigned char *)js;
    resps[3].body_len = strlen(js);
    resps[3].body_delay_ms = 20;

    struct test_server srv;
    int port = 0;
    assert(start_test_server(&srv, resps, 4, &port));
    char url[160];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/page.html", port);
    struct net_ctx *net = test_net();
    size_t base_b = 0;
    size_t base_y = 0;
    stats_live(&base_b, &base_y);
    char err[256];
    err[0] = '\0';
    struct page_load_job *job =
        page_load_job_start(net, url, NULL, true, err, sizeof(err));
    assert(job != NULL);
    int pending = 0;
    int rc = SL_PENDING;
    for (;;) {
        rc = page_load_job_step(job, 8);
        if (rc != SL_PENDING) {
            break;
        }
        pending++;
        wait_task(page_load_job_task(job), 5000);
    }
    assert(rc == SL_DONE);
    assert(pending >= 4);
    struct document *doc = NULL;
    assert(page_load_job_take(job, &doc, err, sizeof(err)) == 0);
    page_load_job_free(job);
    assert(doc != NULL);
    assert(doc->nimages == 2);
    for (int i = 0; i < 2; i++) {
        assert(doc->images[i] != NULL);
        assert(doc->images[i]->loaded);
        assert(doc->images[i]->pixels != NULL);
    }
    assert(doc->nscripts == 1);
    assert(doc->scripts[0].external);
    assert(doc->scripts[0].error == NULL);
    assert(doc->scripts[0].source != NULL &&
           strstr(doc->scripts[0].source, "ran") != NULL);
    doc_free(doc);
    size_t after_b = 0;
    size_t after_y = 0;
    stats_live(&after_b, &after_y);
    assert(after_b == base_b && after_y == base_y);

    char log[4096];
    finish_test_server(&srv, log, sizeof(log));
    assert(strstr(log, "GET /page.html HTTP/1.1") != NULL);
    assert(strstr(log, "GET /img1.bmp HTTP/1.1") != NULL);
    assert(strstr(log, "GET /img2.bmp HTTP/1.1") != NULL);
    assert(strstr(log, "GET /app.crs HTTP/1.1") != NULL);
    const char *p0 = strstr(log, "GET /page.html");
    const char *p1 = strstr(log, "GET /img1.bmp");
    const char *p2 = strstr(log, "GET /img2.bmp");
    const char *p3 = strstr(log, "GET /app.crs");
    assert(p0 != NULL && p1 != NULL && p2 != NULL && p3 != NULL);
    assert(p0 < p1 && p1 < p2 && p2 < p3);
    net_free(net);
}

static void test_page_job_many_images(void)
{
    unsigned char bmp[1024];
    size_t bmp_len =
        read_fixture_into("tests/fixtures/stream/bmp24_topdown.bmp", bmp,
                          sizeof(bmp));
    char html[4096];
    size_t used = (size_t)snprintf(html, sizeof(html), "<html><body>");
    for (int i = 0; i < 25; i++) {
        used += (size_t)snprintf(html + used, sizeof(html) - used,
                                 "<img src=\"/img%02d.bmp\">", i);
    }
    snprintf(html + used, sizeof(html) - used, "</body></html>");
    struct test_response resps[26];
    memset(resps, 0, sizeof(resps));
    resps[0].content_type = "text/html";
    resps[0].body = (const unsigned char *)html;
    resps[0].body_len = strlen(html);
    for (int i = 0; i < 25; i++) {
        resps[i + 1].content_type = "image/bmp";
        resps[i + 1].body = bmp;
        resps[i + 1].body_len = bmp_len;
    }
    struct test_server srv;
    int port = 0;
    assert(start_test_server(&srv, resps, 26, &port));
    char url[160];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/page.html", port);
    struct net_ctx *net = test_net();
    char err[256];
    err[0] = '\0';
    struct page_load_job *job =
        page_load_job_start(net, url, NULL, true, err, sizeof(err));
    assert(job != NULL);
    int rc = SL_PENDING;
    for (;;) {
        rc = page_load_job_step(job, 8);
        if (rc != SL_PENDING) {
            break;
        }
        wait_task(page_load_job_task(job), 5000);
    }
    assert(rc == SL_DONE);
    struct document *doc = NULL;
    assert(page_load_job_take(job, &doc, err, sizeof(err)) == 0);
    page_load_job_free(job);
    assert(doc != NULL && doc->nimages == 25);
    for (int i = 0; i < 25; i++) {
        assert(doc->images[i] != NULL);
        assert(doc->images[i]->loaded && !doc->images[i]->failed);
        assert(doc->images[i]->pixels != NULL);
    }
    doc_free(doc);
    char log[8192];
    finish_test_server(&srv, log, sizeof(log));
    int gets = 0;
    for (const char *p = log; (p = strstr(p, "GET /img")) != NULL; p++) {
        gets++;
    }
    assert(gets == 25);
    net_free(net);
}

static void test_page_job_cancel_during_asset(void)
{
    unsigned char bmp[1024];
    size_t bmp_len =
        read_fixture_into("tests/fixtures/stream/bmp24_topdown.bmp", bmp,
                          sizeof(bmp));
    const char *html =
        "<html><body><p>cancel assets</p><img src=\"/slow.bmp\"></body></html>";
    struct test_response resps[2];
    memset(resps, 0, sizeof(resps));
    resps[0].content_type = "text/html";
    resps[0].body = (const unsigned char *)html;
    resps[0].body_len = strlen(html);
    resps[1].content_type = "image/bmp";
    resps[1].body = bmp;
    resps[1].body_len = bmp_len;
    resps[1].header_delay_ms = 800;

    struct test_server srv;
    int port = 0;
    assert(start_test_server(&srv, resps, 2, &port));
    int flags = fcntl(srv.cap_fd, F_GETFL, 0);
    fcntl(srv.cap_fd, F_SETFL, flags | O_NONBLOCK);
    char url[160];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/page.html", port);
    struct net_ctx *net = test_net();
    size_t base_b = 0;
    size_t base_y = 0;
    stats_live(&base_b, &base_y);
    char err[256];
    err[0] = '\0';
    struct page_load_job *job =
        page_load_job_start(net, url, NULL, true, err, sizeof(err));
    assert(job != NULL);
    char log[1024];
    size_t log_len = 0;
    bool reached_asset = false;
    for (int iter = 0; iter < 200; iter++) {
        int rc = page_load_job_step(job, 4);
        capture_has(&srv, log, sizeof(log), &log_len, NULL);
        if (strstr(log, "GET /slow.bmp") != NULL) {
            reached_asset = true;
            assert(rc == SL_PENDING);
            break;
        }
        if (rc != SL_PENDING) {
            break;
        }
        wait_task(page_load_job_task(job), 20);
    }
    assert(reached_asset);
    page_load_job_free(job);
    size_t after_b = 0;
    size_t after_y = 0;
    stats_live(&after_b, &after_y);
    assert(after_b == base_b && after_y == base_y);
    stop_test_server(&srv);
    net_free(net);
}

static void test_download_job_cancel_cleans_part(void)
{
    char tmpl[] = "/tmp/opencode/ldr1_dl_XXXXXX";
    char *dl_dir = mkdtemp(tmpl);
    assert(dl_dir != NULL);
    assert(setenv("NAVINET_DOWNLOAD_DIR", dl_dir, 1) == 0);
    unsigned char partial[1024];
    memset(partial, 'x', sizeof(partial));
    struct test_response resp;
    memset(&resp, 0, sizeof(resp));
    resp.content_type = "application/octet-stream";
    resp.body = partial;
    resp.body_len = sizeof(partial);
    resp.declared_len = 1024u * 1024u;
    resp.partial_len = sizeof(partial);
    resp.stall_ms = 2000;

    struct test_server srv;
    int port = 0;
    assert(start_test_server(&srv, &resp, 1, &port));
    int flags = fcntl(srv.cap_fd, F_GETFL, 0);
    fcntl(srv.cap_fd, F_SETFL, flags | O_NONBLOCK);
    char url[160];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/large.bin", port);
    struct net_ctx *net = test_net();
    size_t base_b = 0;
    size_t base_y = 0;
    stats_live(&base_b, &base_y);
    char err[256];
    err[0] = '\0';
    struct download_job *job = download_job_start(net, url, err, sizeof(err));
    assert(job != NULL);
    char part_path[256];
    snprintf(part_path, sizeof(part_path), "%s/large.bin.part", dl_dir);
    bool have_part = false;
    for (int iter = 0; iter < 200; iter++) {
        int rc = download_job_step(job, 4);
        struct stat st;
        if (stat(part_path, &st) == 0) {
            have_part = true;
            assert(rc == SL_PENDING);
            break;
        }
        if (rc != SL_PENDING) {
            break;
        }
        wait_task(download_job_task(job), 20);
    }
    assert(have_part);
    download_job_free(job);
    assert(access(part_path, F_OK) != 0);
    assert(dir_is_empty(dl_dir));
    size_t after_b = 0;
    size_t after_y = 0;
    stats_live(&after_b, &after_y);
    assert(after_b == base_b && after_y == base_y);
    stop_test_server(&srv);
    net_free(net);
    unsetenv("NAVINET_DOWNLOAD_DIR");
    rmdir(dl_dir);
}

static void test_page_job_download_cancel_cleans_part(void)
{
    char tmpl[] = "/tmp/opencode/ldr1_pgdl_XXXXXX";
    char *dl_dir = mkdtemp(tmpl);
    assert(dl_dir != NULL);
    assert(setenv("NAVINET_DOWNLOAD_DIR", dl_dir, 1) == 0);
    unsigned char partial[1024];
    memset(partial, 'y', sizeof(partial));
    struct test_response resp;
    memset(&resp, 0, sizeof(resp));
    resp.content_type = "application/octet-stream";
    resp.body = partial;
    resp.body_len = sizeof(partial);
    resp.declared_len = 1024u * 1024u;
    resp.partial_len = sizeof(partial);
    resp.stall_ms = 2000;
    struct test_server srv;
    int port = 0;
    assert(start_test_server(&srv, &resp, 1, &port));
    char url[160];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/bigfile.bin", port);
    struct net_ctx *net = test_net();
    size_t base_b = 0;
    size_t base_y = 0;
    stats_live(&base_b, &base_y);
    char err[256];
    err[0] = '\0';
    struct page_load_job *job =
        page_load_job_start(net, url, NULL, true, err, sizeof(err));
    assert(job != NULL);
    char part_path[256];
    snprintf(part_path, sizeof(part_path), "%s/bigfile.bin.part", dl_dir);
    bool have_part = false;
    for (int iter = 0; iter < 200; iter++) {
        int rc = page_load_job_step(job, 4);
        struct stat st;
        if (stat(part_path, &st) == 0) {
            have_part = true;
            assert(rc == SL_PENDING);
            break;
        }
        if (rc != SL_PENDING) {
            break;
        }
        wait_task(page_load_job_task(job), 20);
    }
    assert(have_part);
    page_load_job_free(job);
    assert(access(part_path, F_OK) != 0);
    assert(dir_is_empty(dl_dir));
    size_t after_b = 0;
    size_t after_y = 0;
    stats_live(&after_b, &after_y);
    assert(after_b == base_b && after_y == base_y);
    stop_test_server(&srv);
    net_free(net);
    unsetenv("NAVINET_DOWNLOAD_DIR");
    rmdir(dl_dir);
}

static void test_download_job_success(void)
{
    char tmpl[] = "/tmp/opencode/ldr1_ok_XXXXXX";
    char *dl_dir = mkdtemp(tmpl);
    assert(dl_dir != NULL);
    assert(setenv("NAVINET_DOWNLOAD_DIR", dl_dir, 1) == 0);
    const char *body = "downloaded cooperatively\n";
    struct test_response resp;
    memset(&resp, 0, sizeof(resp));
    resp.content_type = "text/plain";
    resp.body = (const unsigned char *)body;
    resp.body_len = strlen(body);
    resp.body_delay_ms = 20;

    struct test_server srv;
    int port = 0;
    assert(start_test_server(&srv, &resp, 1, &port));
    char url[160];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/note.txt", port);
    struct net_ctx *net = test_net();
    size_t base_b = 0;
    size_t base_y = 0;
    stats_live(&base_b, &base_y);
    char err[256];
    err[0] = '\0';
    struct download_job *job = download_job_start(net, url, err, sizeof(err));
    assert(job != NULL);
    int pending = 0;
    int rc = SL_PENDING;
    for (;;) {
        rc = download_job_step(job, 8);
        if (rc != SL_PENDING) {
            break;
        }
        pending++;
        wait_task(download_job_task(job), 5000);
    }
    assert(rc == SL_DONE);
    assert(pending >= 1);
    struct download_result result;
    assert(download_job_take(job, &result, err, sizeof(err)) == 0);
    download_job_free(job);
    assert(result.bytes == strlen(body));
    assert(strcmp(result.filename, "note.txt") == 0);
    char saved[256];
    snprintf(saved, sizeof(saved), "%s/note.txt", dl_dir);
    assert(strcmp(result.saved_path, saved) == 0);
    FILE *f = fopen(saved, "rb");
    assert(f != NULL);
    char got[64];
    size_t n = fread(got, 1, sizeof(got), f);
    fclose(f);
    assert(n == strlen(body) && memcmp(got, body, n) == 0);
    size_t after_b = 0;
    size_t after_y = 0;
    stats_live(&after_b, &after_y);
    assert(after_b == base_b && after_y == base_y);
    char log[1024];
    finish_test_server(&srv, log, sizeof(log));
    assert(strstr(log, "GET /note.txt HTTP/1.1") != NULL);
    net_free(net);
    unsetenv("NAVINET_DOWNLOAD_DIR");
    remove(saved);
    rmdir(dl_dir);
}

/* ---- browser activity/stop handling -------------------------------------- */

static void key_event(struct browser *b, enum navinet_key key, bool pressed,
                      double now)
{
    struct key_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.key = key;
    ev.pressed = pressed;
    ev.code = 0;
    browser_handle_key(b, &ev, now);
}

static void test_browser_activity_and_stop(void)
{
    struct browser b;
    struct document *a = message_document("http://example.test/a", "A", "a");
    browser_init(&b, a, 640, 480);
    struct document *bdoc = message_document("http://example.test/b", "B", "b");
    browser_commit_document(&b, bdoc);
    struct document *loading =
        message_document("http://example.test/target", "Loading", "Fetching...");
    browser_load_document(&b, loading);
    browser_set_activity(&b, BROWSER_ACTIVITY_LOADING,
                         "Loading... SEL+START stop", 1.0);
    assert(b.activity == BROWSER_ACTIVITY_LOADING);
    assert(strstr(b.activity_label, "SEL+START") != NULL);
    key_event(&b, NK_SELECT, true, 1.1);
    key_event(&b, NK_START, true, 1.2);
    assert(browser_take_stop_request(&b));
    struct browser_request req;
    assert(!browser_take_request(&b, &req));
    key_event(&b, NK_START, false, 1.3);
    key_event(&b, NK_SELECT, false, 1.4);

    /* Back while loading returns to the origin page instead of skipping it. */
    browser_set_activity(&b, BROWSER_ACTIVITY_LOADING, "Loading...", 1.5);
    key_event(&b, NK_B, true, 1.6);
    assert(browser_take_request(&b, &req));
    assert(req.method == BROWSER_METHOD_GET);
    assert(strcmp(req.url, "http://example.test/b") == 0);
    assert(b.nav_mode == NAV_RELOAD);
    key_event(&b, NK_B, false, 1.7);
    browser_free(&b);
}

/* ---- direct incremental HTTP --------------------------------------------- */

static void test_http_job_incremental(void)
{
    const char *body = "incremental";
    struct test_response resp;
    memset(&resp, 0, sizeof(resp));
    resp.content_type = "text/plain";
    resp.body = (const unsigned char *)body;
    resp.body_len = strlen(body);
    resp.header_delay_ms = 30;
    resp.body_delay_ms = 30;
    struct test_server srv;
    int port = 0;
    assert(start_test_server(&srv, &resp, 1, &port));
    char url[160];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/inc", port);
    struct net_ctx *net = test_net();
    size_t base_b = 0;
    size_t base_y = 0;
    stats_live(&base_b, &base_y);
    char err[256];
    err[0] = '\0';
    struct http_job *job = http_job_start(net, HTTP_METHOD_GET, url, NULL, NULL,
                                          0, NULL, NULL, err, sizeof(err));
    assert(job != NULL);
    int rc = SL_PENDING;
    int pending = 0;
    for (;;) {
        rc = http_job_step(job, 4);
        if (rc != SL_PENDING) {
            break;
        }
        pending++;
        wait_task(http_job_task(job), 5000);
    }
    assert(rc == SL_DONE && pending >= 2);
    struct http_response out;
    assert(http_job_take(job, &out, err, sizeof(err)) == 0);
    http_job_free(job);
    assert(out.status == 200);
    assert(out.body_len == strlen(body));
    assert(memcmp(out.body, body, out.body_len) == 0);
    http_response_free(&out);
    size_t after_b = 0;
    size_t after_y = 0;
    stats_live(&after_b, &after_y);
    assert(after_b == base_b && after_y == base_y);
    char log[1024];
    finish_test_server(&srv, log, sizeof(log));
    net_free(net);
}

int main(void)
{
    test_stackless_primitives();
    test_browser_activity_and_stop();
    test_http_job_incremental();
    test_page_job_assets_and_order();
    test_page_job_many_images();
    test_page_job_cancel_during_asset();
    test_download_job_success();
    test_download_job_cancel_cleans_part();
    test_page_job_download_cancel_cleans_part();
    printf("test_async_load: ok\n");
    return 0;
}
