#!/usr/bin/env python3
"""Значок збереження для браузера консолі (D-91): build/game/mc_icon.sys (icon.sys) і mc_icon.z (модель icon.icn: довжина u32 і потік zlib).

    python3 -I tools/gmlc/pack_mc_icon.py [-o build/game]

Модель — маска Річарда з копії гри користувача (рішення автора 2026-12-30; до того був власний малюнок — неоновий ромб), видавлена на
THICK пікселів: передня й задня грані та стінки за контуром. У git малюнка немає — він береться з build/extracted під час збирання.
Формат — документація icon.sys / .icn (структура mcIcon у libmc.h; опис Мартіна Акессона «PS2 icon format»).
"""

import argparse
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


def sjis_title(text: str) -> bytes:
    """повноширинні літери Shift-JIS, як вимагає браузер"""
    wide = "".join("\u3000" if c == " " else chr(ord(c) + 0xFEE0) for c in text)
    out = wide.encode("shift_jis")
    if len(out) > 66:
        raise SystemExit("[pack_mc_icon] назва задовга")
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


def rects(solid: set) -> list:
    """Жадібне покриття множини пікселів прямокутниками (x0, y0, x1, y1), межі — справа й знизу не включно"""
    left, out = set(solid), []
    while left:
        x0, y0 = min(left, key=lambda p: (p[1], p[0]))
        x1 = x0
        while (x1, y0) in left:
            x1 += 1
        y1 = y0 + 1
        while all((x, y1) in left for x in range(x0, x1)):
            y1 += 1
        left -= {(x, y) for x in range(x0, x1) for y in range(y0, y1)}
        out.append((x0, y0, x1, y1))
    return out


def walls(solid: set) -> list:
    """Відрізки контуру: (x0, y0, x1, y1, nx, ny, u-зсув, v-зсув); зсув — у піксель, що прилягає зсередини"""
    out = []
    for nx, ny in ((-1, 0), (1, 0), (0, -1), (0, 1)):
        edge = {p for p in solid if (p[0] + nx, p[1] + ny) not in solid}
        dx, dy = (0, 1) if nx else (1, 0)
        for x, y in sorted(edge):
            if (x - dx, y - dy) in edge:
                continue
            n = 1
            while (x + dx * n, y + dy * n) in edge:
                n += 1
            ax, ay = x + (nx > 0), y + (ny > 0)
            out.append((ax, ay, ax + dx * n, ay + dy * n, nx, ny, -0.5 * nx, -0.5 * ny))
    return out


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
    x0, x1 = min(p[0] for p in solid), max(p[0] for p in solid) + 1
    y0, y1 = min(p[1] for p in solid), max(p[1] for p in solid) + 1
    if max(w, h) > TEX:
        raise SystemExit("[pack_mc_icon] спрайт більший за текстуру")
    # текстура: прозорі пікселі біля контуру — кольором сусіда, інакше фільтрація дала б темну облямівку
    tex = [0] * (TEX * TEX)
    for y in range(h):
        for x in range(w):
            p = next((q for q in [(x, y), (x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)] if q in solid), None)
            if p:
                r, g, b = px[p][:3]
                tex[y * TEX + x] = 0x8000 | (b >> 3) << 10 | (g >> 3) << 5 | r >> 3
    k = HEIGHT / (y1 - y0)
    cx, z = (x0 + x1) / 2, THICK / 2
    pos = lambda x, y, zz: (round((x - cx) * k * FIX), round((y - y1) * k * FIX), round(zz * k * FIX))
    uv = lambda x, y: (round(x * FIX / TEX), round(y * FIX / TEX))
    verts = []

    def quad(p, t, n):
        for i in (0, 1, 2, 0, 2, 3):
            verts.append((p[i], n, t[i]))

    for a, b, c, d in rects(solid):
        t = [uv(a, b), uv(c, b), uv(c, d), uv(a, d)]
        for zz in (-z, z):
            quad([pos(a, b, zz), pos(c, b, zz), pos(c, d, zz), pos(a, d, zz)], t, (0, 0, FIX if zz > 0 else -FIX))
    for a, b, c, d, nx, ny, du, dv in walls(solid):
        t = [uv(a + du, b + dv), uv(c + du, d + dv)]
        quad([pos(a, b, -z), pos(c, d, -z), pos(c, d, z), pos(a, b, z)], [t[0], t[1], t[1], t[0]], (nx * FIX, ny * FIX, 0))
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
    print("[pack_mc_icon] icon.icn: %d вершин, %d Б, стиснено %d Б" % (struct.unpack_from("<I", data, 16)[0], len(data), len(packed)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
