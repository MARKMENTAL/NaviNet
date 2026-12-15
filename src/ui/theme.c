#include "ui/theme.h"

#include <string.h>

static const struct ui_theme default_theme = {
    .name = "Default",
    .override_page_colors = false,
    .page_bg = THEME_PAGE_BG,
    .text = THEME_TEXT,
    .muted = THEME_MUTED,
    .link = THEME_LINK,
    .accent = THEME_ACCENT,
    .rule = THEME_RULE,
    .pre_bg = THEME_PRE_BG,
    .pre_border = THEME_PRE_BORDER,
    .chrome_bg = THEME_CHROME_BG,
    .chrome_bg2 = THEME_CHROME_BG2,
    .chrome_text = THEME_CHROME_TEXT,
    .chrome_dim = THEME_CHROME_DIM,
    .chrome_accent = THEME_CHROME_ACCENT,
    .field_bg = THEME_FIELD_BG,
    .field_border = THEME_FIELD_BORDER,
    .scroll_track = THEME_SCROLL_TRACK,
    .scroll_thumb = THEME_SCROLL_THUMB,
    .control_bg = 0x00f7f9fbu,
    .control_border = 0x00838f99u,
    .control_fg = THEME_TEXT,
    .control_disabled_bg = 0x00e4e8ebu,
    .control_disabled_border = 0x00c0c8ceu,
    .control_disabled_fg = 0x008e98a1u,
    .control_check_bg = 0x00ffffffu,
    .control_check_fill = THEME_ACCENT,
    .control_disabled_check_fill = 0x008b98a3u,
    .button_bg = 0x00dde4e9u,
    .button_border = 0x00838f99u,
    .button_fg = THEME_TEXT,
    .osk_bg = 0x000b1a28u,
    .osk_key_bg = 0x001b3347u,
    .osk_key_border = 0x00304c63u,
    .osk_key_fg = THEME_CHROME_TEXT,
    .osk_selected_fg = 0x000b1a28u,
};

const struct ui_theme *ui_theme_default(void)
{
    return &default_theme;
}

int ui_theme_count(void)
{
    return 1 + navinet_named_theme_count;
}

const struct ui_theme *ui_theme_at(int index)
{
    if (index <= 0) {
        return &default_theme;
    }
    if (index <= navinet_named_theme_count) {
        return &navinet_named_themes[index - 1];
    }
    return &default_theme;
}

int ui_theme_find(const char *name)
{
    if (name == NULL || name[0] == '\0' || strcmp(name, "Default") == 0) {
        return 0;
    }
    for (int i = 0; i < navinet_named_theme_count; i++) {
        if (strcmp(navinet_named_themes[i].name, name) == 0) {
            return i + 1;
        }
    }
    return 0;
}

const char *ui_theme_name(int index)
{
    return ui_theme_at(index)->name;
}
