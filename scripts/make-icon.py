#!/usr/bin/env python3
"""Generate the NaviNet launcher icon (74x74, transparent, pixel-art grid).

Draws on a 37x37 logical pixel canvas and scales 2x with nearest-neighbour so
the launcher icon keeps a crisp late-90s pixel-art look.

Variants:
  sunset  - Beacon: Sunset Brass (default; chosen NaviNet icon)
  neon    - Beacon: Neon Tide
  marble  - Beacon: Marble Dusk
  horizon - Netscape-inspired big N over a starfield and curved sea/space horizon
  compass - nautical compass rose and chart lines behind a blocky N
  beacon  - original framed retro badge with a bright navigation star
"""

import argparse
import math
import random
from PIL import Image, ImageDraw

GRID = 37
SIZE = 74
DEFAULT_VARIANT = "sunset"
VARIANTS = ("horizon", "compass", "beacon", "sunset", "neon", "marble")

# Limited late-90s space/sea palette.
SPACE0 = (2, 5, 12, 255)
SPACE1 = (7, 12, 26, 255)
NAVY = (10, 23, 48, 255)
NAVY_DIM = (16, 38, 72, 255)
BLUE_DIM = (19, 52, 118, 255)
BLUE = (28, 90, 185, 255)
CYAN = (66, 220, 224, 255)
CYAN_DIM = (32, 138, 158, 255)
TEAL = (22, 153, 143, 255)
TEAL_DIM = (17, 92, 94, 255)
GREEN = (58, 204, 130, 255)
GREEN_DIM = (28, 118, 94, 255)
IVORY = (249, 247, 230, 255)
WHITE = (255, 255, 255, 255)
GOLD = (255, 210, 67, 255)
GOLD_DIM = (166, 120, 34, 255)
YELLOW = (255, 242, 112, 255)
RED = (236, 63, 55, 255)
CORAL = (255, 132, 73, 255)
PURPLE_DIM = (49, 34, 91, 255)
MAGENTA = (236, 64, 175, 255)
HOT_PINK = (255, 112, 184, 255)
VIOLET = (132, 64, 198, 255)
PURPLE = (92, 48, 155, 255)
PLUM = (52, 27, 84, 255)
PLUM_DIM = (32, 18, 52, 255)
LAVENDER = (196, 150, 236, 255)
PEACH = (255, 178, 136, 255)


class Canvas:
    def __init__(self):
        self.img = Image.new("RGBA", (GRID, GRID), (0, 0, 0, 0))
        self.px = self.img.load()
        self.draw = ImageDraw.Draw(self.img)

    def fill(self, color):
        self.draw.rectangle([0, 0, GRID - 1, GRID - 1], fill=color)

    def set(self, x, y, color):
        if 0 <= x < GRID and 0 <= y < GRID:
            self.px[x, y] = color

    def clear(self, x, y):
        if 0 <= x < GRID and 0 <= y < GRID:
            self.px[x, y] = (0, 0, 0, 0)

    def box(self, x0, y0, x1, y1, color):
        if x1 < x0:
            x0, x1 = x1, x0
        if y1 < y0:
            y0, y1 = y1, y0
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                self.set(x, y, color)

    def polygon(self, points, color):
        self.draw.polygon(points, fill=color)

    def ring(self, cx, cy, radius, color, phase=0, step=1):
        seen = set()
        steps = max(32, int(radius * 12))
        for i in range(0, steps, step):
            ang = 2.0 * math.pi * i / steps + phase
            x = int(round(cx + math.cos(ang) * radius))
            y = int(round(cy + math.sin(ang) * radius))
            if (x, y) not in seen:
                seen.add((x, y))
                self.set(x, y, color)


def chamfer_corners(c):
    cut = 3
    for i in range(cut):
        for j in range(cut - i):
            c.clear(i, j)
            c.clear(GRID - 1 - i, j)
            c.clear(i, GRID - 1 - j)
            c.clear(GRID - 1 - i, GRID - 1 - j)


def starfield(c, seed, count, bg, avoid_lower=999):
    rng = random.Random(seed)
    colors = [WHITE, WHITE, CYAN, CYAN, GOLD, YELLOW, BLUE, CORAL, TEAL]
    placed = 0
    attempts = 0
    while placed < count and attempts < count * 20:
        attempts += 1
        x = rng.randrange(1, GRID - 1)
        y = rng.randrange(1, GRID - 1)
        if y >= avoid_lower:
            continue
        if c.px[x, y] != bg:
            continue
        color = rng.choice(colors)
        c.set(x, y, color)
        placed += 1
        if rng.random() < 0.12:
            ray = CYAN_DIM if color in (CYAN, WHITE) else GOLD_DIM
            if rng.random() < 0.5:
                c.set(x - 1, y, ray)
                c.set(x + 1, y, ray)
            else:
                c.set(x, y - 1, ray)
                c.set(x, y + 1, ray)


def sparkle(c, cx, cy, core=WHITE, ray=GOLD, accent=CYAN):
    c.set(cx, cy, core)
    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
        c.set(cx + dx, cy + dy, ray)
    for dx, dy in ((2, 0), (-2, 0), (0, 2), (0, -2)):
        c.set(cx + dx, cy + dy, accent)


def compass_star(c, cx, cy):
    c.set(cx, cy, GOLD)
    for d in (1, 2):
        col = IVORY if d == 1 else GOLD
        c.set(cx, cy - d, col)
        c.set(cx, cy + d, col)
        c.set(cx - d, cy, col)
        c.set(cx + d, cy, col)
    c.set(cx, cy - 3, RED)
    c.set(cx, cy + 3, GOLD_DIM)
    c.set(cx - 3, cy, TEAL)
    c.set(cx + 3, cy, TEAL)
    c.set(cx - 1, cy - 1, CORAL)
    c.set(cx + 1, cy + 1, CYAN)


def build_n_mask(x0, y0, w, h, stem, diag, serif=2, ext=2):
    cells = set()

    def add_rect(xa, ya, xb, yb):
        for yy in range(ya, yb + 1):
            for xx in range(xa, xb + 1):
                cells.add((xx, yy))

    # Vertical stems.
    add_rect(x0, y0, x0 + stem - 1, y0 + h - 1)
    add_rect(x0 + w - stem, y0, x0 + w - 1, y0 + h - 1)

    # Blocky diagonal from upper-left to lower-right.
    for j in range(h):
        t = j / float(h - 1) if h > 1 else 0.0
        cx = x0 + stem - 1 + int(round((w - 2 * stem) * t))
        lo = cx - (diag // 2)
        for xx in range(lo, lo + diag):
            cells.add((xx, y0 + j))

    # Flat slab serifs.
    if serif > 0:
        add_rect(x0 - ext, y0, x0 + stem + ext - 1, y0 + serif - 1)
        add_rect(x0 + w - stem - ext, y0, x0 + w + ext - 1, y0 + serif - 1)
        add_rect(x0 - ext, y0 + h - serif, x0 + stem + ext - 1, y0 + h - 1)
        add_rect(x0 + w - stem - ext, y0 + h - serif,
                 x0 + w + ext - 1, y0 + h - 1)
    return cells


def draw_n(c, x0, y0, w, h, stem, diag, fill=IVORY,
           serif=2, ext=2, shadows=(), outline=None):
    mask = build_n_mask(x0, y0, w, h, stem, diag, serif, ext)
    if outline is not None:
        for x, y in mask:
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1),
                           (1, 1), (-1, 1), (1, -1), (-1, -1)):
                if (x + dx, y + dy) not in mask:
                    c.set(x + dx, y + dy, outline)
    for dx, dy, color in shadows:
        for x, y in mask:
            c.set(x + dx, y + dy, color)
    for x, y in mask:
        c.set(x, y, fill)


def draw_horizon_sea(c):
    for x in range(GRID):
        d = abs(x - 18)
        top = 22 + (d * d) // 54
        for y in range(top, GRID):
            depth = y - top
            pattern = (x * 3 + y * 5) % 7
            if depth == 0:
                col = CYAN if pattern < 4 else IVORY
            elif depth <= 2:
                col = BLUE if pattern < 3 else TEAL
            elif depth <= 4:
                col = TEAL if pattern < 4 else GREEN_DIM
            elif depth <= 6:
                col = GREEN_DIM if pattern < 3 else BLUE_DIM
            elif depth <= 8:
                col = BLUE_DIM if pattern < 4 else NAVY_DIM
            elif depth <= 10:
                col = NAVY if pattern < 4 else NAVY_DIM
            else:
                col = SPACE0 if pattern < 5 else SPACE1
            c.set(x, y, col)

    # Dotted sea-chart meridian/parallel hints over the water.
    for x in range(4, GRID - 3, 5):
        top = 22 + (abs(x - 18) ** 2) // 54
        for y in range(top + 2, GRID - 1, 3):
            if c.px[x, y] in (BLUE, TEAL, GREEN_DIM, BLUE_DIM):
                c.set(x, y, CYAN_DIM)
    for y in (30, 33):
        for x in range(2, GRID - 2, 4):
            if c.px[x, y] in (TEAL, GREEN_DIM, BLUE_DIM, NAVY, NAVY_DIM):
                c.set(x, y, TEAL_DIM)
    # A few crisp wave glints.
    for x, y in ((5, 31), (10, 32), (15, 33), (21, 33), (27, 32), (32, 31)):
        c.set(x, y, CYAN)


def draw_variant_horizon():
    c = Canvas()
    c.fill(SPACE0)
    # Dim pixel gradient toward the horizon.
    for y in range(10, 24):
        for x in range(GRID):
            if (x * 2 + y * 3) % 11 == 0:
                c.set(x, y, SPACE1)
            elif (x + y * 2) % 17 == 0:
                c.set(x, y, NAVY)
    starfield(c, 1994, 44, SPACE0, avoid_lower=24)
    sparkle(c, 5, 4, WHITE, GOLD, CYAN)
    sparkle(c, 31, 5, CYAN, WHITE, GOLD)
    c.set(29, 10, RED)
    c.set(8, 13, GOLD)
    draw_horizon_sea(c)
    compass_star(c, 5, 10)
    draw_n(c, 7, 8, 22, 20, stem=4, diag=5, fill=IVORY, serif=2, ext=2,
           shadows=((2, 1, TEAL_DIM), (1, 1, CYAN)))
    chamfer_corners(c)
    return c.img


def draw_compass_waves(c):
    for x in range(GRID):
        top = 29 + (1 if (x // 2) % 2 else 0)
        for y in range(top, GRID):
            d = y - top
            pattern = (x * 5 + y * 3) % 7
            if d == 0:
                col = CYAN if pattern < 4 else IVORY
            elif d == 1:
                col = TEAL if pattern < 4 else BLUE
            elif d == 2:
                col = BLUE if pattern < 4 else BLUE_DIM
            elif d <= 4:
                col = BLUE_DIM if pattern < 4 else NAVY_DIM
            else:
                col = NAVY if pattern < 4 else SPACE0
            c.set(x, y, col)


def draw_compass_rose(c):
    cx, cy = 18, 17
    # Dotted chart rings.
    c.ring(cx, cy, 14, CYAN_DIM, phase=0.2)
    c.ring(cx, cy, 11, TEAL_DIM, phase=0.1)
    # Rhumb lines radiating from the center.
    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1),
                   (1, 1), (-1, -1), (1, -1), (-1, 1)):
        for step in range(4, 18):
            x = cx + dx * step
            y = cy + dy * step
            if 1 <= x < GRID - 1 and 1 <= y < GRID - 1:
                if (step % 2) == 0:
                    c.set(x, y, TEAL_DIM if (dx == 0 or dy == 0) else CYAN_DIM)
    # Intercardinal points.
    for sx, sy in ((1, 1), (1, -1), (-1, 1), (-1, -1)):
        c.polygon([(cx, cy), (cx + sx * 8, cy + sy * 8 + sy),
                   (cx + sx * 8 - sx, cy + sy * 8)], GOLD_DIM)
        c.polygon([(cx, cy), (cx + sx * 8, cy + sy * 8 + sy),
                   (cx + sx * 8 - sx, cy + sy * 8)], TEAL_DIM)
    # Cardinal points: north red, east cyan, south ivory, west gold.
    c.polygon([(cx, 4), (cx - 3, cy), (cx + 3, cy)], RED)
    c.polygon([(cx, 31), (cx - 3, cy), (cx + 3, cy)], IVORY)
    c.polygon([(cx + 14, cy), (cx, cy - 3), (cx, cy + 3)], CYAN)
    c.polygon([(cx - 14, cy), (cx, cy - 3), (cx, cy + 3)], GOLD)
    # Bright edges on the north/south needle.
    c.set(cx, 4, WHITE)
    c.set(cx, 31, CYAN)
    c.set(cx - 1, cy - 2, CORAL)
    c.set(cx + 1, cy + 2, CYAN_DIM)


def draw_variant_compass():
    c = Canvas()
    c.fill(NAVY)
    # Sea-chart grid dots.
    for y in range(2, GRID - 1, 5):
        for x in range(2, GRID - 1, 5):
            c.set(x, y, TEAL_DIM)
    starfield(c, 2007, 24, NAVY, avoid_lower=28)
    sparkle(c, 5, 6, WHITE, CYAN, GOLD)
    sparkle(c, 31, 8, GOLD, WHITE, CORAL)
    draw_compass_waves(c)
    draw_compass_rose(c)
    draw_n(c, 11, 8, 15, 19, stem=3, diag=4, fill=IVORY, serif=2, ext=2,
           shadows=((2, 1, SPACE0), (1, 1, CYAN)), outline=SPACE0)
    chamfer_corners(c)
    return c.img


def draw_beacon_frame(c):
    # Stepped beveled 90s app-badge border.
    for x in range(1, GRID - 1):
        c.set(x, 1, CYAN_DIM)
        c.set(x, 2, NAVY_DIM)
        c.set(x, GRID - 2, TEAL_DIM)
        c.set(x, GRID - 3, NAVY_DIM)
    for y in range(1, GRID - 1):
        c.set(1, y, CYAN_DIM)
        c.set(2, y, NAVY_DIM)
        c.set(GRID - 2, y, TEAL_DIM)
        c.set(GRID - 3, y, NAVY_DIM)
    # Corner rivets/highlights.
    for x, y, col in ((3, 3, CYAN), (GRID - 4, 3, GOLD),
                      (3, GRID - 4, GOLD), (GRID - 4, GRID - 4, CYAN)):
        c.set(x, y, col)


def draw_beacon_star(c, cx, cy):
    # Bright navigation beacon with long cardinal rays.
    for d in range(1, 6):
        col = WHITE if d == 1 else (YELLOW if d == 2 else GOLD)
        c.set(cx, cy - d, col)
        c.set(cx, cy + d, col)
        c.set(cx - d, cy, CYAN if d >= 2 else WHITE)
        c.set(cx + d, cy, CYAN if d >= 2 else WHITE)
    for d in (1, 2):
        col = GOLD if d == 1 else GOLD_DIM
        c.set(cx - d, cy - d, col)
        c.set(cx + d, cy - d, col)
        c.set(cx - d, cy + d, col)
        c.set(cx + d, cy + d, col)
    c.set(cx, cy, WHITE)
    c.set(cx, cy - 5, RED)
    c.set(cx, cy + 5, CYAN)
    c.set(cx - 5, cy, CYAN)
    c.set(cx + 5, cy, CYAN)


def draw_beacon_waves(c):
    for x in range(GRID):
        top = 30 + ((x // 3) % 2)
        for y in range(top, GRID):
            d = y - top
            pattern = (x * 7 + y * 2) % 9
            if d == 0:
                col = CYAN if pattern < 5 else IVORY
            elif d == 1:
                col = TEAL if pattern < 5 else BLUE
            elif d == 2:
                col = BLUE if pattern < 5 else BLUE_DIM
            elif d <= 4:
                col = BLUE_DIM if pattern < 5 else NAVY_DIM
            else:
                col = NAVY if pattern < 4 else SPACE0
            c.set(x, y, col)


def draw_variant_beacon():
    c = Canvas()
    c.fill(SPACE0)
    # Subtle dark-purple/blue pixel dither in the space background.
    for y in range(3, 31):
        for x in range(3, GRID - 3):
            if (x * 3 + y * 5) % 19 == 0:
                c.set(x, y, PURPLE_DIM)
            elif (x + y * 3) % 23 == 0:
                c.set(x, y, NAVY_DIM)
    starfield(c, 1998, 58, SPACE0, avoid_lower=30)
    sparkle(c, 7, 9, CYAN, WHITE, GOLD)
    sparkle(c, 29, 11, GOLD, WHITE, CORAL)
    c.set(5, 17, RED)
    c.set(31, 18, YELLOW)
    draw_beacon_waves(c)
    draw_beacon_star(c, 18, 7)
    draw_n(c, 7, 11, 23, 19, stem=4, diag=5, fill=IVORY, serif=2, ext=2,
           shadows=((2, 1, TEAL_DIM), (1, 1, CYAN), (-1, 1, CORAL)))
    draw_beacon_frame(c)
    chamfer_corners(c)
    return c.img


def beacon_pedestal_reflections(c, foam_a, foam_b, refl_layers):
    """Flatten the surf under the two column feet and add water reflections."""
    feet = ((5, 12, 7, 10), (24, 31, 26, 29))
    for left, right, stem_l, stem_r in feet:
        # Flattened surf/waterline touching the bottom serif slab.
        for x in range(left, right + 1):
            c.set(x, 30, foam_a if (x % 3) else foam_b)
        # Darker break line just under the foam so the column reads as standing in water.
        for x in range(left, right + 1):
            c.set(x, 31, foam_b if (x % 2) else refl_layers[0][2])
        # Reflection streaks below each column stem.
        for idx, (x0_off, x1_off, color) in enumerate(refl_layers):
            y = 31 + idx
            for x in range(stem_l + x0_off, stem_r - x1_off + 1):
                if y < GRID:
                    c.set(x, y, color)


def draw_beacon_sunset_waves(c):
    # Mostly original Beacon sea, with coral/magenta/violet glints and flattened feet.
    for x in range(GRID):
        flattened = 4 <= x <= 13 or 23 <= x <= 32
        top = 30 if flattened else 30 + ((x // 3) % 2)
        for y in range(top, GRID):
            d = y - top
            pattern = (x * 7 + y * 2) % 9
            if d == 0:
                col = CYAN if pattern < 4 else (IVORY if pattern < 7 else HOT_PINK)
            elif d == 1:
                col = TEAL if pattern < 4 else (BLUE if pattern < 7 else VIOLET)
            elif d == 2:
                col = BLUE if pattern < 5 else BLUE_DIM
            elif d <= 4:
                col = BLUE_DIM if pattern < 5 else NAVY_DIM
            else:
                col = NAVY if pattern < 4 else (PLUM_DIM if pattern == 8 else SPACE0)
            c.set(x, y, col)
    beacon_pedestal_reflections(
        c, CYAN, IVORY,
        ((0, 0, CORAL), (1, 1, MAGENTA), (1, 1, PURPLE)))


def draw_beacon_sunset_frame(c):
    # Original dark teal/cyan frame with restrained magenta/violet pixels.
    for x in range(1, GRID - 1):
        c.set(x, 1, MAGENTA if x in (9, 18, 27) else CYAN_DIM)
        c.set(x, 2, NAVY_DIM)
        c.set(x, GRID - 2, PURPLE if x in (5, 14, 23, 31) else TEAL_DIM)
        c.set(x, GRID - 3, NAVY_DIM)
    for y in range(1, GRID - 1):
        c.set(1, y, CYAN_DIM)
        c.set(2, y, NAVY_DIM)
        c.set(GRID - 2, y, MAGENTA if y in (12, 20, 28) else TEAL_DIM)
        c.set(GRID - 3, y, NAVY_DIM)
    for x, y, col in ((3, 3, CYAN), (GRID - 4, 3, GOLD),
                      (3, GRID - 4, HOT_PINK), (GRID - 4, GRID - 4, CYAN)):
        c.set(x, y, col)


def draw_variant_beacon_sunset():
    c = Canvas()
    c.fill(SPACE0)
    for y in range(3, 31):
        for x in range(3, GRID - 3):
            if (x * 3 + y * 5) % 19 == 0:
                c.set(x, y, PURPLE_DIM)
            elif (x + y * 3) % 23 == 0:
                c.set(x, y, NAVY_DIM)
            elif (x * 5 + y * 7) % 41 == 0:
                c.set(x, y, PLUM_DIM)
    starfield(c, 1998, 58, SPACE0, avoid_lower=30)
    sparkle(c, 7, 9, CYAN, WHITE, GOLD)
    sparkle(c, 29, 11, HOT_PINK, WHITE, GOLD)
    c.set(5, 17, RED)
    c.set(31, 18, YELLOW)
    draw_beacon_sunset_waves(c)
    draw_beacon_star(c, 18, 7)
    c.set(18, 2, MAGENTA)
    c.set(13, 7, HOT_PINK)
    draw_n(c, 7, 11, 23, 19, stem=4, diag=5, fill=IVORY, serif=2, ext=2,
           shadows=((2, 1, TEAL_DIM), (1, 1, CYAN), (-1, 1, CORAL)))
    draw_beacon_sunset_frame(c)
    chamfer_corners(c)
    return c.img


def draw_beacon_neon_waves(c):
    for x in range(GRID):
        flattened = 4 <= x <= 13 or 23 <= x <= 32
        top = 30 if flattened else 30 + ((x // 3) % 2)
        for y in range(top, GRID):
            d = y - top
            pattern = (x * 7 + y * 2) % 9
            if d == 0:
                col = (HOT_PINK if pattern < 3 else
                       (CYAN if pattern < 6 else IVORY))
            elif d == 1:
                col = (MAGENTA if pattern < 3 else
                       (PURPLE if pattern < 6 else TEAL))
            elif d == 2:
                col = VIOLET if pattern < 5 else BLUE
            elif d <= 4:
                col = PLUM if pattern < 5 else BLUE_DIM
            else:
                col = PLUM_DIM if pattern < 5 else SPACE0
            c.set(x, y, col)
    beacon_pedestal_reflections(
        c, HOT_PINK, CYAN,
        ((0, 0, MAGENTA), (0, 1, HOT_PINK), (1, 1, VIOLET), (1, 1, PURPLE)))


def draw_beacon_neon_frame(c):
    for x in range(1, GRID - 1):
        c.set(x, 1, MAGENTA if (x % 5) in (0, 1) else CYAN_DIM)
        c.set(x, 2, PURPLE if (x % 4) == 0 else NAVY_DIM)
        c.set(x, GRID - 2, HOT_PINK if (x % 4) in (0, 1) else PURPLE)
        c.set(x, GRID - 3, PLUM)
    for y in range(1, GRID - 1):
        c.set(1, y, CYAN_DIM if (y % 4) else MAGENTA)
        c.set(2, y, PURPLE if (y % 4) == 0 else NAVY_DIM)
        c.set(GRID - 2, y, MAGENTA if (y % 5) in (0, 2) else VIOLET)
        c.set(GRID - 3, y, PLUM)
    for x, y, col in ((3, 3, HOT_PINK), (GRID - 4, 3, CYAN),
                      (3, GRID - 4, CYAN), (GRID - 4, GRID - 4, HOT_PINK)):
        c.set(x, y, col)


def draw_variant_beacon_neon():
    c = Canvas()
    c.fill(SPACE0)
    # Plum/indigo dithered space, warmer toward the surf.
    for y in range(3, 31):
        for x in range(3, GRID - 3):
            t = (y - 3) / 27.0
            v = (x * 3 + y * 5) % 31
            if y >= 20 and v < 10:
                c.set(x, y, PLUM_DIM if v < 5 else PLUM)
            elif (x + y * 3) % 23 == 0:
                c.set(x, y, PURPLE_DIM)
            elif (x * 5 + y * 7) % 29 == 0:
                c.set(x, y, NAVY_DIM)
            elif t > 0.75 and v == 13:
                c.set(x, y, PURPLE)
    starfield(c, 1998, 60, SPACE0, avoid_lower=30)
    # sprinkle a few neon stars on top of starfield
    for x, y, col in ((6, 15, HOT_PINK), (30, 19, MAGENTA), (9, 23, CYAN),
                      (27, 25, VIOLET), (23, 8, HOT_PINK)):
        if c.px[x, y] == SPACE0:
            c.set(x, y, col)
    sparkle(c, 7, 9, CYAN, HOT_PINK, GOLD)
    sparkle(c, 29, 11, MAGENTA, WHITE, CYAN)
    c.set(5, 17, HOT_PINK)
    c.set(31, 18, YELLOW)
    draw_beacon_neon_waves(c)
    draw_beacon_star(c, 18, 7)
    # Neon starburst outer flares.
    for x, y, col in ((18, 2, HOT_PINK), (18, 12, MAGENTA), (13, 7, CYAN),
                      (23, 7, HOT_PINK), (14, 3, VIOLET), (22, 11, VIOLET)):
        c.set(x, y, col)
    draw_n(c, 7, 11, 23, 19, stem=4, diag=5, fill=IVORY, serif=2, ext=2,
           shadows=((2, 1, PURPLE), (1, 1, CYAN), (0, 2, VIOLET),
                    (-1, 1, CORAL)))
    draw_beacon_neon_frame(c)
    chamfer_corners(c)
    return c.img


def draw_beacon_marble_waves(c):
    for x in range(GRID):
        flattened = 4 <= x <= 13 or 23 <= x <= 32
        top = 30 if flattened else 30 + ((x // 3) % 2)
        for y in range(top, GRID):
            d = y - top
            pattern = (x * 7 + y * 2) % 9
            if d == 0:
                col = (IVORY if pattern < 3 else
                       (LAVENDER if pattern < 5 else
                        (CYAN_DIM if pattern < 7 else PEACH)))
            elif d == 1:
                col = (TEAL if pattern < 3 else
                       (VIOLET if pattern < 5 else
                        (CORAL if pattern < 7 else BLUE_DIM)))
            elif d == 2:
                col = BLUE_DIM if pattern < 4 else PURPLE
            elif d <= 4:
                col = PLUM if pattern < 5 else TEAL_DIM
            else:
                col = PLUM_DIM if pattern < 5 else SPACE0
            c.set(x, y, col)
    beacon_pedestal_reflections(
        c, IVORY, LAVENDER,
        ((0, 0, PEACH), (0, 1, CORAL), (1, 1, MAGENTA), (1, 1, VIOLET)))


def draw_beacon_marble_frame(c):
    for x in range(1, GRID - 1):
        c.set(x, 1, TEAL_DIM if (x % 4) else GOLD_DIM)
        c.set(x, 2, PURPLE if (x % 4) == 0 else PLUM)
        c.set(x, GRID - 2, PURPLE if (x % 3) else MAGENTA)
        c.set(x, GRID - 3, PLUM_DIM)
    for y in range(1, GRID - 1):
        c.set(1, y, TEAL if (y % 4) == 0 else TEAL_DIM)
        c.set(2, y, PLUM)
        c.set(GRID - 2, y, VIOLET if (y % 4) else MAGENTA)
        c.set(GRID - 3, y, PLUM_DIM)
    for x, y, col in ((3, 3, GOLD), (GRID - 4, 3, LAVENDER),
                      (3, GRID - 4, PEACH), (GRID - 4, GRID - 4, GOLD)):
        c.set(x, y, col)
    # Small classical corner ticks.
    for x, y in ((3, 4), (4, 3), (GRID - 5, 4), (GRID - 4, 3),
                 (3, GRID - 5), (4, GRID - 4), (GRID - 5, GRID - 4),
                 (GRID - 4, GRID - 5)):
        c.set(x, y, PLUM_DIM)


def draw_variant_beacon_marble():
    c = Canvas()
    c.fill(SPACE0)
    # Warm dusk dither, plum at the top fading to violet/rose near the sea.
    for y in range(3, 31):
        for x in range(3, GRID - 3):
            v = (x * 3 + y * 5) % 31
            if y >= 19 and v < 12:
                c.set(x, y, PLUM_DIM if v < 4 else
                      (PLUM if v < 8 else PURPLE_DIM))
            elif (x + y * 3) % 23 == 0:
                c.set(x, y, PURPLE_DIM)
            elif (x * 5 + y * 7) % 37 == 0:
                c.set(x, y, NAVY_DIM)
    starfield(c, 1998, 56, SPACE0, avoid_lower=30)
    for x, y, col in ((6, 8, LAVENDER), (30, 16, PEACH), (9, 20, HOT_PINK),
                      (29, 24, GOLD), (4, 23, LAVENDER)):
        if c.px[x, y] == SPACE0:
            c.set(x, y, col)
    sparkle(c, 7, 9, GOLD, WHITE, LAVENDER)
    sparkle(c, 29, 11, CYAN, WHITE, PEACH)
    c.set(5, 17, CORAL)
    c.set(31, 18, GOLD)
    draw_beacon_marble_waves(c)
    draw_beacon_star(c, 18, 7)
    # Warm/cool halo around the lighthouse star.
    for x, y, col in ((18, 2, MAGENTA), (18, 12, VIOLET), (13, 7, VIOLET),
                      (23, 7, PEACH), (14, 3, LAVENDER), (22, 11, LAVENDER)):
        c.set(x, y, col)
    draw_n(c, 7, 11, 23, 19, stem=4, diag=5, fill=IVORY, serif=2, ext=2,
           shadows=((2, 1, VIOLET), (1, 1, CYAN), (-1, 1, CORAL)))
    draw_beacon_marble_frame(c)
    chamfer_corners(c)
    return c.img


CHROME_GRID = 13
CHROME_LOGO_SIZE = CHROME_GRID * 2


def render_chrome_logo():
    """13x13 logical pixel miniature of the Sunset Brass launcher icon."""
    img = Image.new("RGBA", (CHROME_GRID, CHROME_GRID), (0, 0, 0, 0))
    px = img.load()

    def put(x, y, color):
        if 0 <= x < CHROME_GRID and 0 <= y < CHROME_GRID:
            px[x, y] = color

    # Space interior and sparse pixel stars.
    for y in range(1, 12):
        for x in range(1, 12):
            put(x, y, SPACE0)
    for x, y, col in ((1, 3, CYAN), (2, 1, GOLD), (3, 2, WHITE),
                      (9, 1, HOT_PINK), (10, 2, GOLD), (11, 4, CYAN),
                      (1, 7, GOLD), (11, 6, VIOLET), (2, 8, WHITE)):
        put(x, y, col)

    # Guiding beacon star above the pillar-N.
    put(6, 1, GOLD)
    put(5, 2, GOLD)
    put(6, 2, WHITE)
    put(7, 2, YELLOW)
    put(4, 2, CYAN)
    put(8, 2, HOT_PINK)
    put(6, 3, GOLD)
    put(5, 1, LAVENDER)
    put(7, 1, LAVENDER)

    # Flattened foam/horizon line and dark violet/blue sea rows.
    foam = (CYAN, IVORY, HOT_PINK, CYAN, IVORY, HOT_PINK, CYAN)
    water = (BLUE_DIM, VIOLET, PURPLE, BLUE, PLUM, PURPLE, BLUE_DIM)
    for x in range(1, 12):
        put(x, 10, foam[(x - 1) % len(foam)])
        put(x, 11, water[(x - 1) % len(water)])
    # Water reflections beneath the two column stems.
    for x, col in ((2, CORAL), (3, MAGENTA), (9, MAGENTA), (10, VIOLET)):
        put(x, 11, col)

    # Blocky serif N: two pillars + diagonal + slab serifs.
    cells = set()
    for y in range(4, 10):
        cells.update(((2, y), (3, y), (9, y), (10, y)))
    for y in range(4, 10):
        pos = 3 + (y - 4)
        cells.update(((pos, y), (pos + 1, y)))
    # Slab serifs / capitals and bases.
    for x in (1, 8):
        cells.add((x, 4))
        cells.add((x, 9))
    cells.add((11, 9))

    # Warm coral left drop shadow, teal/cyan right-bottom edge, ivory pillars.
    for dx, dy, col in ((2, 1, TEAL_DIM), (1, 1, CYAN), (-1, 1, CORAL)):
        for x, y in cells:
            nx, ny = x + dx, y + dy
            if 1 <= nx <= 11 and 1 <= ny <= 11:
                put(nx, ny, col)
    for x, y in cells:
        put(x, y, IVORY)

    # 1px pixel frame: cyan left/top, magenta/violet right/bottom.
    for x in range(1, 12):
        put(x, 0, MAGENTA if x in (3, 9) else CYAN_DIM)
        bottom = VIOLET if x in (2, 4, 8, 10) else (MAGENTA if x in (3, 9) else PURPLE)
        put(x, 12, bottom)
    for y in range(1, 12):
        left = MAGENTA if y in (3, 8) else (PURPLE if y >= 10 else CYAN_DIM)
        right = HOT_PINK if y in (4, 8) else (VIOLET if y >= 10 else TEAL_DIM)
        put(0, y, left)
        put(12, y, right)
    # Transparent chamfered corners.
    for x, y in ((0, 0), (12, 0), (0, 12), (12, 12)):
        px[x, y] = (0, 0, 0, 0)

    return img.resize((CHROME_LOGO_SIZE, CHROME_LOGO_SIZE), Image.NEAREST)


def write_chrome_header(path):
    """Write the 26x26 top-bar logo as a 0xAARRGGBB C header."""
    logo = render_chrome_logo()
    px = logo.load()
    lines = [
        "/* Generated by scripts/make-icon.py; do not edit by hand. */",
        "#ifndef NAVINET_UI_CHROME_LOGO_DATA_H",
        "#define NAVINET_UI_CHROME_LOGO_DATA_H",
        "",
        "#include <stdint.h>",
        "",
        "#define CHROME_LOGO_SIZE 26",
        "",
        "static const uint32_t chrome_logo_pixels[CHROME_LOGO_SIZE * CHROME_LOGO_SIZE] = {",
    ]
    for y in range(CHROME_LOGO_SIZE):
        row = []
        for x in range(CHROME_LOGO_SIZE):
            r, g, b, a = px[x, y]
            if a == 0:
                row.append("0x00000000u")
            else:
                row.append(f"0x{(a << 24) | (r << 16) | (g << 8) | b:08X}u")
        for i in range(0, len(row), 8):
            lines.append("    " + ", ".join(row[i:i + 8]) + ",")
    lines.extend(("};", "", "#endif /* NAVINET_UI_CHROME_LOGO_DATA_H */", ""))
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))


def render_variant(variant):
    if variant == "horizon":
        return draw_variant_horizon()
    if variant == "compass":
        return draw_variant_compass()
    if variant == "beacon":
        return draw_variant_beacon()
    if variant == "sunset":
        return draw_variant_beacon_sunset()
    if variant == "neon":
        return draw_variant_beacon_neon()
    if variant == "marble":
        return draw_variant_beacon_marble()
    raise ValueError(f"unknown variant {variant!r}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", nargs="?", default="app/icon.png",
                        help="output PNG path (default: app/icon.png)")
    parser.add_argument("--variant", choices=VARIANTS + ("1", "2", "3", "4", "5", "6"),
                        default=DEFAULT_VARIANT,
                        help="icon variant (default: %(default)s)")
    parser.add_argument("--chrome-header", metavar="PATH",
                        help="also write the 26x26 top-bar C logo header")
    parser.add_argument("--readme-logo", metavar="PATH",
                        help="also write the 296x296 README preview logo PNG")
    args = parser.parse_args()

    variant = {"1": "horizon", "2": "compass", "3": "beacon",
               "4": "sunset", "5": "neon", "6": "marble"}.get(
        args.variant, args.variant)
    logical = render_variant(variant)
    icon = logical.resize((SIZE, SIZE), Image.NEAREST)
    icon.save(args.output)
    print(f"wrote {args.output} ({SIZE}x{SIZE}, {variant})")
    if args.chrome_header:
        write_chrome_header(args.chrome_header)
        print(f"wrote {args.chrome_header} ({26}x{26} chrome logo)")
    if args.readme_logo:
        preview = logical.resize((SIZE * 4, SIZE * 4), Image.NEAREST)
        preview.save(args.readme_logo)
        print(f"wrote {args.readme_logo} ({SIZE * 4}x{SIZE * 4} README logo)")


if __name__ == "__main__":
    main()
