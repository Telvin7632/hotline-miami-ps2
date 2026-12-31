#!/usr/bin/env python3
"""Значок збереження для браузера консолі (D-91): build/game/mc_icon.sys (icon.sys) і mc_icon.z (модель icon.icn: довжина u32 і потік zlib).

    python3 -I tools/gmlc/pack_mc_icon.py [-o build/game]

Модель — маска Річарда з копії гри користувача, видавлена на THICK пікселів: передня й задня грані та стінки за спрощеним контуром.
У git малюнка немає — він береться з build/extracted під час збирання.

Перевірено в браузері BIOS 2.00 (PCSX2): модель на 1776 вершин він бере, на 1830 — пише «Corrupted Data» (MAX_VERTS); трикутник видно лише
з одного боку (WINDING), і напрямок нормалі на це не впливає.
Формат — документація icon.sys / .icn (структура mcIcon у libmc.h; опис Мартіна Акессона «PS2 icon format»).
"""

import argparse
import math
import os
import struct
import sys
import zlib

TOOLS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(TOOLS)
TITLE = "HOTLINE MIAMI"
TEX = 128        # сторона текстури значка
FIX = 4096       # одиниця координат, нормалей і UV
HEIGHT = 4.5     # висота моделі: браузер показує приблизно 5 одиниць, верх — від'ємний Y
THICK = 14       # товщина, пікселів спрайта
MAX_VERTS = 1700 # межа браузера — між 1776 і 1830
STEP = 0.8       # на скільки пікселів спрощений контур відходить від сходинок спрайта
WINDING = 1      # знак (b − a) × (c − a) · нормаль у видимого трикутника


def sjis_title(text: str) -> bytes:
    """повноширинні літери Shift-JIS, як вимагає браузер"""
    wide = "".join("\u3000" if c == " " else chr(ord(c) + 0xFEE0) for c in text)
    out = wide.encode("shift_jis")
    if len(out) > 66:
        raise SystemExit("[pack_mc_icon] the title is too long")
    return out


def icon_sys(title: str, icn: str) -> bytes:
    """mcIcon (libmc.h), 964 байти"""
    t = sjis_title(title)
    v4 = lambda *v: struct.pack("<4f", *v)
    bg = ((0x50, 0x00, 0x40), (0x00, 0x20, 0x50), (0x60, 0x00, 0x30), (0x00, 0x00, 0x20))
    out = b"PS2D" + struct.pack("<HHII", 0, len(t), 0, 0x50)
    out += b"".join(struct.pack("<4I", *c, 0) for c in bg)
    out += v4(0.5, 0.5, 0.5, 0) + v4(0, -0.4, -0.1, 0) + v4(-0.5, -0.5, 0.5, 0)
    out += v4(0.3, 0.3, 0.3, 0) + v4(0.4, 0.4, 0.4, 0) + v4(0.5, 0.5, 0.5, 0) + v4(0.6, 0.6, 0.6, 0)
    out += t.ljust(68, b"\0") + icn.encode("ascii").ljust(64, b"\0") * 3 + bytes(512)
    assert len(out) == 964
    return out


def outline(solid: set) -> list:
    """Зовнішній контур множини пікселів: кути за годинниковою стрілкою (y — униз)"""
    nxt = {}
    for x, y in solid:
        for dx, dy, p, q in ((0, -1, (x, y), (x + 1, y)), (1, 0, (x + 1, y), (x + 1, y + 1)),
                             (0, 1, (x + 1, y + 1), (x, y + 1)), (-1, 0, (x, y + 1), (x, y))):
            if (x + dx, y + dy) not in solid:
                nxt.setdefault(p, []).append(q)
    p = start = min(nxt, key=lambda v: (v[1], v[0]))
    way, loop = (1, 0), []
    while True:   # на стику двох пікселів кутами — праворуч: контур лишається при своєму пікселі
        q = min(nxt[p], key=lambda q: {(-way[1], way[0]): 0, way: 1}.get((q[0] - p[0], q[1] - p[1]), 2))
        if (q[0] - p[0], q[1] - p[1]) != way or p == start:
            loop.append(p)
        way, p = (q[0] - p[0], q[1] - p[1]), q
        if p == start:
            return loop


def simplify(loop: list, step: float) -> list:
    """Дуглас — Пекер для замкненого контуру"""
    def dist(p, a, b):
        dx, dy = b[0] - a[0], b[1] - a[1]
        n = math.hypot(dx, dy)
        return abs((p[0] - a[0]) * dy - (p[1] - a[1]) * dx) / n if n else math.dist(p, a)

    def part(pts):
        k = max(range(1, len(pts) - 1), key=lambda k: dist(pts[k], pts[0], pts[-1]), default=0)
        if not k or dist(pts[k], pts[0], pts[-1]) <= step:
            return pts[:1]
        return part(pts[:k + 1]) + part(pts[k:])

    far = max(range(len(loop)), key=lambda k: math.dist(loop[k], loop[0]))
    return part(loop[:far + 1]) + part(loop[far:] + loop[:1])


def cross(a, b, c):
    return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])


def triangles(loop: list) -> list:
    """Розбиття простого багатокутника відрізанням вух"""
    left, out = list(loop), []
    while len(left) > 3:
        for k in range(len(left)):
            a, b, c = left[k - 1], left[k], left[(k + 1) % len(left)]
            if cross(a, b, c) > 0 and not any(cross(a, b, p) >= 0 and cross(b, c, p) >= 0 and cross(c, a, p) >= 0
                                              for p in left if p not in (a, b, c)):
                break
        else:
            raise SystemExit("[pack_mc_icon] the outline crosses itself")
        out.append((a, b, c))
        del left[k]
    return out + [tuple(left)]


def rle(tex: list) -> bytes:
    """Стиснення текстури: n < 0x8000 — повторити наступне слово n разів, 0x10000 − n — далі n різних слів"""
    out, k = [], 0
    while k < len(tex):
        n = 1
        while k + n < len(tex) and tex[k + n] == tex[k] and n < 0x7FFF:
            n += 1
        if n >= 3:
            out += [n, tex[k]]
            k += n
            continue
        s = k
        while k < len(tex) and k - s < 0x80 and not (k + 2 < len(tex) and tex[k] == tex[k + 1] == tex[k + 2]):
            k += 1
        out += [0x10000 - (k - s)] + tex[s:k]
    d = struct.pack("<%dH" % len(out), *out)
    return struct.pack("<I", len(d)) + d


def richard() -> list:
    """Маска Річарда — велика картинка меню масок (sprMasksBig, кадр 0: scrMaskGetName(0) = "Richard"), без прозорих полів"""
    from PIL import Image
    im = Image.open(os.path.join(ROOT, "build", "extracted", "sprites", "sprMasksBig", "0.png")).convert("RGBA")
    im = im.crop(im.getchannel("A").getbbox())
    px = list(im.getdata())
    return [px[y * im.width:(y + 1) * im.width] for y in range(im.height)]


def icon(pic: list) -> bytes:
    """pic — рядки пікселів (r, g, b, a)"""
    h, w = len(pic), len(pic[0])
    px = {(x, y): pic[y][x] for y in range(h) for x in range(w)}
    solid = {(x, y) for y in range(h) for x in range(w) if px[x, y][3] >= 128}
    if max(w, h) > TEX:
        raise SystemExit("[pack_mc_icon] the sprite is larger than the texture")
    loop = simplify(outline(solid), STEP)
    # текстура: пікселі навколо контуру — кольором сусіда, бо спрощений контур місцями виходить за спрайт
    color = {p: px[p][:3] for p in solid}
    for _ in range(3):
        grown = {}
        for x, y in color:
            for q in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)):
                if q not in color and 0 <= q[0] < TEX and 0 <= q[1] < TEX:
                    grown.setdefault(q, color[x, y])
        color.update(sorted(grown.items()))
    tex = [0] * (TEX * TEX)
    for (x, y), (r, g, b) in color.items():
        tex[y * TEX + x] = 0x8000 | (b >> 3) << 10 | (g >> 3) << 5 | r >> 3
    x0, x1 = min(p[0] for p in loop), max(p[0] for p in loop)
    y0, y1 = min(p[1] for p in loop), max(p[1] for p in loop)
    k = HEIGHT / (y1 - y0)
    cx, z = (x0 + x1) / 2, THICK / 2
    pos = lambda x, y, zz: (round((x - cx) * k * FIX), round((y - y1) * k * FIX), round(zz * k * FIX))
    uv = lambda x, y: (round(x * FIX / TEX), round(y * FIX / TEX))
    verts = []

    def tri(p, t, n):
        a, b, c = p
        u, v = [b[i] - a[i] for i in range(3)], [c[i] - a[i] for i in range(3)]
        side = sum((u[i - 2] * v[i - 1] - u[i - 1] * v[i - 2]) * n[i] for i in range(3))
        for i in (0, 1, 2) if side * WINDING > 0 else (0, 2, 1):
            verts.append((p[i], n, t[i]))

    for t3 in triangles(loop):
        for zz in (-z, z):
            tri([pos(*p, zz) for p in t3], [uv(*p) for p in t3], (0, 0, FIX if zz > 0 else -FIX))
    for a, b in zip(loop, loop[1:] + loop[:1]):
        n = math.dist(a, b)
        nx, ny = (b[1] - a[1]) / n, (a[0] - b[0]) / n   # назовні: контур — за годинниковою стрілкою
        t = [uv(q[0] - nx, q[1] - ny) for q in (a, b)]   # колір стінки — з пікселя, що прилягає зсередини
        norm = (round(nx * FIX), round(ny * FIX), 0)
        p = [pos(*a, -z), pos(*b, -z), pos(*b, z), pos(*a, z)]
        tri([p[0], p[1], p[2]], [t[0], t[1], t[1]], norm)
        tri([p[0], p[2], p[3]], [t[0], t[1], t[0]], norm)
    if len(verts) > MAX_VERTS:
        raise SystemExit(f"[pack_mc_icon] {len(verts)} vertices: the console's browser would say \"Corrupted Data\" (limit {MAX_VERTS})")
    out = struct.pack("<IIIfI", 0x00010000, 1, 0x0F, 1.0, len(verts))
    for p, n, t in verts:
        out += struct.pack("<4h4h2h4B", *p, FIX, *n, FIX, *t, 0x80, 0x80, 0x80, 0x80)
    out += struct.pack("<IIfII", 1, 1, 1.0, 0, 1) + struct.pack("<IIff", 0, 1, 1.0, 1.0)   # один нерухомий кадр
    return out + rle(tex)


def main(argv) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("-o", default=os.path.join(ROOT, "build", "game"))
    a = ap.parse_args(argv)
    data = icon(richard())
    packed = struct.pack("<I", len(data)) + zlib.compress(data, 9)   # у RAM гри — стисненою: потрібна лише раз, під час створення теки
    for name, d in (("mc_icon.sys", icon_sys(TITLE, "icon.icn")), ("mc_icon.z", packed)):
        with open(os.path.join(a.o, name), "wb") as f:
            f.write(d)
    print("[pack_mc_icon] icon.icn: %d vertices, %d B, compressed %d B" % (struct.unpack_from("<I", data, 16)[0], len(data), len(packed)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
