#include "html/color.h"

#include <ctype.h>
#include <string.h>

struct named_color {
    const char *name;
    uint32_t rgb;
};

static const struct named_color named_colors[] = {
    {"black", 0x000000u},   {"silver", 0xc0c0c0u},  {"gray", 0x808080u},
    {"grey", 0x808080u},    {"white", 0xffffffu},   {"maroon", 0x800000u},
    {"red", 0xff0000u},     {"purple", 0x800080u},  {"fuchsia", 0xff00ffu},
    {"magenta", 0xff00ffu}, {"green", 0x008000u},   {"lime", 0x00ff00u},
    {"olive", 0x808000u},   {"yellow", 0xffff00u},  {"navy", 0x000080u},
    {"blue", 0x0000ffu},    {"teal", 0x008080u},    {"aqua", 0x00ffffu},
    {"cyan", 0x00ffffu},    {"orange", 0xffa500u},  {"brown", 0xa52a2au},
    {"pink", 0xffc0cbu},    {"gold", 0xffd700u},    {"darkblue", 0x00008bu},
    {"darkgreen", 0x006400u}, {"darkred", 0x8b0000u}, {"lightgray", 0xd3d3d3u},
    {"lightgrey", 0xd3d3d3u}, {"lightblue", 0xadd8e6u}, {"lightgreen", 0x90ee90u},
};

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

bool html_parse_color(const char *value, uint32_t *out)
{
    if (value == NULL || out == NULL) {
        return false;
    }
    while (*value == ' ' || *value == '\t' || *value == '\r' || *value == '\n') {
        value++;
    }
    size_t len = strlen(value);
    while (len > 0 && (value[len - 1] == ' ' || value[len - 1] == '\t' ||
                       value[len - 1] == '\r' || value[len - 1] == '\n')) {
        len--;
    }
    if (len == 0) {
        return false;
    }

    if (value[0] == '#') {
        value++;
        len--;
    }

    if (len == 6 || len == 3) {
        uint32_t rgb = 0;
        bool ok = true;
        for (size_t i = 0; i < len; i++) {
            int h = hex_value(value[i]);
            if (h < 0) {
                ok = false;
                break;
            }
            if (len == 6) {
                rgb = (rgb << 4) | (uint32_t)h;
            } else {
                rgb = (rgb << 8) | (uint32_t)(h * 17);
            }
        }
        if (ok) {
            *out = rgb;
            return true;
        }
    }

    for (size_t i = 0; i < sizeof(named_colors) / sizeof(named_colors[0]); i++) {
        const char *name = named_colors[i].name;
        if (strlen(name) == len) {
            bool match = true;
            for (size_t k = 0; k < len; k++) {
                if (tolower((unsigned char)value[k]) != name[k]) {
                    match = false;
                    break;
                }
            }
            if (match) {
                *out = named_colors[i].rgb;
                return true;
            }
        }
    }
    return false;
}
