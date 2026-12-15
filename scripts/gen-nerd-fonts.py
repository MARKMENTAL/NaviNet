#!/usr/bin/env python3
"""Generate 1-bit bitmap C tables from the bundled Nerd Font TTF/OTF files.

Uses Pillow/FreeType at generation time only; the generated C data is committed
so normal builds do not require Pillow. BMP coverage (U+0020..U+FFFF) is
embedded; supplementary-plane Material Design icons (U+F0001..U+F1AF0) are
intentionally omitted to keep the binary compact.
"""

import argparse
import pathlib
import subprocess
import sys

from PIL import ImageFont

FAMILIES = [
    ("font_proggy", "nerd-fonts/ProggyCleanCENerdFont-Regular.ttf"),
    ("font_bigblue", "nerd-fonts/BigBlueTermPlusNerdFont-Regular.ttf"),
    ("font_departure", "nerd-fonts/DepartureMonoNerdFont-Regular.otf"),
]

ROLES = [
    ("small", 16, "font_small", "font_small_bold"),
    ("body", 24, "font_body", "font_body_bold"),
    ("heading", 32, "font_heading", "font_heading_bold"),
]

FIRST = 32
LAST = 255
COUNT = LAST - FIRST + 1
MISSING = 0xFFFF


def codepoints_for(path):
    out = subprocess.check_output(
        ["fc-query", "--format", "%{charset}", str(path)], text=True
    ).strip()
    cps = set()
    for tok in out.split():
        if "-" in tok:
            a, b = (int(x, 16) for x in tok.split("-", 1))
        else:
            a = b = int(tok, 16)
        a = max(a, FIRST)
        b = min(b, 0xFFFF)
        if a <= b:
            for cp in range(a, b + 1):
                if cp != 0x7F:
                    cps.add(cp)
    return sorted(cps)


def pick_size(path, target_line_height):
    best = None
    for size in range(8, 49):
        f = ImageFont.truetype(path, size)
        a, d = f.getmetrics()
        lh = a + d
        key = (abs(lh - target_line_height), 0 if lh >= target_line_height else 1, size)
        if best is None or key < best[0]:
            best = (key, size, a, d)
    return best[1], best[2], best[3]


def rasterize(path, size, cps):
    font = ImageFont.truetype(path, size)
    ascent, descent = font.getmetrics()
    cell_width = max(1, round(font.getlength("M")))
    bits = bytearray()
    entries = []
    cp_to_index = {}
    map_table = [MISSING] * COUNT

    for cp in cps:
        ch = chr(cp)
        try:
            adv = max(1, round(font.getlength(ch)))
        except Exception:
            adv = cell_width
        try:
            mask, off = font.getmask2(ch, mode="1", anchor="ls")
            w, h = mask.size
            pixels = list(mask)
        except Exception:
            w = h = 0
            off = (0, 0)
            pixels = []
        row_bytes = (w + 7) // 8
        xoff = int(off[0])
        yoff = -int(off[1] + h)
        offset = len(bits)
        if w > 0 and h > 0:
            for y in range(h):
                base = y * w
                for bi in range(row_bytes):
                    shift = bi * 8
                    byte = 0
                    for x in range(shift, min(shift + 8, w)):
                        if pixels[base + x]:
                            byte |= 0x80 >> (x - shift)
                    bits.append(byte)
            # Self-check: unpack each packed row and compare with Pillow's mask.
            for y in range(h):
                base = y * w
                for bi in range(row_bytes):
                    byte = bits[offset + y * row_bytes + bi]
                    for x in range(bi * 8, min(bi * 8 + 8, w)):
                        packed = bool(byte & (0x80 >> (x - bi * 8)))
                        if packed != bool(pixels[base + x]):
                            raise SystemExit(
                                "glyph packing mismatch for U+%04X at %d,%d" % (cp, x, y)
                            )
        idx = len(entries)
        cp_to_index[cp] = idx
        entries.append((offset, row_bytes, w, h, xoff, yoff, adv))
        if FIRST <= cp <= LAST:
            map_table[cp - FIRST] = idx

    ranges = []
    for cp in cps:
        if cp <= LAST:
            continue
        idx = cp_to_index[cp]
        if (
            ranges
            and cp == ranges[-1][1] + 1
            and idx == ranges[-1][2] + (cp - ranges[-1][0])
        ):
            ranges[-1][1] = cp
        else:
            ranges.append([cp, cp, idx])

    return {
        "pixel_size": size,
        "ascent": ascent,
        "descent": descent,
        "cell_width": cell_width,
        "bits": bits,
        "entries": entries,
        "map": map_table,
        "ranges": ranges,
    }


def emit_face_data(out, name, data, source):
    out.write(f"/* {name}: generated from {source} (BMP U+0020..U+FFFF only) */\n")
    out.write(f"static const unsigned char {name}_bits[] = {{\n")
    bits = data["bits"]
    for i in range(0, len(bits), 16):
        out.write("    " + ",".join(f"0x{b:02x}" for b in bits[i : i + 16]) + ",\n")
    out.write("};\n\n")
    out.write(f"static const struct font_glyph {name}_glyphs[] = {{\n")
    for (offset, row_bytes, w, h, xoff, yoff, adv) in data["entries"]:
        out.write(
            "    {%d,%d,%d,%d,%d,%d,%d},\n"
            % (offset, row_bytes, w, h, xoff, yoff, adv)
        )
    out.write("};\n\n")
    out.write(f"static const uint16_t {name}_map[{COUNT}] = {{\n")
    for i in range(0, COUNT, 16):
        out.write(
            "    "
            + ",".join("0x%04x" % v for v in data["map"][i : i + 16])
            + ",\n"
        )
    out.write("};\n\n")
    ranges = data["ranges"]
    if ranges:
        out.write(f"static const struct font_range {name}_ranges[] = {{\n")
        for first, last, base in ranges:
            out.write(f"    {{{first},{last},{base}}},\n")
        out.write("};\n\n")


def emit_font_structs(out, base_name, bold_name, data, fallback_base, fallback_bold):
    for sym, fb, synth in (
        (base_name, fallback_base, "false"),
        (bold_name, fallback_bold, "true"),
    ):
        out.write(
            "const struct font %s = {\n"
            '    .name = "%s",\n'
            "    .pixel_size = %d,\n"
            "    .ascent = %d,\n"
            "    .descent = %d,\n"
            "    .line_height = %d,\n"
            "    .cell_width = %d,\n"
            "    .glyphs = %s_glyphs,\n"
            "    .nglyphs = %d,\n"
            "    .bits = %s_bits,\n"
            "    .map = %s_map,\n"
            "    .ranges = %s,\n"
            "    .nranges = %d,\n"
            "    .fallback = &%s,\n"
            "    .synthetic_bold = %s,\n"
            "};\n\n"
            % (
                sym,
                sym,
                data["pixel_size"],
                data["ascent"],
                data["descent"],
                data["ascent"] + data["descent"],
                data["cell_width"],
                base_name,
                len(data["entries"]),
                base_name,
                base_name,
                (base_name + "_ranges") if data["ranges"] else "NULL",
                len(data["ranges"]),
                fb,
                synth,
            )
        )


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    ap.add_argument("--out", default="src/text/nerd_fonts_data.c")
    args = ap.parse_args()
    root = pathlib.Path(args.root)
    out_path = root / args.out
    out_path.parent.mkdir(parents=True, exist_ok=True)

    with out_path.open("w") as out:
        out.write(
            "/* Generated by scripts/gen-nerd-fonts.py -- do not edit.\n"
            " * Nerd Fonts 3.x bitmap faces for NaviNet (BMP codepoints only).\n"
            " * ProggyClean CE, BigBlueTermPlus, DepartureMono.\n"
            " */\n"
            "#include \"text/font.h\"\n\n"
        )
        for prefix, relpath in FAMILIES:
            path = root / relpath
            if not path.exists():
                raise SystemExit(f"missing font: {path}")
            cps = codepoints_for(path)
            print(f"{prefix}: {len(cps)} BMP codepoints from {relpath}")
            for role, target, term_base, term_bold in ROLES:
                size, ascent, descent = pick_size(path, target)
                print(
                    f"  {role}: pixel_size={size} ascent={ascent} descent={descent}"
                )
                data = rasterize(path, size, cps)
                base_name = f"{prefix}_{role}"
                bold_name = f"{base_name}_bold"
                emit_face_data(out, base_name, data, pathlib.Path(relpath).name)
                emit_font_structs(
                    out, base_name, bold_name, data, term_base, term_bold
                )
    print(f"wrote {out_path}")


if __name__ == "__main__":
    main()
