#include "platform/dmfm.h"
#include "canvas/canvas.h"
#include "doc/document.h"
#include "image/image.h"
#include "net/loader.h"
#include "ui/browser.h"

#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static void send_key(struct browser *b, enum navinet_key key, bool pressed, double now)
{
    struct key_event ev;
    ev.key = key;
    ev.code = 0;
    ev.pressed = pressed;
    browser_handle_key(b, &ev, now);
}

static ssize_t send_all(int fd, const void *data, size_t len)
{
    const unsigned char *p = data;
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

static bool start_one_shot_server(const unsigned char *response, size_t response_len,
                                  int *port_out, pid_t *pid_out)
{
    int ready[2];
    if (pipe(ready) != 0) {
        return false;
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(ready[0]);
        close(ready[1]);
        return false;
    }
    if (pid == 0) {
        alarm(10);
        signal(SIGPIPE, SIG_IGN);
        close(ready[0]);
        int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
        if (listen_fd < 0) {
            _exit(1);
        }
        struct sockaddr_in addr;
        dmfm_memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        if (bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
            listen(listen_fd, 2) != 0) {
            _exit(2);
        }
        socklen_t alen = sizeof(addr);
        if (getsockname(listen_fd, (struct sockaddr *)&addr, &alen) != 0) {
            _exit(3);
        }
        int port = (int)ntohs(addr.sin_port);
        if (write(ready[1], &port, sizeof(port)) != (ssize_t)sizeof(port)) {
            _exit(4);
        }
        close(ready[1]);
        int conn = accept(listen_fd, NULL, NULL);
        if (conn < 0) {
            _exit(5);
        }
        char request[2048];
        size_t got = 0;
        while (got + 1 < sizeof(request)) {
            ssize_t n = recv(conn, request + got, sizeof(request) - 1 - got, 0);
            if (n <= 0) {
                break;
            }
            got += (size_t)n;
            request[got] = '\0';
            if (strstr(request, "\r\n\r\n") != NULL) {
                break;
            }
        }
        send_all(conn, response, response_len);
        close(conn);
        close(listen_fd);
        _exit(0);
    }
    close(ready[1]);
    int port = 0;
    ssize_t got = read(ready[0], &port, sizeof(port));
    close(ready[0]);
    if (got != (ssize_t)sizeof(port)) {
        kill(pid, SIGKILL);
        waitpid(pid, NULL, 0);
        return false;
    }
    *port_out = port;
    *pid_out = pid;
    return true;
}

static void serve_and_load(struct net_ctx *net, const char *content_type,
                           const char *extra_headers, const char *path,
                           const unsigned char *body, size_t body_len,
                           struct document **out_doc, char *err, size_t errlen)
{
    size_t cap = body_len + 512;
    unsigned char *response = malloc(cap);
    assert(response != NULL);
    int hdr = snprintf((char *)response, 256,
                       "HTTP/1.1 200 OK\r\nContent-Type: %s\r\n%s"
                       "Content-Length: %zu\r\nConnection: close\r\n\r\n",
                       content_type, extra_headers != NULL ? extra_headers : "",
                       body_len);
    assert(hdr > 0);
    if (body_len > 0) {
        dmfm_memcpy(response + hdr, body, body_len);
    }
    int port = 0;
    pid_t pid = 0;
    assert(start_one_shot_server(response, (size_t)hdr + body_len, &port, &pid));
    char url[160];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d%s", port, path);
    err[0] = '\0';
    *out_doc = load_request_document(net, url, NULL, false, err, errlen);
    int status = 0;
    waitpid(pid, &status, 0);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    free(response);
}

static unsigned char *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    assert(f != NULL);
    assert(fseek(f, 0, SEEK_END) == 0);
    long n = ftell(f);
    assert(n > 0);
    rewind(f);
    unsigned char *buf = dmfm_malloc((size_t)n);
    assert(buf != NULL);
    assert(fread(buf, 1, (size_t)n, f) == (size_t)n);
    fclose(f);
    *len = (size_t)n;
    return buf;
}

static const char *test_ca(void)
{
    if (access("app/res/cacert.pem", R_OK) == 0) {
        return "app/res/cacert.pem";
    }
    if (access("res/cacert.pem", R_OK) == 0) {
        return "res/cacert.pem";
    }
    return NULL;
}

static void test_loader_image_viewer(void)
{
    struct net_ctx *net = net_init(test_ca(), 5000, false);
    assert(net != NULL);
    const char *fixtures[][2] = {
        { "tests/fixtures/tiny.jpg", "image/jpeg" },
        { "tests/fixtures/tiny.png", "image/png" },
        { "tests/fixtures/tiny.gif", "image/gif" },
        { "tests/fixtures/tiny.bmp", "image/bmp" },
    };
    for (size_t i = 0; i < sizeof(fixtures) / sizeof(fixtures[0]); i++) {
        size_t len = 0;
        unsigned char *data = read_file(fixtures[i][0], &len);
        struct document *doc = NULL;
        char err[200];
        serve_and_load(net, fixtures[i][1], NULL, "/image", data, len, &doc, err,
                       sizeof(err));
        assert(doc != NULL);
        assert(doc->viewer_image != NULL);
        assert(doc->viewer_image->loaded && !doc->viewer_image->failed);
        assert(doc->viewer_image->src_width == 2 && doc->viewer_image->src_height == 2);
        assert(doc->viewer_image->pixels != NULL);
        assert(doc->viewer_image->url != NULL);
        doc_free(doc);
        DMFM_FREE(data);
    }

    /* A malformed image response becomes an error document, not a viewer. */
    {
        const char *garbage = "not an image";
        struct document *doc = NULL;
        char err[200];
        serve_and_load(net, "image/jpeg", NULL, "/bad.jpg",
                       (const unsigned char *)garbage, strlen(garbage), &doc, err,
                       sizeof(err));
        assert(doc != NULL);
        assert(doc->viewer_image == NULL);
        assert(doc->title != NULL && strstr(doc->title, "Cannot load") != NULL);
        assert(doc->url != NULL && strstr(doc->url, "/bad.jpg") != NULL);
        doc_free(doc);
    }

    /* Content-Disposition attachment still uses DLI1 download behavior. */
    {
        char dir[512];
        snprintf(dir, sizeof(dir), "build/host/jpbv1-attach-%ld", (long)getpid());
        assert(setenv("NAVINET_DOWNLOAD_DIR", dir, 1) == 0);
        size_t len = 0;
        unsigned char *data = read_file("tests/fixtures/tiny.png", &len);
        struct document *doc = NULL;
        char err[200];
        serve_and_load(net, "image/png",
                       "Content-Disposition: attachment; filename=\"tiny.png\"\r\n",
                       "/image.png", data, len, &doc, err, sizeof(err));
        assert(doc != NULL);
        assert(doc->viewer_image == NULL);
        assert(doc->title != NULL && strcmp(doc->title, "Download complete") == 0);
        char path[600];
        snprintf(path, sizeof(path), "%s/tiny.png", dir);
        assert(access(path, F_OK) == 0);
        remove(path);
        doc_free(doc);
        DMFM_FREE(data);
    }
    net_free(net);
}

static struct document *make_viewer_doc(const char *url, int w, int h, uint32_t color)
{
    struct document *doc = doc_create("Image", url);
    assert(doc != NULL);
    struct image *img = doc_add_image(doc);
    assert(img != NULL);
    img->pixels = dmfm_calloc((size_t)w * (size_t)h, sizeof(uint32_t));
    assert(img->pixels != NULL);
    for (size_t i = 0; i < (size_t)w * (size_t)h; i++) {
        img->pixels[i] = color;
    }
    img->src_width = w;
    img->src_height = h;
    img->loaded = true;
    image_set_url(img, url);
    doc->viewer_image = img;
    return doc;
}

static void test_viewer_render_and_zoom(void)
{
    struct document *doc = make_viewer_doc("http://example.com/pic.png", 100, 50,
                                          0xFFFF0000u);
    struct browser b;
    browser_init(&b, doc, 640, 480);
    assert(b.viewer.active);
    assert(!b.viewer.overlay);
    assert(b.viewer.image == doc->viewer_image);
    assert(!b.viewer.fit);
    assert(b.viewer.zoom_percent == 100);
    assert(b.viewer.pan_x == (b.viewport_w - 100) / 2);
    assert(b.viewer.pan_y == (b.viewport_h - 50) / 2);

    uint32_t *pixels = dmfm_calloc((size_t)640 * 480, sizeof(uint32_t));
    assert(pixels != NULL);
    struct canvas c;
    canvas_init(&c, pixels, 640, 480);
    browser_invalidate_all(&b);
    browser_render(&b, &c);
    int px = b.viewport_x + b.viewer.pan_x + 50;
    int py = b.viewport_y + b.viewer.pan_y + 25;
    assert(pixels[py * 640 + px] == 0x00FF0000u);
    int bx = b.viewport_x + 2;
    int by = b.viewport_y + 2;
    assert(pixels[by * 640 + bx] != 0x00FF0000u);

    /* R2 zoom in: 100% -> 125%, L2 back to 100%. */
    send_key(&b, NK_R2, true, 2.0);
    send_key(&b, NK_R2, false, 2.01);
    assert(!b.viewer.fit && b.viewer.zoom_percent == 125);
    send_key(&b, NK_L2, true, 2.1);
    send_key(&b, NK_L2, false, 2.11);
    assert(!b.viewer.fit && b.viewer.zoom_percent == 100);
    /* A toggles Fit/100 (for a small image Fit is capped at 100%). */
    send_key(&b, NK_A, true, 2.2);
    send_key(&b, NK_A, false, 2.21);
    assert(b.viewer.fit && b.viewer.fit_percent == 100);
    send_key(&b, NK_A, true, 2.3);
    send_key(&b, NK_A, false, 2.31);
    assert(!b.viewer.fit && b.viewer.zoom_percent == 100);

    browser_free(&b);
    DMFM_FREE(pixels);

    /* Large image starts in Fit mode and pans at 100% with clamping. */
    doc = make_viewer_doc("http://example.com/large.png", 1000, 500, 0xFF0000FFu);
    browser_init(&b, doc, 640, 480);
    assert(b.viewer.active && b.viewer.fit);
    assert(b.viewer.fit_percent == 64);
    assert(b.viewer.zoom_percent == 64);
    assert(b.viewer.pan_x == 0);
    assert(b.viewer.pan_y == (b.viewport_h - 320) / 2);
    send_key(&b, NK_A, true, 3.0);
    send_key(&b, NK_A, false, 3.01);
    assert(!b.viewer.fit && b.viewer.zoom_percent == 100);
    int start_x = b.viewer.pan_x;
    int start_y = b.viewer.pan_y;
    send_key(&b, NK_SELECT, true, 3.1);
    send_key(&b, NK_RIGHT, true, 3.11);
    send_key(&b, NK_RIGHT, false, 3.12);
    send_key(&b, NK_DOWN, true, 3.13);
    send_key(&b, NK_DOWN, false, 3.14);
    send_key(&b, NK_SELECT, false, 3.15);
    assert(b.viewer.pan_x == start_x - 32);
    assert(b.viewer.pan_y == start_y - 32);
    for (int i = 0; i < 20; i++) {
        send_key(&b, NK_SELECT, true, 3.2 + i * 0.01);
        send_key(&b, NK_RIGHT, true, 3.21 + i * 0.01);
        send_key(&b, NK_RIGHT, false, 3.22 + i * 0.01);
        send_key(&b, NK_SELECT, false, 3.23 + i * 0.01);
    }
    assert(b.viewer.pan_x == b.viewport_w - 1000);
    /* Held D-pad pan works through browser_tick. */
    send_key(&b, NK_LEFT, true, 4.0);
    browser_tick(&b, 4.0);
    browser_tick(&b, 4.1);
    send_key(&b, NK_LEFT, false, 4.2);
    assert(b.viewer.pan_x > b.viewport_w - 1000);
    /* Fit toggle recenters. */
    send_key(&b, NK_A, true, 4.3);
    send_key(&b, NK_A, false, 4.31);
    assert(b.viewer.fit && b.viewer.zoom_percent == 64);
    assert(b.viewer.pan_x == 0);

    browser_free(&b);
}

static void test_viewer_overlay_and_controls(void)
{
    /* Overlay from an inline image, then B restores the page. */
    struct document *page = doc_create("Page", "http://example.com/page.html");
    assert(page != NULL);
    struct image *img = doc_add_image(page);
    assert(img != NULL);
    img->src_width = 20;
    img->src_height = 10;
    img->pixels = dmfm_calloc(20 * 10, sizeof(uint32_t));
    assert(img->pixels != NULL);
    for (int i = 0; i < 200; i++) {
        img->pixels[i] = 0xFF00FF00u;
    }
    img->loaded = true;
    image_set_url(img, "http://example.com/thumb.png");
    struct block *block = doc_add_block(page, BLOCK_P);
    assert(block != NULL);
    block_add_image_run(block, img, NULL);
    for (int i = 0; i < 20; i++) {
        doc_add_text(page, BLOCK_P, STYLE_BODY, "Filler page text for scrolling.");
    }
    struct browser b;
    browser_init(&b, page, 640, 480);
    assert(!b.viewer.active);
    int idx = -1;
    for (int i = 0; i < b.layout.nops; i++) {
        if (b.layout.ops[i].type == OP_IMAGE) {
            idx = i;
            break;
        }
    }
    assert(idx >= 0);
    const struct draw_op *op = &b.layout.ops[idx];
    int target_scroll = op->y - 20;
    if (target_scroll < 0) {
        target_scroll = 0;
    }
    browser_set_scroll(&b, target_scroll);
    idx = -1;
    for (int i = 0; i < b.layout.nops; i++) {
        if (b.layout.ops[i].type == OP_IMAGE) {
            idx = i;
            break;
        }
    }
    assert(idx >= 0);
    op = &b.layout.ops[idx];
    b.pointer_x = op->x + op->w / 2 - b.viewport_x;
    b.pointer_y = op->y + op->h / 2 - b.scroll_y;
    browser_tick(&b, 1.0);
    send_key(&b, NK_A, true, 1.1);
    send_key(&b, NK_A, false, 1.11);
    assert(b.viewer.active && b.viewer.overlay);
    assert(b.viewer.image == img);
    assert(b.doc == page);
    int saved_scroll = b.scroll_y;
    send_key(&b, NK_R2, true, 1.2);
    send_key(&b, NK_R2, false, 1.21);
    assert(b.viewer.zoom_percent == 125);
    send_key(&b, NK_SELECT, true, 1.3);
    send_key(&b, NK_Y, true, 1.31);
    send_key(&b, NK_Y, false, 1.32);
    send_key(&b, NK_SELECT, false, 1.33);
    struct browser_request req;
    assert(browser_take_request(&b, &req));
    assert(req.manual_download);
    assert(strcmp(req.url, "http://example.com/thumb.png") == 0);
    send_key(&b, NK_B, true, 1.4);
    send_key(&b, NK_B, false, 1.41);
    assert(!b.viewer.active);
    assert(b.scroll_y == saved_scroll);
    browser_free(&b);

    /* Direct image document: START reloads image URL, B goes back in history. */
    struct document *start = doc_create("Start", "navinet://start");
    assert(start != NULL);
    browser_init(&b, start, 640, 480);
    struct document *viewer_doc =
        make_viewer_doc("http://example.com/direct.png", 40, 20, 0xFFFFFFFFu);
    browser_commit_document(&b, viewer_doc);
    assert(b.viewer.active && !b.viewer.overlay);
    assert(b.history_count == 2 && b.history_index == 1);
    send_key(&b, NK_START, true, 2.0);
    send_key(&b, NK_START, false, 2.01);
    assert(browser_take_request(&b, &req));
    assert(req.method == BROWSER_METHOD_GET);
    assert(!req.manual_download);
    assert(strcmp(req.url, "http://example.com/direct.png") == 0);
    send_key(&b, NK_B, true, 2.1);
    send_key(&b, NK_B, false, 2.11);
    assert(browser_take_request(&b, &req));
    assert(strcmp(req.url, "navinet://start") == 0);
    browser_free(&b);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    setenv("NAVINET_DATA_DIR", "build/host/jpbv1-data", 1);
    remove("build/host/jpbv1-data/settings.txt");
    test_loader_image_viewer();
    test_viewer_render_and_zoom();
    test_viewer_overlay_and_controls();
    printf("test_image_view: ok\n");
    return 0;
}
