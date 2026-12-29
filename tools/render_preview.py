#!/usr/bin/env python3
"""Host-side visual approximation of app.c drawing coordinates."""
from pathlib import Path
from PIL import Image, ImageDraw
import generate_amber_assets as gen
import amber_geometry as geo
import sys

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "amber-0.3.0-preview.png"

ON = (242, 148, 50)
OFF = (36, 19, 4)
RED = (255, 58, 31)
RED_OFF = (67, 19, 8)
DOT_ON = (255, 196, 92)
DOT_RED = (255, 58, 31)
DOT_OFF = (42, 24, 7)
DOT_RED_OFF = (58, 14, 7)
CREDIT = (118, 80, 28)
CLOCK = (217, 138, 46)
BRAND = (224, 154, 60)

NUM = {c: gen.glyph(c, 6, 9) for c in "0123456789-:Z"}
SMALL = {c: gen.glyph(c, 5, 7) for c in "0123456789:MADEBYLCK "}


def num_width(s, cell, gap, spacing):
    gw = 6 * cell + 5 * gap
    dw = 2 * cell + gap
    return sum((dw if c == "." else gw) + spacing for c in s) - spacing


def draw_num(d, x, y, s, cell=5, gap=1, spacing=4, color=ON, show_off=True):
    pitch = cell + gap
    gw = 6 * cell + 5 * gap
    for ch in s:
        if ch == ".":
            d.rectangle([x, y + 8 * pitch, x + cell - 1, y + 8 * pitch + cell - 1], fill=color)
            x += 2 * cell + gap + spacing
            continue
        g = NUM.get(ch)
        for r in range(9):
            for c in range(6):
                lit = bool(g and g[r][c])
                if lit:
                    col = color
                elif show_off:
                    col = OFF
                else:
                    continue
                xx = x + c * pitch
                yy = y + r * pitch
                d.rectangle([xx, yy, xx + cell - 1, yy + cell - 1], fill=col)
        x += gw + spacing


def draw_small(d, x, y, s, color, cell=2, gap=1, spacing=4):
    pitch = cell + gap
    gw = 5 * cell + 4 * gap
    for ch in s:
        g = SMALL.get(ch)
        for r in range(7):
            for c in range(5):
                if g and g[r][c]:
                    xx = x + c * pitch
                    yy = y + r * pitch
                    d.rectangle([xx, yy, xx + cell - 1, yy + cell - 1], fill=color)
        x += gw + spacing


def draw_tach(d, rpm):
    lit = max(0, min(geo.BAR_COUNT, round(rpm * geo.BAR_COUNT / geo.RPM_MAX)))
    for i, bar in enumerate(geo.bars()):
        if i < lit:
            color = RED if bar.red else ON
        else:
            color = RED_OFF if bar.red else OFF
        dx = bar.x2 - bar.x1
        dy = bar.y2 - bar.y1
        steps = max(abs(dx), abs(dy)) // 5 + 1
        r = geo.BAR_DRAW_WIDTH // 2
        for k in range(steps + 1):
            cx = bar.x1 + dx * k // steps
            cy = bar.y1 + dy * k // steps
            d.rectangle((cx - r, cy - r, cx + r - 1, cy + r - 1), fill=color)

    for i, dot in enumerate(geo.dots()):
        if rpm >= dot.rpm:
            fill = DOT_RED if dot.red else DOT_ON
        else:
            fill = DOT_RED_OFF if dot.red else DOT_OFF
        r = geo.DOT_RADIUS
        d.ellipse((dot.x - r, dot.y - r, dot.x + r, dot.y + r), fill=fill)


def main():
    rpm = int(sys.argv[1]) if len(sys.argv) > 1 else 661
    out = Path(sys.argv[2]) if len(sys.argv) > 2 else OUT
    if not out.is_absolute():
        out = ROOT / out

    im = Image.open(ROOT / "reference-analysis" / "amber-erased.png").convert("RGB")
    d = ImageDraw.Draw(im)
    draw_tach(d, rpm)

    # Subtle top-left model mark; only lit matrix cells are drawn.
    draw_num(d, 42, 38, "Z4", cell=4, gap=1, spacing=6,
             color=BRAND, show_off=False)

    draw_num(d, 350, 238, "45", 11, 2, 12)
    draw_num(d, 756, 238, "52", 11, 2, 12)
    draw_num(d, 38, 346, "24.8", 5, 1, 4)
    draw_num(d, 38, 408, "02:21", 5, 1, 4, color=CLOCK)

    rv = "14.2"
    rw = num_width(rv, 5, 1, 4)
    draw_num(d, 1146 - rw, 346, rv, 5, 1, 4)
    rr = str(rpm)
    rw = num_width(rr, 5, 1, 4)
    draw_num(d, 1146 - rw, 408, rr, 5, 1, 4)

    credit = "MADE BY BLACKY"
    aw = sum(14 + 3 for _ in credit) - 3
    x = (1280 - aw) // 2
    draw_small(d, x, 452, credit, CREDIT, spacing=3)

    im.save(out)
    print(out)


if __name__ == "__main__":
    main()
