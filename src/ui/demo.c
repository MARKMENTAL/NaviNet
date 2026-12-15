#include "ui/demo.h"

#include "platform/log.h"

#include <stddef.h>

static void add(struct document *doc, enum block_kind kind, enum text_style style,
                const char *text)
{
    doc_add_text(doc, kind, style, text);
}

struct document *demo_document(void)
{
    struct document *doc = doc_create("NaviNet - Start", "navinet://start");
    if (doc == NULL) {
        log_error("cannot allocate demo document");
        return NULL;
    }

    add(doc, BLOCK_H1, STYLE_BODY, "Welcome to NaviNet");
    add(doc, BLOCK_CENTER, STYLE_MUTED,
        "A small HTML 3.2 browser for the Miyoo Mini Plus");
    doc_add_block(doc, BLOCK_HR);

    struct block *b = doc_add_block(doc, BLOCK_P);
    block_add_run(b, "NaviNet is a from-scratch C browser for OnionOS. It targets the retro web: "
                     "readable pages, simple markup, and no JavaScript. The ", STYLE_BODY);
    block_add_run(b, "Terminus bitmap fonts,", STYLE_BOLD);
    block_add_run(b, " wrapped text layout, scrollable viewport, HTTPS client and on-screen "
                     "keyboard are all in place.", STYLE_BODY);

    add(doc, BLOCK_H2, STYLE_BODY, "What works now");
    add(doc, BLOCK_LIST, STYLE_BODY, "Gumbo HTML5 parsing with real block/inline layout");
    add(doc, BLOCK_LIST, STYLE_BODY, "Clickable links with hover targets; B back, SELECT+B forward");
    add(doc, BLOCK_LIST, STYLE_BODY, "Body/font colors, links, headings, lists, pre blocks and rules");
    add(doc, BLOCK_LIST, STYLE_BODY, "HTTPS with bundled CA roots and TLS 1.2 / TLS 1.3");
    add(doc, BLOCK_LIST, STYLE_BODY, "HTTP/1.1 with redirects, chunked bodies and timeouts");
    add(doc, BLOCK_LIST, STYLE_BODY, "URL bar and on-screen keyboard (press Y)");
    add(doc, BLOCK_LIST, STYLE_BODY, "HTML-to-text reader: headings, paragraphs, lists, links, pre blocks");
    add(doc, BLOCK_LIST, STYLE_BODY, "Latin-1 / Windows-1252 fallback, HTML entities, UTF-8 glyphs");
    add(doc, BLOCK_LIST, STYLE_BODY, "Framebuffer output at 640x480 with the 180-degree panel rotation");
    add(doc, BLOCK_LIST, STYLE_BODY, "Scrolling viewport, scrollbar, pointer and edge scrolling");
    add(doc, BLOCK_LIST, STYLE_BODY, "UTF-8 decoding with Latin-1 glyphs: café, naïve, 180°, 640×480");

    add(doc, BLOCK_H2, STYLE_BODY, "Typography");
    add(doc, BLOCK_P, STYLE_BODY,
        "Body text uses the 12x24 face, which gives about 52 columns across the content "
        "area. Small text uses 8x16 for captions and pre blocks, and headings use the same "
        "faces with more leading and margin.");
    b = doc_add_block(doc, BLOCK_P);
    block_add_run(b, "This sentence is small: ", STYLE_BODY);
    block_add_run(b, "the quick brown fox jumps over the lazy dog.", STYLE_SMALL);
    block_add_run(b, " Mixed sizes on one line share a baseline.", STYLE_BODY);
    b = doc_add_block(doc, BLOCK_P);
    block_add_run(b, "Bold text", STYLE_BOLD);
    block_add_run(b, " uses a real Terminus bold face. ", STYLE_BODY);
    block_add_run(b, "Links are blue and underlined", STYLE_LINK);
    block_add_run(b, ", and ", STYLE_BODY);
    block_add_run(b, "muted text", STYLE_MUTED);
    block_add_run(b, " is used for captions.", STYLE_BODY);

    add(doc, BLOCK_H2, STYLE_BODY, "A long paragraph");
    add(doc, BLOCK_P, STYLE_BODY,
        "The Miyoo Mini Plus has a dual-core Cortex-A7 and about 100 MB of RAM, so every "
        "byte and every pixel counts. NaviNet keeps a single logical backbuffer, draws only "
        "the visible slice of the page, and avoids allocating per frame. Text is rendered "
        "from 1-bit glyph bitmaps rather than a font rasterizer, which keeps scrolling "
        "cheap and the output crisp on the 640x480 panel.");
    add(doc, BLOCK_P, STYLE_BODY,
        "The line breaker collapses runs of spaces, wraps at word boundaries, and breaks "
        "over-long words at glyph boundaries. Each line records the ascent and descent of "
        "its runs, so small and bold text can share a baseline. A vertical scroll offset "
        "moves the display list past the viewport without re-laying out the page.");

    add(doc, BLOCK_H2, STYLE_BODY, "Preformatted text");
    add(doc, BLOCK_P, STYLE_MUTED,
        "Pre blocks keep spaces and newlines and use the small face:");
    add(doc, BLOCK_PRE, STYLE_CODE,
        "GET / HTTP/1.1\n"
        "Host: example.com\n"
        "User-Agent: NaviNet/0.1\n"
        "\n"
        "HTTP/1.1 200 OK\n"
        "Content-Type: text/html; charset=utf-8\n"
        "\n"
        "<html><body><h1>Hello, retro web</h1></body></html>");

    add(doc, BLOCK_H2, STYLE_BODY, "Links");
    b = doc_add_block(doc, BLOCK_P);
    block_add_styled_run(b, "example.com", STYLE_LINK, 0, true, "https://example.com/");
    block_add_run(b, " · ", STYLE_BODY);
    block_add_styled_run(b, "info.cern.ch", STYLE_LINK, 0, true,
                         "http://info.cern.ch/hypertext/WWW/TheProject.html");
    block_add_run(b, " · ", STYLE_BODY);
    block_add_styled_run(b, "news.ycombinator.com", STYLE_LINK, 0, true,
                         "https://news.ycombinator.com/");
    block_add_run(b, " · ", STYLE_BODY);
    block_add_styled_run(b, "wiby.me", STYLE_LINK, 0, true, "https://wiby.me/");
    add(doc, BLOCK_P, STYLE_MUTED,
        "Point at a link to see its target; press A to open it. B goes back, SELECT+B goes forward.");

    add(doc, BLOCK_H2, STYLE_BODY, "Next steps");
    add(doc, BLOCK_LIST, STYLE_BODY, "M4: images, tables, forms, bookmarks and the start page");
    add(doc, BLOCK_LIST, STYLE_BODY, "M5: dirty-rect rendering, smaller TLS build, polish");
    doc_add_block(doc, BLOCK_HR);
    add(doc, BLOCK_CENTER, STYLE_MUTED,
        "NaviNet M3 · 640×480 · Terminus 4.49.1");

    return doc;
}
