#!/usr/bin/env python3
"""Generate compact C bitmap fonts from Terminus BDF files.

Only the Latin-1 range (U+0020..U+00FF) is embedded for now. The generated
file is committed so normal builds do not need the BDF sources; run
scripts/fetch-fonts.sh to refresh it.
"""

import argparse
import pathlib
import re
import sys

FONTS = [
    ("font_small", "ter-u16n.bdf"),
    ("font_small_bold", "ter-u16b.bdf"),
    ("font_body", "ter-u24n.bdf"),
    ("font_body_bold", "ter-u24b.bdf"),
    ("font_heading", "ter-u32n.bdf"),
    ("font_heading_bold", "ter-u32b.bdf"),
]

FIRST = 32
LAST = 255
COUNT = LAST - FIRST + 1
MISSING = 0xFFFF


class Glyph:
    def __init__(self, cp, advance, width, height, xoff, yoff, rows):
        self.cp = cp
        self.advance = advance
        self.width = width
        self.height = height
        self.xoff = xoff
        self.yoff = yoff
        self.rows = rows  # list of bytearrays, one per pixel row
        self.row_bytes = (width + 7) // 8


def parse_bdf(path):
    text = pathlib.Path(path).read_text(errors="replace").splitlines()
    ascent = descent = pixel_size = 0
    cell_width = 0
    glyphs = {}
    cur = {}
    in_bitmap = False
    bitmap_rows = []

    for line in text:
        if in_bitmap:
            if line.startswith("ENDCHAR"):
                in_bitmap = False
                g = Glyph(
                    cur["encoding"],
                    cur.get("dwidth", cell_width),
                    cur.get("bbx_w", 0),
                    cur.get("bbx_h", 0),
                    cur.get("bbx_x", 0),
                    cur.get("bbx_y", 0),
                    bitmap_rows,
                )
                if FIRST <= g.cp <= LAST and g.cp not in glyphs:
                    glyphs[g.cp] = g
                cur = {}
                bitmap_rows = []
                continue
            if line.startswith("ENDCHAR") or not line.strip():
                continue
            # BDF bitmap rows are exactly row_bytes bytes, MSB first.
            raw = bytes.fromhex(line.strip())
            bitmap_rows.append(bytearray(raw))
            continue

        if line.startswith("FONT_ASCENT"):
            ascent = int(line.split()[1])
        elif line.startswith("FONT_DESCENT"):
            descent = int(line.split()[1])
        elif line.startswith("PIXEL_SIZE"):
            pixel_size = int(line.split()[1])
        elif line.startswith("FONTBOUNDINGBOX"):
            parts = line.split()
            cell_width = int(parts[1])
        elif line.startswith("STARTCHAR"):
            cur = {}
        elif line.startswith("ENCODING"):
            cur["encoding"] = int(line.split()[1])
        elif line.startswith("DWIDTH"):
            cur["dwidth"] = int(line.split()[1])
        elif line.startswith("BBX"):
            parts = line.split()
            cur["bbx_w"] = int(parts[1])
            cur["bbx_h"] = int(parts[2])
            cur["bbx_x"] = int(parts[3])
            cur["bbx_y"] = int(parts[4])
        elif line.startswith("BITMAP"):
            in_bitmap = True
            bitmap_rows = []

    if not glyphs:
        raise SystemExit(f"no glyphs parsed from {path}")
    # Terminus glyphs are fixed-width; use the advance of a common glyph.
    if cell_width == 0:
        cell_width = glyphs.get(ord("A")).advance if ord("A") in glyphs else 8
    return {
        "ascent": ascent,
        "descent": descent,
        "pixel_size": pixel_size or (ascent + descent),
        "cell_width": cell_width,
        "glyphs": glyphs,
    }


def emit_font(out, name, data):
    glyphs = data["glyphs"]
    bits = bytearray()
    entries = []
    lookup = [MISSING] * COUNT
    for i, cp in enumerate(range(FIRST, LAST + 1)):
        g = glyphs.get(cp)
        if g is None:
            continue
        offset = len(bits)
        for row in g.rows:
            # Pad/trim each row to the expected row size.
            row = bytes(row[: g.row_bytes]).ljust(g.row_bytes, b"\0")
            bits.extend(row)
        lookup[i] = len(entries)
        entries.append(
            (offset, g.row_bytes, g.width, g.height, g.xoff, g.yoff, g.advance)
        )

    out.write(f"/* {name}: generated from Terminus 4.49.1 (SIL OFL 1.1) */\n")
    out.write("static const unsigned char {}_bits[] = {{\n".format(name))
    for i in range(0, len(bits), 16):
        out.write("    " + ",".join(f"0x{b:02x}" for b in bits[i : i + 16]) + ",\n")
    out.write("};\n\n")

    out.write(f"static const struct font_glyph {name}_glyphs[] = {{\n")
    for (offset, row_bytes, width, height, xoff, yoff, advance) in entries:
        out.write(
            "    {%d,%d,%d,%d,%d,%d,%d},\n"
            % (offset, row_bytes, width, height, xoff, yoff, advance)
        )
    out.write("};\n\n")

    out.write(f"static const uint16_t {name}_map[{COUNT}] = {{\n")
    for i in range(0, COUNT, 16):
        out.write(
            "    "
            + ",".join(
                "0x%04x" % v for v in lookup[i : i + 16]
            )
            + ",\n"
        )
    out.write("};\n\n")

    out.write(
        "const struct font %s = {\n"
        '    "%s",\n'
        "    %d, %d, %d, %d, %d,\n"
        "    %s_glyphs, %d, %s_bits,\n"
        "    %s_map,\n"
        "};\n\n"
        % (
            name,
            name,
            data["pixel_size"],
            data["ascent"],
            data["descent"],
            data["ascent"] + data["descent"],
            data["cell_width"],
            name,
            len(entries),
            name,
            name,
        )
    )


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bdf-dir", required=True)
    ap.add_argument("--out", required=True)
    args = ap.parse_args()

    bdf_dir = pathlib.Path(args.bdf_dir)
    out_path = pathlib.Path(args.out)
    out_path.parent.mkdir(parents=True, exist_ok=True)

    with out_path.open("w") as out:
        out.write(
            "/* Generated by scripts/gen-fonts.py -- do not edit.\n"
            " * Terminus 4.49.1, Copyright (C) 2020 Dimitar Toshkov Zhekov,\n"
            " * licensed under the SIL Open Font License 1.1.\n"
            " * Only U+0020..U+00FF are embedded. */\n"
            "#include \"text/font.h\"\n\n"
        )
        for name, filename in FONTS:
            path = bdf_dir / filename
            if not path.exists():
                raise SystemExit(f"missing BDF: {path}")
            data = parse_bdf(path)
            emit_font(out, name, data)
            print(f"{name}: {len(data['glyphs'])} glyphs from {filename}")

    print(f"wrote {out_path}")


if __name__ == "__main__":
    main()
