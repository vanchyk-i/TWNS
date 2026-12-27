#!/usr/bin/env python3
"""Puts the pictures of the Joy-Con's buttons and sticks into resources/font/cyrillic.ttf.

    pip install fonttools && python3 scripts/font/button_glyphs.py

The letters are the shapes of src/ui/button_sign.cpp, the sticks the drawing chosen for them. The order is that of BUTTONS in src/core/button_names.cpp. Every picture has up to
three codes: FIXED, POINTING (the same picture) and LEFT, the left Joy-Con's button instead of
it, to which nanovg changes POINTING while the left one points.
"""
import math
from pathlib import Path

from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont

FONT = Path(__file__).resolve().parents[2] / "resources/font/cyrillic.ttf"
FIXED, POINTING, LEFT = 0xF880, 0xF8A0, 0xF8C0

MIDDLE = 357          # half the height of a capital letter
R = 450               # of a round button and of a stick with its ring
LETTER = 1.1 * R      # as heightIn() in button_sign.hpp
WIDE, CORNER = 1500, 300
BESIDE = 70           # free at both sides
BAR, BETWEEN = 0.21, 0.13
STICK = R / 9.3       # the drawing's unit: its ring is 8.5 with a line 1.6 wide

WIDTHS = {"A": 1, "B": 0.79, "X": 0.92, "Y": 0.94, "Z": 0.74, "L": 0.6, "R": 0.82, "S": 0.76}


def circle(cx, cy, r, steps=64):
    return [(cx + r * math.cos(2 * math.pi * i / steps), cy + r * math.sin(2 * math.pi * i / steps)) for i in range(steps)]


def rounded(w, h, r, cy, steps=10):
    out = []
    for quarter, (sx, sy) in enumerate([(1, 1), (-1, 1), (-1, -1), (1, -1)]):
        for i in range(steps + 1):
            a = math.pi / 2 * (quarter + i / steps)
            out.append((sx * (w / 2 - r) + r * math.cos(a), cy + sy * (h / 2 - r) + r * math.sin(a)))
    return out


def bowl(start, upper, right, lower, end, steps=12):
    """Points of ChatSign's bowl(): two quarter ellipses round the right side."""
    mid, half, out = (upper + lower) / 2, (lower - upper) / 2, []
    for i in range(1, steps + 1):
        a = math.pi / 2 * i / steps
        out.append((start + (right - start) * math.sin(a), mid - half * math.cos(a)))
    for i in range(1, steps + 1):
        a = math.pi / 2 * i / steps
        out.append((end + (right - end) * math.cos(a), mid + half * math.sin(a)))
    return out


def hole(left, upper, start, right, lower):
    return [(left, upper), (start, upper)] + bowl(start, upper, right, lower, start) + [(left, lower)]


def letter(c):
    """(outlines, holes) in heights of a letter, y down from 0 to 1."""
    w = WIDTHS[c]
    if c == "A":
        return [[(0, 1), (0.385, 0), (0.615, 0), (1, 1), (0.765, 1), (0.684, 0.79), (0.316, 0.79), (0.235, 1)]], [[(0.389, 0.6), (0.5, 0.312), (0.611, 0.6)]]
    if c == "B":
        body = [(0, 0), (0.45, 0)] + bowl(0.45, 0, 0.74, 0.49, 0.5) + bowl(0.5, 0.49, w, 1, 0.48) + [(0, 1)]
        return [body], [hole(BAR, 0.19, 0.42, 0.53, 0.4), hole(BAR, 0.59, 0.45, 0.58, 0.81)]
    if c == "X":
        d = 0.26
        lean = w - d
        notch = (w / 2 - d) / lean
        return [[(0, 0), (d, 0), (w / 2, notch), (lean, 0), (w, 0), (w - lean / 2, 0.5), (w, 1), (lean, 1), (w / 2, 1 - notch), (d, 1), (0, 1), (lean / 2, 0.5)]], []
    if c == "Y":
        d, l, r = 0.25, (w - BAR) / 2, (w + BAR) / 2
        return [[(0, 0), (d, 0), (w / 2, 0.35), (w - d, 0), (w, 0), (r, 0.58), (r, 1), (l, 1), (l, 0.58)]], []
    if c == "Z":
        return [[(0, 0), (w, 0), (w, 0.19), (0.27, 1 - BAR), (w, 1 - BAR), (w, 1), (0, 1), (0, 0.81), (w - 0.27, BAR), (0, BAR)]], []
    if c == "L":
        return [[(0, 0), (BAR, 0), (BAR, 1 - BAR), (w, 1 - BAR), (w, 1), (0, 1)]], []
    if c == "R":
        body = [(0, 0), (0.45, 0)] + bowl(0.45, 0, 0.77, 0.6, 0.53) + [(0.82, 1), (0.56, 1), (0.27, 0.6), (BAR, 0.6), (BAR, 1), (0, 1)]
        return [body], [hole(BAR, 0.19, 0.43, 0.555, 0.41)]
    if c == "S":
        steps, opening = 14, 0.12 * math.pi
        rx, ry, way = (w - BAR) / 2, (1 - BAR) / 4, 1.5 * math.pi - opening
        outer, inner = [], []
        for arc in (0, 1):
            for i in range(steps + 1):
                t = i / steps
                a = -opening - t * way if arc == 0 else -math.pi / 2 + t * way
                cx, cy = w / 2 + rx * math.cos(a), BAR / 2 + ry * (1 if arc == 0 else 3) + ry * math.sin(a)
                nx, ny = math.cos(a) / rx, math.sin(a) / ry
                length = math.hypot(nx, ny) / (BAR / 2) * (1 if arc == 0 else -1)
                outer.append((cx + nx / length, cy + ny / length))
                inner.append((cx - nx / length, cy - ny / length))
        return [outer + inner[::-1]], []
    raise ValueError(c)


def word(name, cx, cy, height):
    """(outlines, holes) of a name round its middle, y up."""
    width = sum(WIDTHS[c] + BETWEEN for c in name) - BETWEEN
    left, outlines, holes = cx - width / 2 * height + (0.03 * height if name == "B" else 0), [], []
    for c in name:
        place = lambda shape: [(left + x * height, cy + (0.5 - y) * height) for x, y in shape]
        solid, empty = letter(c)
        outlines += map(place, solid)
        holes += map(place, empty)
        left += (WIDTHS[c] + BETWEEN) * height
    return outlines, holes


def triangle(cx, cy, dx, dy, tip, base, side):
    """Points where (dx, dy) says, y up."""
    return [(cx + dx * tip, cy + dy * tip), (cx - dx * base - dy * side, cy - dy * base + dx * side), (cx - dx * base + dy * side, cy - dy * base - dx * side)]


WAYS = {"up": (0, 1), "down": (0, -1), "left": (-1, 0), "right": (1, 0)}


def picture(name):
    """(advance, solid shapes, shapes cut out of them, solid again)"""
    if name.startswith("stick"):
        _, hand, what = name.split()
        sides = what in ("lr", "all")
        half = (16 if sides else 9.3) * STICK
        cx = half + BESIDE
        solid = [circle(cx, MIDDLE, R), circle(cx, MIDDLE, 5.5 * STICK)]
        cut, again = word(hand, cx, MIDDLE, 6.5 * STICK)
        cut.append(circle(cx, MIDDLE, 7.7 * STICK))
        places = {"press": [("down", 0, 13)], "lr": [("left", -13, 0), ("right", 13, 0)], "ud": [("up", 0, 13), ("down", 0, -13)]}
        places["all"] = places["lr"] + places["ud"]
        for way, x, y in places[what]:
            solid.append(triangle(cx + x * STICK, MIDDLE + y * STICK, *WAYS[way], 3 * STICK, 2 * STICK, 3.6 * STICK))
        return 2 * cx, solid, cut, again
    wide = name not in WAYS and (len(name) == 2 or name in "LR")
    cx = (WIDE / 2 if wide else R) + BESIDE
    solid = [[(x + cx, y) for x, y in rounded(WIDE, 2 * R, CORNER, MIDDLE)] if wide else circle(cx, MIDDLE, R)]
    h, again = LETTER, []
    if name in WAYS:
        cut = [triangle(cx, MIDDLE, *WAYS[name], 0.46 * h, 0.32 * h, 0.45 * h)]
    elif name in "+-":
        b, half = BAR * h / 2, h / 2
        cut = [[(-half, -b), (half, -b), (half, b), (-half, b)]] if name == "-" else [
            [(-b, -half), (b, -half), (b, -b), (half, -b), (half, b), (b, b), (b, half), (-b, half), (-b, b), (-half, b), (-half, -b), (-b, -b)]]
        cut = [[(cx + x, MIDDLE + y) for x, y in cut[0]]]
    else:
        cut, again = word(name, cx, MIDDLE, h)
    return 2 * cx, solid, cut, again


def drawn(name):
    advance, solid, cut, again = picture(name)
    # The disc inside the ring of a stick lies in what the ring cuts out: the winding numbers add up.
    pen = TTGlyphPen(None)
    for shapes, clockwise in ((solid, True), (cut, False), (again, True)):
        for shape in shapes:
            area = sum(x0 * y1 - x1 * y0 for (x0, y0), (x1, y1) in zip(shape, shape[1:] + shape[:1]))
            points = [(round(x), round(y)) for x, y in (shape if (area < 0) == clockwise else shape[::-1])]
            pen.moveTo(points[0])
            for p in points[1:]:
                pen.lineTo(p)
            pen.closePath()
    return pen.glyph(), round(advance)


STICKS = ["all", "press", "lr", "ud"]
RIGHT_HAND = ["A", "B", "X", "Y", "+", "R", "ZR", "SL", "SR"] + [f"stick R {s}" for s in STICKS]
LEFT_HAND = ["right", "down", "up", "left", "-", "L", "ZL", "SR", "SL"] + [f"stick L {s}" for s in STICKS]
OTHERS = ["-", "L", "ZL", "up", "right", "down", "left"] + [f"stick L {s}" for s in STICKS]  # the same for both hands


def main():
    font = TTFont(FONT)
    glyphs, metrics = font["glyf"], font["hmtx"]
    codes = {}
    for i, name in enumerate(RIGHT_HAND + OTHERS):
        codes[FIXED + i] = name
        codes[POINTING + i] = name
        codes[LEFT + i] = LEFT_HAND[i] if i < len(RIGHT_HAND) else name
    order = font.getGlyphOrder()
    for name in set(codes.values()):
        glyph_name = "button." + name.replace(" ", "_").replace("+", "plus").replace("-", "minus")
        if glyph_name not in order:
            order.append(glyph_name)
        glyph, advance = drawn(name)
        glyphs[glyph_name] = glyph
        glyph.recalcBounds(glyphs)
        metrics[glyph_name] = (advance, glyph.xMin)
        for code, wanted in codes.items():
            if wanted == name:
                for table in font["cmap"].tables:
                    if table.isUnicode():
                        table.cmap[code] = glyph_name
    font.setGlyphOrder(order)
    font.save(FONT)
    print(f"{len(set(codes.values()))} pictures, {len(codes)} codes")


if __name__ == "__main__":
    main()
