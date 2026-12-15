#ifndef NAVINET_UI_THEME_H
#define NAVINET_UI_THEME_H

#include <stdbool.h>
#include <stdint.h>

/* Default palette values (used by the built-in Default theme and tests). */
#define THEME_PAGE_BG 0x00faf9f4u
#define THEME_TEXT 0x001a1f24u
#define THEME_MUTED 0x005b6672u
#define THEME_LINK 0x001a4fb5u
#define THEME_ACCENT 0x00237a8cu
#define THEME_RULE 0x00c9d2d8u
#define THEME_PRE_BG 0x00eef1f4u
#define THEME_PRE_BORDER 0x00d4dde3u

#define THEME_CHROME_BG 0x00101f2eu
#define THEME_CHROME_BG2 0x00192e42u
#define THEME_CHROME_TEXT 0x00eaf2f7u
#define THEME_CHROME_DIM 0x008aa3b8u
#define THEME_CHROME_ACCENT 0x0033c3d8u
#define THEME_FIELD_BG 0x00081422u
#define THEME_FIELD_BORDER 0x00324c63u
#define THEME_SCROLL_TRACK 0x00d8dfe4u
#define THEME_SCROLL_THUMB 0x009aa8b3u

struct ui_theme {
    const char *name;
    bool override_page_colors;

    uint32_t page_bg;
    uint32_t text;
    uint32_t muted;
    uint32_t link;
    uint32_t accent;
    uint32_t rule;
    uint32_t pre_bg;
    uint32_t pre_border;

    uint32_t chrome_bg;
    uint32_t chrome_bg2;
    uint32_t chrome_text;
    uint32_t chrome_dim;
    uint32_t chrome_accent;
    uint32_t field_bg;
    uint32_t field_border;
    uint32_t scroll_track;
    uint32_t scroll_thumb;

    uint32_t control_bg;
    uint32_t control_border;
    uint32_t control_fg;
    uint32_t control_disabled_bg;
    uint32_t control_disabled_border;
    uint32_t control_disabled_fg;
    uint32_t control_check_bg;
    uint32_t control_check_fill;
    uint32_t control_disabled_check_fill;
    uint32_t button_bg;
    uint32_t button_border;
    uint32_t button_fg;

    uint32_t osk_bg;
    uint32_t osk_key_bg;
    uint32_t osk_key_border;
    uint32_t osk_key_fg;
    uint32_t osk_selected_fg;
};

extern const struct ui_theme navinet_named_themes[];
extern const int navinet_named_theme_count;

const struct ui_theme *ui_theme_default(void);
int ui_theme_count(void);
const struct ui_theme *ui_theme_at(int index);
int ui_theme_find(const char *name);
const char *ui_theme_name(int index);

#endif
