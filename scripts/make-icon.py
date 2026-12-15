#!/usr/bin/env python3
"""Generate the NaviNet launcher icon (74x74, transparent, 4x supersampled)."""

import math
import sys

from PIL import Image, ImageDraw

SIZE = 74
SS = 4
W = SIZE * SS

NAVY = (11, 31, 51, 255)
NAVY_EDGE = (20, 48, 72, 255)
CYAN = (51, 195, 216, 255)
CYAN_DIM = (38, 120, 145, 255)
RED = (224, 68, 68, 255)
WHITE = (240, 245, 247, 255)


def main(path: str) -> None:
    img = Image.new("RGBA", (W, W), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)

    # Rounded app tile with a cyan rim.
    d.rounded_rectangle(
        [0, 0, W - 1, W - 1],
        radius=15 * SS,
        fill=NAVY,
        outline=CYAN,
        width=2 * SS,
    )
    d.rounded_rectangle(
        [4 * SS, 4 * SS, W - 5 * SS, W - 5 * SS],
        radius=12 * SS,
        outline=NAVY_EDGE,
        width=1 * SS,
    )

    cx = cy = 37 * SS
    r = 21 * SS

    # Globe.
    d.ellipse([cx - r, cy - r, cx + r, cy + r], outline=CYAN, width=2 * SS)
    for k in (0.45, 0.78):
        w = int(r * k)
        d.ellipse([cx - w, cy - r, cx + w, cy + r], outline=CYAN_DIM, width=1 * SS)
    for dy in (-11 * SS, 0, 11 * SS):
        half = int(math.sqrt(max(0, r * r - dy * dy)))
        d.line([cx - half, cy + dy, cx + half, cy + dy], fill=CYAN_DIM, width=1 * SS)

    # Compass needle over the globe.
    d.polygon(
        [(cx, cy - r + 2 * SS), (cx - 5 * SS, cy + 2 * SS), (cx, cy + 1 * SS),
         (cx + 5 * SS, cy + 2 * SS)],
        fill=RED,
    )
    d.polygon(
        [(cx, cy + r - 2 * SS), (cx - 5 * SS, cy - 2 * SS), (cx, cy + 1 * SS),
         (cx + 5 * SS, cy - 2 * SS)],
        fill=WHITE,
    )
    d.ellipse(
        [cx - 3 * SS, cy - 3 * SS, cx + 3 * SS, cy + 3 * SS],
        fill=NAVY,
        outline=WHITE,
        width=1 * SS,
    )

    img.resize((SIZE, SIZE), Image.LANCZOS).save(path)
    print(f"wrote {path} ({SIZE}x{SIZE})")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "app/icon.png")
