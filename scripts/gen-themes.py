#!/usr/bin/env python3
"""Generate src/ui/themes_data.c from themes.toml."""

import argparse
import pathlib
import tomllib


def parse_hex(s):
    s = s.strip().lstrip("#")
    if len(s) != 6:
        raise ValueError(f"invalid color {s!r}")
    return int(s, 16)


def ch(c):
    return (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF


def pack(r, g, b):
    return ((r & 0xFF) << 16) | ((g & 0xFF) << 8) | (b & 0xFF)


def mix(a, b, t):
    ar, ag, ab = ch(a)
    br, bg, bb = ch(b)
    return pack(
        round(ar + (br - ar) * t),
        round(ag + (bg - ag) * t),
        round(ab + (bb - ab) * t),
    )


def lum(c):
    r, g, b = [v / 255.0 for v in ch(c)]
    def lin(v):
        return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4
    return 0.2126 * lin(r) + 0.7152 * lin(g) + 0.0722 * lin(b)


def contrast(a, b):
    la, lb = lum(a), lum(b)
    if la < lb:
        la, lb = lb, la
    return (la + 0.05) / (lb + 0.05)


def best_contrast(bg, candidates):
    return max(candidates, key=lambda c: contrast(bg, c))


def choose_color(bg, preferred, fallbacks, min_ratio=3.0):
    if contrast(bg, preferred) >= min_ratio:
        return preferred
    for c in fallbacks:
        if contrast(bg, c) >= min_ratio:
            return c
    return best_contrast(bg, [preferred] + list(fallbacks))


def derive(name, spec):
    fg = parse_hex(spec["foreground"])
    bg = parse_hex(spec["background"])
    normal = [parse_hex(x) for x in spec["normal"]]
    bright = [parse_hex(x) for x in spec["bright"]]
    if len(normal) != 8 or len(bright) != 8:
        raise ValueError(f"{name}: normal/bright must have 8 entries")
    ansi = normal + bright

    link = choose_color(bg, normal[4], [bright[4], normal[6], bright[6], fg])
    accent = choose_color(bg, normal[6], [bright[6], bright[4], normal[4], fg])
    if accent == link:
        accent = choose_color(bg, normal[2], [bright[2], normal[5], bright[5], fg])
    muted = mix(bg, fg, 0.62)
    rule = mix(bg, fg, 0.25)
    pre_bg = mix(bg, fg, 0.07)
    pre_border = mix(bg, fg, 0.28)

    # Chrome uses ANSI black/white semantics, nudged if identical to the page.
    chrome_bg = normal[0]
    if abs(lum(chrome_bg) - lum(bg)) < 0.03 and contrast(chrome_bg, bg) < 1.15:
        chrome_bg = mix(bg, fg, 0.16)
    chrome_text = choose_color(
        chrome_bg,
        bright[7],
        [fg, normal[7], bright[0], 0xFFFFFF, 0x000000],
        min_ratio=4.5,
    )
    chrome_bg2 = mix(chrome_bg, chrome_text, 0.18)
    chrome_dim = mix(chrome_bg, chrome_text, 0.52)
    chrome_accent = choose_color(
        chrome_bg,
        bright[4],
        [normal[6], bright[6], normal[4], bright[5], normal[5], chrome_text],
    )
    field_bg = mix(chrome_bg, 0x000000, 0.20)
    field_border = mix(chrome_bg, chrome_text, 0.35)

    scroll_track = mix(bg, fg, 0.18)
    scroll_thumb = mix(bg, fg, 0.42)

    control_bg = pre_bg
    control_border = mix(bg, fg, 0.40)
    control_fg = fg
    control_disabled_bg = mix(bg, fg, 0.11)
    control_disabled_border = mix(bg, fg, 0.24)
    control_disabled_fg = mix(bg, fg, 0.45)
    control_check_bg = mix(bg, fg, 0.12)
    control_check_fill = accent
    control_disabled_check_fill = mix(accent, bg, 0.55)
    button_bg = mix(bg, fg, 0.12)
    button_border = mix(bg, fg, 0.38)
    button_fg = fg
    osk_bg = chrome_bg
    osk_key_bg = mix(chrome_bg, chrome_text, 0.10)
    osk_key_border = mix(chrome_bg, chrome_text, 0.30)
    osk_key_fg = chrome_text
    osk_selected_fg = best_contrast(chrome_accent, [0x000000, 0xFFFFFF, chrome_bg])

    return {
        "name": name,
        "override": True,
        "page_bg": bg,
        "text": fg,
        "muted": muted,
        "link": link,
        "accent": accent,
        "rule": rule,
        "pre_bg": pre_bg,
        "pre_border": pre_border,
        "chrome_bg": chrome_bg,
        "chrome_bg2": chrome_bg2,
        "chrome_text": chrome_text,
        "chrome_dim": chrome_dim,
        "chrome_accent": chrome_accent,
        "field_bg": field_bg,
        "field_border": field_border,
        "scroll_track": scroll_track,
        "scroll_thumb": scroll_thumb,
        "control_bg": control_bg,
        "control_border": control_border,
        "control_fg": control_fg,
        "control_disabled_bg": control_disabled_bg,
        "control_disabled_border": control_disabled_border,
        "control_disabled_fg": control_disabled_fg,
        "control_check_bg": control_check_bg,
        "control_check_fill": control_check_fill,
        "control_disabled_check_fill": control_disabled_check_fill,
        "button_bg": button_bg,
        "button_border": button_border,
        "button_fg": button_fg,
        "osk_bg": osk_bg,
        "osk_key_bg": osk_key_bg,
        "osk_key_border": osk_key_border,
        "osk_key_fg": osk_key_fg,
        "osk_selected_fg": osk_selected_fg,
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--toml", default="themes.toml")
    ap.add_argument("--out", default="src/ui/themes_data.c")
    args = ap.parse_args()
    data = tomllib.loads(pathlib.Path(args.toml).read_text())
    out_path = pathlib.Path(args.out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    themes = [derive(name, spec) for name, spec in data.items()]
    fields = [
        "page_bg", "text", "muted", "link", "accent", "rule", "pre_bg", "pre_border",
        "chrome_bg", "chrome_bg2", "chrome_text", "chrome_dim", "chrome_accent",
        "field_bg", "field_border", "scroll_track", "scroll_thumb",
        "control_bg", "control_border", "control_fg",
        "control_disabled_bg", "control_disabled_border", "control_disabled_fg",
        "control_check_bg", "control_check_fill", "control_disabled_check_fill",
        "button_bg", "button_border", "button_fg",
        "osk_bg", "osk_key_bg", "osk_key_border", "osk_key_fg", "osk_selected_fg",
    ]
    with out_path.open("w") as out:
        out.write(
            "/* Generated by scripts/gen-themes.py from themes.toml -- do not edit. */\n"
            '#include "ui/theme.h"\n\n'
            "const struct ui_theme navinet_named_themes[] = {\n"
        )
        for t in themes:
            out.write("    {\n")
            out.write(f'        .name = "{t["name"]}",\n')
            out.write("        .override_page_colors = true,\n")
            for f in fields:
                out.write(f"        .{f} = 0x{t[f]:06x}u,\n")
            out.write("    },\n")
        out.write("};\n\n")
        out.write(f"const int navinet_named_theme_count = {len(themes)};\n")
    print(f"wrote {out_path} ({len(themes)} themes)")


if __name__ == "__main__":
    main()
