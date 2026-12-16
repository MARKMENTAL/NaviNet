#include "platform/dmfm.h"
#include "doc/document.h"
#include "html/html_parse.h"
#include "image/image.h"
#include "layout/layout.h"
#include "ui/settings.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static int op_text_equals(const struct draw_op *op, const char *text)
{
    size_t len = strlen(text);
    return op->type == OP_TEXT && op->len == (int)len &&
           memcmp(op->text, text, len) == 0;
}

static void test_decode_file(const char *path, int exact_red)
{
    size_t len = 0;
    unsigned char *data = read_file(path, &len);
    int w = 0;
    int h = 0;
    assert(image_probe(data, len, &w, &h) == 0);
    assert(w == 2 && h == 2);

    struct image *img = image_create();
    assert(img != NULL);
    char err[128];
    err[0] = '\0';
    assert(image_decode(img, data, len, err, sizeof(err)) == 0);
    assert(img->loaded && !img->failed);
    assert(img->src_width == 2 && img->src_height == 2);
    assert(img->pixels != NULL);
    if (exact_red) {
        assert((img->pixels[0] & 0x00FFFFFFu) == 0x00FF0000u);
    }
    image_free(img);
    DMFM_FREE(data);
}

static void test_decode_errors(void)
{
    const unsigned char garbage[] = {0x00, 0x01, 0x02, 0x03, 0x04};
    int w = 0;
    int h = 0;
    assert(image_probe(garbage, sizeof(garbage), &w, &h) != 0);

    struct image *img = image_create();
    assert(img != NULL);
    char err[128];
    assert(image_decode(img, garbage, sizeof(garbage), err, sizeof(err)) != 0);
    assert(img->failed && !img->loaded && img->pixels == NULL);
    image_free(img);
}

static void test_parser_images(void)
{
    const char *html =
        "<p><a href=\"/page\">"
        "<img src=\"pic.png\" alt=\"Pic\" width=\"50\" height=\"25\" align=\"left\" "
        "hspace=\"4\" vspace=\"2\" border=\"1\"></a></p>"
        "<p><img src=\"pic.png\" alt=\"Pic\" width=\"50\" height=\"25\" align=\"left\" "
        "hspace=\"4\" vspace=\"2\" border=\"1\"></p>"
        "<p><img src=\"missing.png\" alt=\"missing picture\"></p>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.com/dir/page.html", "t");
    assert(doc != NULL);
    assert(doc->nimages == 2);

    struct image *img = doc->images[0];
    assert(img->url != NULL);
    assert(strcmp(img->url, "https://example.com/dir/pic.png") == 0);
    assert(strcmp(img->alt, "Pic") == 0);
    assert(strcmp(img->fallback, "[Pic]") == 0);
    assert(img->attr_width == 50 && img->attr_height == 25);
    assert(img->align == 'L' && img->hspace == 4 && img->vspace == 2);
    assert(img->border);
    assert(!img->loaded && img->pixels == NULL);

    /* Dedupe: the second identical img shares the same image; the third
     * (missing.png) resolves relative to /dir/page.html. */
    assert(doc->images[1]->url != NULL);
    assert(strcmp(doc->images[1]->url, "https://example.com/dir/missing.png") == 0);
    assert(strcmp(doc->images[1]->fallback, "[missing picture]") == 0);

    int saw_link_href = 0;
    int saw_image_run = 0;
    for (int i = 0; i < doc->body.nblocks; i++) {
        const struct block *b = &doc->body.blocks[i];
        for (int r = 0; r < b->nruns; r++) {
            if (b->runs[r].image != NULL) {
                if (b->runs[r].image == img) {
                    saw_image_run++;
                }
                if (b->runs[r].href != NULL &&
                    strcmp(b->runs[r].href, "https://example.com/page") == 0) {
                    assert(b->runs[r].image == img);
                    saw_link_href = 1;
                }
            }
        }
    }
    assert(saw_image_run >= 2 && saw_link_href);

    /* Unloaded/missing images fall back to alt text, not OP_IMAGE. */
    struct layout l;
    layout_init(&l);
    layout_document(doc, 0, 0, 300, &l);
    int saw_fallback = 0;
    int saw_image_op = 0;
    for (int i = 0; i < l.nops; i++) {
        if (l.ops[i].type == OP_IMAGE) {
            saw_image_op++;
        }
        if (op_text_equals(&l.ops[i], "[Pic]")) {
            saw_fallback = 1;
        }
    }
    assert(saw_fallback);
    assert(saw_image_op == 0);
    layout_free(&l);

    /* Decode the picture and lay out again: now OP_IMAGE is emitted. */
    size_t png_len = 0;
    unsigned char *png = read_file("tests/fixtures/tiny.png", &png_len);
    char err[128];
    assert(image_decode(img, png, png_len, err, sizeof(err)) == 0);
    assert(img->loaded && img->pixels != NULL && img->src_width == 2);
    DMFM_FREE(png);

    layout_init(&l);
    layout_document(doc, 0, 0, 300, &l);
    int image_ops = 0;
    for (int i = 0; i < l.nops; i++) {
        if (l.ops[i].type == OP_IMAGE) {
            image_ops++;
            assert(l.ops[i].image == img);
            assert(l.ops[i].w == 50 && l.ops[i].h == 25);
        }
    }
    assert(image_ops == 2);
    layout_free(&l);
    doc_free(doc);
}

static void test_settings(void)
{
    setenv("NAVINET_DATA_DIR", "build/host/test-data", 1);
    remove("build/host/test-data/settings.txt");
    assert(settings_images_enabled());
    settings_set_images_enabled(false);
    assert(!settings_images_enabled());
    settings_set_images_enabled(true);
    assert(settings_images_enabled());
}

int main(void)
{
    test_decode_file("tests/fixtures/tiny.png", 1);
    test_decode_file("tests/fixtures/tiny.bmp", 1);
    test_decode_file("tests/fixtures/tiny.gif", 0);
    test_decode_file("tests/fixtures/tiny.jpg", 0);
    test_decode_errors();
    test_parser_images();
    test_settings();
    printf("test_image: ok\n");
    return 0;
}
