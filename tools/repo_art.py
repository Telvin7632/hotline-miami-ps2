#!/usr/bin/env python3
"""Логотип і банери репозиторію: python3 -I tools/repo_art.py   → docs/images/{logo,banner,social}.png

Власний малюнок (слухавка в неоновому ромбі, захід сонця, власні піксельні літери): жодного пікселя гри, її логотипу чи знаків Sony.
Усе малюється в малій роздільності й збільшується без згладжування. social.png — картинка для посилань (GitHub: Settings → Social preview).
"""

import os
import sys

from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NIGHT, PLUM, PINK, ROSE, CYAN, TEAL, SUN, CREAM = ((18, 8, 34), (74, 14, 92), (255, 40, 150), (255, 130, 200), (0, 230, 240), (0, 110, 150), (255, 200, 60),
                                                   (255, 240, 220))
WIDE = {"M": 7, "W": 7, "N": 6}
GLYPHS = {   # ширина 5 (або WIDE), висота 7; рядок — два шістнадцяткові знаки
    "A": "0e1f1b1b1f1b1b", "B": "1e1b1b1e1b1b1e", "C": "0f1f1818181f0f", "D": "1e1f1b1b1b1f1e", "E": "1f1f181e181f1f", "F": "1f1f181e181818",
    "G": "0f1f181b1b1f0f", "H": "1b1b1b1f1b1b1b", "I": "1f1f0e0e0e1f1f", "K": "1b1b1e1c1e1b1b", "L": "1818181818" + "1f1f", "M": "63777f6b636363", "N": "333b3f37333333",
    "O": "0e1f1b1b1b1f0e", "P": "1e1f1b1f1e1818", "R": "1e1f1b1e1e1b1b", "S": "0f1f181f031f1e", "T": "1f1f0e0e0e0e0e", "U": "1b1b1b1b1b1f0e", "V": "1b1b1b1b1f0e04",
    "W": "6363636b7f7763", "Y": "1b1b1f0e0e0e0e", "2": "1e1f031f181f1f", " ": "00000000000000"}


def mix(a, b, t):
    return tuple(round(x + (y - x) * t) for x, y in zip(a, b))


def letters(text, k, skew=0.0, gap=1):
    """Маска тексту: піксель літери — k×k, нахил skew пікселів на рядок"""
    size = [WIDE.get(c, 5) for c in text]
    m = Image.new("1", ((sum(size) + len(text) * gap) * k + int(7 * k * skew) + 1, 7 * k))
    at = 0
    for wide, c in zip(size, text):
        for y in range(7 * k):
            row = int(GLYPHS[c][y // k * 2:y // k * 2 + 2], 16)
            for x in range(wide * k):
                if row >> (wide - 1 - x // k) & 1:
                    m.putpixel((at + x + int((7 * k - 1 - y) * skew), y), 1)
        at += (wide + gap) * k
    return m.crop(m.getbbox())


def paint(im, mask, x, y, top, bottom, depth=0, side=None, edge=None):
    """Літери з переходом top → bottom, об'ємом depth униз праворуч і контуром edge"""
    if edge:
        for dx in range(-1, depth + 2):
            for dy in range(-1, depth + 2):
                if abs(dx - dy) <= 2:
                    im.paste(edge, (x + dx, y + dy), mask)
    for d in range(depth, 0, -1):
        im.paste(mix(side, NIGHT, 0.45 * d / depth), (x + d, y + d), mask)
    ramp = Image.new("RGB", mask.size)
    d = ImageDraw.Draw(ramp)
    for r in range(mask.height):
        d.line((0, r, mask.width, r), fill=mix(top, bottom, r / max(1, mask.height - 1)))
    im.paste(ramp, (x, y), mask)


def handset(size, grow=0):
    """Маска телефонної слухавки під 45°, малюється вчетверо більшою"""
    s = size * 4
    m = Image.new("L", (s, s))
    d = ImageDraw.Draw(m)
    g, u = grow * 4, s / 100
    d.rounded_rectangle((12 * u - g, 36 * u - g, 88 * u + g, 53 * u + g), max(0, int(8 * u) + g), fill=255)
    for a in (8, 66):
        d.rounded_rectangle((a * u - g, 38 * u - g, (a + 26) * u + g, 70 * u + g), max(0, int(6 * u) + g), fill=255)
    return m.rotate(45, Image.BICUBIC).resize((size, size), Image.BOX).point(lambda v: 255 * (v > 127)).convert("1")


def mark(im, cx, cy, r):
    """Знак: неоновий ромб і слухавка"""
    d = ImageDraw.Draw(im)
    for k, c in ((r, PINK), (r - 2, ROSE), (r - 3, NIGHT), (r - 6, CYAN), (r - 7, NIGHT)):
        d.polygon(((cx, cy - k), (cx + k, cy), (cx, cy + k), (cx - k, cy)), fill=c)
    n = int(r * 1.36)
    x, y = cx - n // 2, cy - n // 2
    im.paste(mix(PINK, NIGHT, 0.6), (x + 2, y + 2), handset(n))
    im.paste(PINK, (x, y), handset(n))
    im.paste(ROSE, (x - 1, y - 1), handset(n, -2))


def palm(d, x, base, h, c):
    for k in range(h):
        d.line((x + k * k // (h * 5), base - k, x + k * k // (h * 5) + 1, base - k), fill=c)
    x += h // 5
    for dx, dy in ((-11, 5), (-12, -1), (-8, -6), (0, -8), (8, -6), (12, -1), (11, 5)):
        for t in range(13):
            u = t / 12
            px, py = x + dx * u, base - h + dy * u + 5 * u * u
            d.line((px, py, px, py + 2 * (1 - u) + 1), fill=c)


def scene(w, h, horizon, sun):
    im = Image.new("RGB", (w, h), NIGHT)
    d = ImageDraw.Draw(im)
    for y in range(horizon):
        d.line((0, y, w, y), fill=mix(NIGHT, PLUM, (y // 4 * 4 / horizon) ** 1.5))
    sx, sr = sun
    for y in range(-sr, 1):
        if y > -sr * 0.62 and (y % 6) < 1 + (y + sr) * 3 // sr:   # смуги ширшають донизу
            continue
        half = int((sr * sr - y * y) ** 0.5)
        d.line((sx - half, horizon + y, sx + half, horizon + y), fill=mix(SUN, PINK, (y + sr) / sr))
    d.rectangle((0, horizon, w, h), fill=(12, 4, 26))
    for k in range(-16, 17):
        d.line((w // 2 + k * 18, horizon, w // 2 + k * 90, h), fill=mix(TEAL, NIGHT, 0.45))
    y, step = horizon + 3, 3.0
    while y < h:
        d.line((0, int(y), w, int(y)), fill=mix(TEAL, NIGHT, 0.25))
        y, step = y + step, step * 1.45
    d.line((0, horizon, w, horizon), fill=CYAN)
    return im


def title(im, x, y, k):
    a, b = letters("HOTLINE", k, 0.2), letters("MIAMI", k, 0.2)
    paint(im, a, x, y, CREAM, CYAN, k, TEAL, NIGHT)
    paint(im, b, x + 5 * k, y + 9 * k, SUN, PINK, k, (150, 10, 100), NIGHT)
    return y + 17 * k


def banner():
    im = scene(320, 100, 74, (246, 46))
    d = ImageDraw.Draw(im)
    for x, h in ((288, 44), (306, 30)):
        palm(d, x, 74, h, (8, 2, 18))
    mark(im, 45, 50, 41)
    title(im, 96, 14, 3)
    paint(im, letters("UNOFFICIAL PLAYSTATION 2 PORT", 1), 98, 82, CREAM, CREAM, edge=NIGHT)
    return im.resize((1280, 400), Image.NEAREST)


def social():
    im = scene(320, 160, 116, (232, 62))
    d = ImageDraw.Draw(im)
    for x, h in ((286, 62), (305, 42)):
        palm(d, x, 116, h, (8, 2, 18))
    mark(im, 58, 70, 52)
    title(im, 118, 26, 4)
    paint(im, letters("UNOFFICIAL PLAYSTATION 2 PORT", 1), 124, 103, CREAM, CREAM, edge=NIGHT)
    s = letters("BUILD IT FROM YOUR OWN COPY", 1)
    paint(im, s, (320 - s.width) // 2, 138, ROSE, ROSE, edge=NIGHT)
    return im.resize((1280, 640), Image.NEAREST)


def logo():
    im = Image.new("RGB", (64, 64), NIGHT)
    mark(im, 32, 32, 30)
    return im.resize((512, 512), Image.NEAREST)


def main():
    out = os.path.join(ROOT, "docs", "images")
    os.makedirs(out, exist_ok=True)
    for f in (logo, banner, social):
        path = os.path.join(out, f.__name__ + ".png")
        f().quantize(64, dither=Image.Dither.NONE).save(path, optimize=True)
        print(f"{os.path.relpath(path, ROOT)}: {os.path.getsize(path)} Б")


if __name__ == "__main__":
    sys.exit(main())
