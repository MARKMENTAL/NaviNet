#include "platform/dmfm.h"
#include "canvas/canvas.h"
#include "text/font.h"
#include "text/utf8.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void)
{
    const char *s = "Aé";
    const char *p = s;
    assert(utf8_decode(&p) == 'A');
    assert(utf8_decode(&p) == 0xE9);
    assert(utf8_decode(&p) == 0);
    assert(utf8_length(s) == 2);

    const char *bad = "\xC3\x28";
    p = bad;
    assert(utf8_decode(&p) == 0xFFFD);
    assert(utf8_decode(&p) == '(');
    assert(utf8_length("") == 0);

    const struct font_glyph *e_acute = font_glyph(&font_body, 0xE9);
    assert(e_acute != NULL);
    const struct font_glyph *question = font_glyph(&font_body, '?');
    assert(question != NULL);
    assert(font_glyph(&font_body, 0x2603) == question);
    assert(font_advance(&font_body, 'A') == font_body.cell_width);
    assert(font_text_width(&font_body, "abc", -1) == 3 * font_body.cell_width);
    assert(font_text_width(&font_body, "abc", 2) == 2 * font_body.cell_width);

    /* Drawing a glyph must light some pixels, and clipping must suppress them. */
    uint32_t *pixels = dmfm_calloc(640 * 480, sizeof(uint32_t));
    assert(pixels != NULL);
    struct canvas c;
    canvas_init(&c, pixels, 640, 480);
    canvas_clear(&c, 0);
    int end = font_draw_text(&c, &font_body, 10, 10 + font_body.ascent, "A", -1, 0xFFFFFFu);
    assert(end == 10 + font_advance(&font_body, 'A'));
    int lit = 0;
    for (int i = 0; i < 640 * 480; i++) {
        if (pixels[i] != 0) {
            lit++;
        }
    }
    assert(lit > 20);

    canvas_clear(&c, 0);
    canvas_set_clip(&c, 0, 0, 5, 5);
    font_draw_text(&c, &font_body, 10, 10 + font_body.ascent, "A", -1, 0xFFFFFFu);
    for (int i = 0; i < 640 * 480; i++) {
        assert(pixels[i] == 0);
    }
    canvas_reset_clip(&c);
    DMFM_FREE(pixels);

    /* All six faces must have valid metrics. */
    const struct font *fonts[] = {
        &font_small, &font_small_bold, &font_body,
        &font_body_bold, &font_heading, &font_heading_bold,
    };
    for (size_t i = 0; i < sizeof(fonts) / sizeof(fonts[0]); i++) {
        assert(fonts[i]->ascent > 0);
        assert(fonts[i]->descent > 0);
        assert(fonts[i]->line_height == fonts[i]->ascent + fonts[i]->descent);
        assert(fonts[i]->map != NULL);
        assert(fonts[i]->nglyphs > 180);
    }

    printf("test_text: ok\n");
    return 0;
}
