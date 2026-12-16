#include "platform/dmfm.h"
#include "canvas/canvas.h"
#include "doc/document.h"
#include "layout/layout.h"
#include "text/font.h"
#include "text/utf8.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int draw_and_count(const struct font *font, const char *text, int width, int height)
{
    uint32_t *pixels = dmfm_calloc((size_t)width * (size_t)height, sizeof(uint32_t));
    assert(pixels != NULL);
    struct canvas c;
    canvas_init(&c, pixels, width, height);
    font_draw_text(&c, font, 2, font->ascent + 2, text, -1, 0x00112233u);
    int count = 0;
    for (int i = 0; i < width * height; i++) {
        if (pixels[i] != 0) {
            count++;
        }
    }
    DMFM_FREE(pixels);
    return count;
}

static const struct draw_op *find_text_op(const struct layout *l, const char *text)
{
    size_t len = strlen(text);
    for (int i = 0; i < l->nops; i++) {
        const struct draw_op *op = &l->ops[i];
        if (op->type == OP_TEXT && op->len == (int)len &&
            memcmp(op->text, text, len) == 0) {
            return op;
        }
    }
    return NULL;
}

static void test_utf8_glyph_lookup(void)
{
    const struct font_glyph *q = font_glyph(&font_body, '?');
    assert(q != NULL);
    const uint32_t cps[] = {0x0416, 0x03B1, 0x05D0, 0x20AC, 0x2500};
    for (size_t i = 0; i < sizeof(cps) / sizeof(cps[0]); i++) {
        const struct font_glyph *g = font_glyph(&font_body, cps[i]);
        assert(g != NULL);
        assert(g != q);
        assert(font_advance(&font_body, cps[i]) > 0);
    }
    assert(draw_and_count(&font_body, "\xD0\x96", 40, 40) > 0);
    assert(draw_and_count(&font_small, "\xE2\x82\xAC", 32, 32) > 0);
    assert(draw_and_count(&font_heading, "\xD7\x90", 48, 48) > 0);

    const struct font *src = NULL;
    const struct font_glyph *missing = font_glyph_from(&font_body, 0x1F600, &src);
    assert(missing == q && src == &font_body);

    /* Wider UTF-8 text participates in wrapping/codepoint width calculation. */
    const char *cyr = "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82";
    int w = font_text_width(&font_body, cyr, -1);
    assert(w > 0);
    assert(w == utf8_length(cyr) * font_body.cell_width);

    struct document *doc = doc_create("utf8", "navinet://test");
    doc_add_text(doc, BLOCK_P, STYLE_BODY, cyr);
    struct layout l;
    layout_init(&l);
    layout_document(doc, 0, 0, 60, &l);
    assert(l.height > 0);
    int text_ops = 0;
    for (int i = 0; i < l.nops; i++) {
        if (l.ops[i].type == OP_TEXT) {
            text_ops++;
        }
    }
    assert(text_ops >= 2);
    layout_free(&l);
    doc_free(doc);
}

static void test_font_families(void)
{
    const struct layout_fonts *term = layout_fonts_for_family(TEXT_SIZE_NORMAL,
                                                              FONT_FAMILY_TERMINUS);
    assert(term == layout_fonts_for(TEXT_SIZE_NORMAL));
    assert(term->body == &font_body);
    assert(term->body_bold == &font_body_bold);

    for (int family = FONT_FAMILY_TERMINUS; family <= FONT_FAMILY_DEPARTURE_MONO; family++) {
        const struct layout_fonts *normal =
            layout_fonts_for_family(TEXT_SIZE_NORMAL, (enum font_family)family);
        const struct layout_fonts *compact =
            layout_fonts_for_family(TEXT_SIZE_COMPACT, (enum font_family)family);
        const struct layout_fonts *large =
            layout_fonts_for_family(TEXT_SIZE_LARGE, (enum font_family)family);
        assert(normal && compact && large);
        assert(normal->body != NULL && normal->body_bold != NULL);
        assert(normal->small != NULL && normal->body->line_height < normal->heading->line_height);
        assert(compact->body->line_height <= normal->body->line_height);
        assert(normal->body->line_height <= large->body->line_height);
    }

    const struct layout_fonts *proggy =
        layout_fonts_for_family(TEXT_SIZE_NORMAL, FONT_FAMILY_PROGGY_CLEAN);
    assert(proggy->body == &font_proggy_body);
    assert(proggy->body_bold == &font_proggy_body_bold);
    assert(strcmp(proggy->body->name, "font_proggy_body") == 0);
    assert(!font_proggy_body.synthetic_bold);
    assert(font_proggy_body_bold.synthetic_bold);
    assert(font_proggy_body.fallback == &font_body);
    assert(font_proggy_body_bold.fallback == &font_body_bold);
    assert(font_proggy_body.glyphs == font_proggy_body_bold.glyphs);
    assert(font_proggy_body.bits == font_proggy_body_bold.bits);

    const struct layout_fonts *bigblue =
        layout_fonts_for_family(TEXT_SIZE_NORMAL, FONT_FAMILY_BIGBLUE_TERM);
    assert(bigblue->body == &font_bigblue_body);
    const struct layout_fonts *departure =
        layout_fonts_for_family(TEXT_SIZE_NORMAL, FONT_FAMILY_DEPARTURE_MONO);
    assert(departure->body == &font_departure_body);
}

static void test_nerd_glyph_and_fallback(void)
{
    const struct font *src = NULL;
    const struct font_glyph *icon = font_glyph_from(&font_proggy_body, 0xE725, &src);
    assert(icon != NULL);
    assert(src == &font_proggy_body);
    assert(icon != font_glyph(&font_proggy_body, '?'));
    assert(font_advance(&font_proggy_body, 0xE725) > 0);
    assert(draw_and_count(&font_proggy_body, "\xEE\x9C\xA5", 48, 48) > 0);

    /* Terminus alone does not provide Nerd private-use glyphs. */
    src = NULL;
    const struct font_glyph *missing = font_glyph_from(&font_body, 0xE725, &src);
    assert(missing == font_glyph(&font_body, '?'));
    assert(src == &font_body);

    /* Nerd fonts fall back to Terminus for codepoints they lack. */
    src = NULL;
    const struct font_glyph *cyr = font_glyph_from(&font_proggy_body, 0x0416, &src);
    assert(cyr != NULL);
    assert(src == &font_body);
    assert(cyr != font_glyph(&font_body, '?'));

    /* Synthetic bold adds one advance pixel per primary glyph and draws wider. */
    int w_reg = font_text_width(&font_proggy_body, "ABC", -1);
    int w_bold = font_text_width(&font_proggy_body_bold, "ABC", -1);
    assert(w_bold == w_reg + 3);
    assert(draw_and_count(&font_proggy_body_bold, "ABC", 64, 48) >
           draw_and_count(&font_proggy_body, "ABC", 64, 48));
}

static void assert_glyph_row(const struct font *font, uint32_t cp, int row,
                             const unsigned char *expected, size_t len)
{
    const struct font *src = NULL;
    const struct font_glyph *g = font_glyph_from(font, cp, &src);
    assert(g != NULL && src == font);
    assert(g->row_bytes == len);
    assert(row >= 0 && row < g->height);
    const unsigned char *bits = src->bits + g->bits_offset + (size_t)row * g->row_bytes;
    assert(memcmp(bits, expected, len) == 0);
}

static void test_nerd_row_packing(void)
{
    static const unsigned char proggy_body_e[] = {0x1f, 0x80};
    static const unsigned char proggy_heading_e[] = {0x07, 0xf0, 0x00};
    static const unsigned char bigblue_body_e[] = {0x3f, 0xf0};
    static const unsigned char departure_body_e[] = {0x1f, 0x80};
    assert_glyph_row(&font_proggy_body, 'e', 0, proggy_body_e,
                     sizeof(proggy_body_e));
    assert_glyph_row(&font_proggy_heading, 'e', 0, proggy_heading_e,
                     sizeof(proggy_heading_e));
    assert_glyph_row(&font_bigblue_body, 'e', 0, bigblue_body_e,
                     sizeof(bigblue_body_e));
    assert_glyph_row(&font_departure_body, 'e', 0, departure_body_e,
                     sizeof(departure_body_e));
}

static void test_font_family_layout(void)
{
    struct document *doc = doc_create("font family", "navinet://test");
    doc_add_text(doc, BLOCK_H1, STYLE_BODY, "HeadingWord");
    doc_add_text(doc, BLOCK_P, STYLE_BODY, "BodyWord");
    const enum font_family families[] = {
        FONT_FAMILY_TERMINUS,
        FONT_FAMILY_PROGGY_CLEAN,
        FONT_FAMILY_BIGBLUE_TERM,
        FONT_FAMILY_DEPARTURE_MONO,
    };
    for (size_t i = 0; i < sizeof(families) / sizeof(families[0]); i++) {
        const struct layout_fonts *fonts =
            layout_fonts_for_family(TEXT_SIZE_NORMAL, families[i]);
        struct layout l;
        layout_init(&l);
        struct layout_options opts = {
            .text_size = TEXT_SIZE_NORMAL,
            .font_family = families[i],
            .theme = NULL,
        };
        layout_document_opts(doc, 0, 0, 400, &opts, &l);
        const struct draw_op *body = find_text_op(&l, "BodyWord");
        const struct draw_op *head = find_text_op(&l, "HeadingWord");
        assert(body != NULL && body->font == fonts->body);
        assert(head != NULL && head->font == fonts->heading_bold);
        assert(l.height > 0);
        layout_free(&l);
    }
    doc_free(doc);
}

int main(void)
{
    test_utf8_glyph_lookup();
    test_font_families();
    test_nerd_glyph_and_fallback();
    test_nerd_row_packing();
    test_font_family_layout();
    printf("test_font: ok\n");
    return 0;
}
