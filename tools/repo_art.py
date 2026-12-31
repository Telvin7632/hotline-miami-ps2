#!/usr/bin/env python3
"""Логотип і банер репозиторію: python3 -I tools/repo_art.py [--post ФАЙЛ]   → docs/images/{logo,banner}.png

Власний малюнок: слухавка в неоновому ромбі, захід сонця, телевізор, власні піксельні літери — без логотипу гри й знаків Sony. З гри лише
кадр на екрані телевізора (docs/images/metro.png). Малюється в малій роздільності й збільшується без згладжування.
banner.png — угорі README і картинка для посилань (GitHub: Settings → Social preview); --post — те саме 1920×1080 для постів і відео.
"""

import argparse
import os
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NIGHT, PLUM, PINK, ROSE, CYAN, TEAL, SUN, CREAM = ((18, 8, 34), (74, 14, 92), (255, 40, 150), (255, 130, 200), (0, 230, 240), (0, 110, 150), (255, 200, 60),
                                                   (255, 240, 220))
WIDE = {"M": 7, "W": 7, "N": 6}
GLYPHS = {   # ширина 5 (або WIDE), висота 7; рядок — два шістнадцяткові знаки
    "A": "0e1f1b1b1f1b1b", "B": "1e1b1b1e1b1b1e", "C": "0f1f1818181f0f", "D": "1e1f1b1b1b1f1e", "E": "1f1f181e181f1f", "F": "1f1f181e181818",
    "G": "0f1f181b1b1f0f", "H": "1b1b1b1f1b1b1b", "I": "1f1f0e0e0e1f1f", "K": "1b1b1e1c1e1b1b", "L": "1818181818" + "1f1f", "M": "63777f6b636363", "N": "333b3f37333333",
    "O": "0e1f1b1b1b1f0e", "P": "1e1f1b1f1e1818", "R": "1e1f1b1e1e1b1b", "S": "0f1f181f031f1e", "T": "1f1f0e0e0e0e0e", "U": "1b1b1b1b1b1f0e", "V": "1b1b1b1b1f0e04",
    "W": "6363636b7f7763", "Y": "1b1b1f0e0e0e0e", "2": "1e1f031f181f1f",
    "0": "1f1f1b1b1b1f1f", "4": "1b1b1b1f1f0303", "6": "0e18181e1b1f0e", " ": "00000000000000"}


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


# ---- банер: телевізор із кадром гри (docs/images/metro.png), полотно 640×360 ----
SCREEN = (286, 44, 320, 240)   # екран телевізора: x, y, ширина, висота


def slab(d, box, r, fill, light, dark):
    x0, y0, x1, y1 = box
    d.rounded_rectangle((x0, y0 + 2, x1, y1 + 2), r, fill=dark)
    d.rounded_rectangle((x0, y0 - 1, x1, y1), r, fill=light)
    d.rounded_rectangle(box, r, fill=fill)


def tv(d):
    x, y, w, h = SCREEN
    x0, y0, x1, y1 = x - 20, y - 18, x + w + 20, y + h + 34
    d.ellipse((x0 - 8, y1 + 6, x1 + 8, y1 + 22), fill=(6, 2, 14))
    for k in (x0 + 34, x1 - 62):
        d.rectangle((k, y1, k + 28, y1 + 12), fill=(16, 14, 24))
    slab(d, (x0, y0, x1, y1), 12, (38, 34, 52), (86, 78, 112), (16, 13, 24))
    d.rounded_rectangle((x - 8, y - 8, x + w + 7, y + h + 7), 10, fill=(14, 11, 22))
    y += h + 15
    for k in range(x, x + 116, 4):   # решітка динаміка
        d.line((k, y, k, y + 10), fill=(18, 15, 28))
    for k in range(4):
        d.rectangle((x + 210 + 18 * k, y + 2, x + 221 + 18 * k, y + 8), fill=(20, 17, 30), outline=(70, 64, 94))
    d.rectangle((x + 302, y + 3, x + 307, y + 7), fill=PINK)


def console(d, x, y):
    """Чорна приставка, без знаків"""
    d.ellipse((x - 6, y + 30, x + 158, y + 44), fill=(6, 2, 14))
    slab(d, (x, y, x + 150, y + 36), 2, (24, 24, 34), (70, 70, 96), (8, 8, 14))
    d.rectangle((x, y + 16, x + 150, y + 18), fill=(8, 8, 14))
    for k in range(5):
        d.line((x + 96, y + 22 + 3 * k, x + 146, y + 22 + 3 * k), fill=(10, 10, 16))
    d.rectangle((x + 8, y + 5, x + 84, y + 11), fill=(14, 14, 22), outline=(48, 48, 66))
    d.rectangle((x + 136, y + 6, x + 143, y + 9), fill=CYAN)
    for k in range(2):
        d.rectangle((x + 10 + 22 * k, y + 24, x + 26 + 22 * k, y + 30), fill=(12, 12, 20), outline=(44, 44, 62))


def tube(shot, k):
    """Кадр на кінескопі: рядки розгортки, сяйво, темніші краї, заокруглені кути → (картинка, маска)"""
    w, h = SCREEN[2] * k, SCREEN[3] * k
    im = shot.convert("RGB").resize((w, h), Image.BICUBIC)
    lines = Image.new("L", (1, h))
    for y in range(h):
        lines.putpixel((0, y), 205 if y % k == k - 1 else 255)
    im = ImageChops.multiply(im, Image.merge("RGB", [lines.resize((w, h))] * 3))
    im = ImageChops.screen(im, im.filter(ImageFilter.GaussianBlur(3 * k)).point(lambda v: round(v * 0.42)))
    edge = Image.new("L", (w, h), 0)
    ImageDraw.Draw(edge).rounded_rectangle((9 * k, 9 * k, w - 9 * k, h - 9 * k), 30 * k, fill=255)
    edge = edge.filter(ImageFilter.GaussianBlur(13 * k)).point(lambda v: 150 + v * 105 // 255)
    mask = Image.new("L", (w, h), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, w - 1, h - 1), 9 * k, fill=255)
    return ImageChops.multiply(im, Image.merge("RGB", [edge] * 3)), mask


def poster(k):
    """640×360, збільшене в k разів"""
    horizon = 268
    im = scene(640, 360, horizon, (214, 58))
    d = ImageDraw.Draw(im)
    for x, h in ((18, 62), (246, 74)):
        palm(d, x, horizon, h, (8, 2, 18))
    tv(d)
    console(d, 44, 292)
    title(im, 26, 24, 5)
    paint(im, letters("NATIVE PS2 FAN PORT", 2), 30, 122, CREAM, CREAM, 1, (90, 10, 90), NIGHT)
    for n, s in enumerate(("RUNS AT 60 FPS", "240P FOR CRT TVS", "FREE ON GITHUB")):
        paint(im, letters(s, 2), 30, 148 + 20 * n, ROSE, PINK, 1, (90, 10, 60), NIGHT)
    im = im.resize((640 * k, 360 * k), Image.NEAREST)
    with Image.open(os.path.join(ROOT, "docs", "images", "metro.png")) as shot:
        pic, mask = tube(shot, k)
    at, halo = (SCREEN[0] * k, SCREEN[1] * k), Image.new("RGB", im.size)   # світло екрана — на корпусі й підлозі
    halo.paste(pic, at)
    im = ImageChops.screen(im, halo.filter(ImageFilter.GaussianBlur(23 * k)).point(lambda v: round(v * 0.5)))
    im.paste(pic, at, mask)
    return im


def banner():
    return poster(2).crop((0, 32, 1280, 672))


def logo():
    im = Image.new("RGB", (64, 64), NIGHT)
    mark(im, 32, 32, 30)
    return im.resize((512, 512), Image.NEAREST)


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--post", help="also write the 1920x1080 picture for posts and videos to this file")
    a = ap.parse_args(argv)
    out = os.path.join(ROOT, "docs", "images")
    os.makedirs(out, exist_ok=True)
    for name, im in (("logo", logo().quantize(64, dither=Image.Dither.NONE)), ("banner", banner())):   # банер — без палітри: 256 кольорів псують червоний
        path = os.path.join(out, name + ".png")
        im.save(path, optimize=True)
        print(f"{os.path.relpath(path, ROOT)}: {os.path.getsize(path)} B")
    if a.post:
        poster(3).save(a.post, quality=93)
        print(f"{a.post}: {os.path.getsize(a.post)} B")


if __name__ == "__main__":
    sys.exit(main())
