#!/usr/bin/env python3
"""Обкладинка, фон, логотип і опис гри для Open PS2 Loader; обкладинка коробки й наклейка на диск — PDF для друку.

    python3 -I tools/opl_art.py [--steam ТЕКА_STEAM] [--fetch] [--logos ТЕКА] [--opl ТЕКА] [--print ФАЙЛ.pdf]

--opl — корінь флешки: ART/HMPS_000.01_{COV,ICO,BG,LGO}.png і CFG/HMPS_000.01.cfg (образ — DVD/HMPS_000.01.….iso). Правила — з коду OPL:
гру впізнають за першими 11 знаками назви образу (supportbase.c: isValidIsoName), картинку — ART/<гра>_<вид>.png, до 1024×1024
(bdmsupport.c, textures.c), опис — рядки Title, Genre, Release, Developer, Description і таблички Vmode, Aspect, Scan (themes.c).
Налаштування гри в OPL ($…) лежать у тому самому файлі CFG — вони лишаються.

Картинки гри — з кешу Steam гравця (appcache/librarycache/219150) або з відкритого сервера Steam; у git їх немає. Немає ні того, ні
того — малюється власна обкладинка (repo_art.py). Плашка згори — напис звичайним шрифтом; знаків Sony в репозиторії й збирачі немає. Хто хоче
інший напис, кладе свої картинки з прозорим тлом: front.png — на плашку, spine.png — на корінець (--logos, типово raw_dump/logos).
"""
import argparse
import glob
import io
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import repo_art  # noqa: E402

ROOT = os.path.dirname(HERE)
RAW = os.path.join(ROOT, "raw_dump", "steam_art")
LOGOS = os.path.join(ROOT, "raw_dump", "logos")
GAME = "HMPS_000.01"   # make_iso.BOOT
URL = "https://cdn.cloudflare.steamstatic.com/steam/apps/219150/%s"
# вид → (файл, найменші розміри); для друку спершу беруться більші
PICTURES = {"cover": (("library_600x900_2x.jpg", (600, 900)), ("library_600x900.jpg", (300, 450))), "hero": (("library_hero.jpg", (1280, 400)),),
            "logo": (("logo.png", (320, 120)),)}
INFO = {
    "Title": "Hotline Miami", "Genre": "Top-down action", "Release": "2012", "Developer": "Dennaton Games",
    "Description": "Miami, 1989. The phone rings, someone leaves an address, and you put on a mask. One hit kills, them or you, and every room "
                   "is a puzzle to be solved in seconds. An unofficial fan port, built from your own copy.",
    "Vmode": "vmode/ntsc", "Aspect": "aspect/s", "Scan": "scan/480i",
}
MM = 300 / 25.4   # пікселів у міліметрі: друк 300 dpi
A4, CASE, SPINE = (297, 210), (273, 183), 14   # вкладка в коробку DVD: 129.5 + 14 + 129.5 × 183 мм
PLATE = 0.082   # висота плашки «PlayStation 2» — частка висоти обкладинки
DISC, HOLE = 117, 23
HEAD = (0.43, 0.0, 0.8)   # crop: голова свині на library_hero.jpg і двоє ліворуч від неї


def opened(data):
    from PIL import Image
    im = Image.open(io.BytesIO(data))
    im.load()
    return im


def own_logos(folder=LOGOS):
    """Картинки гравця для плашки: {front, spine}; темний знак на чорному не видно — він стає білим"""
    from PIL import Image, ImageStat
    out = {}
    for k in ("front", "spine"):
        p = os.path.join(folder, k + ".png")
        if not os.path.isfile(p):
            continue
        try:
            with open(p, "rb") as f:
                im = trimmed(opened(f.read()))
        except (OSError, ValueError) as e:
            print(f"[opl_art] {p}: {e}")
            continue
        a = im.getchannel("A")
        if ImageStat.Stat(im.convert("L"), a.point(lambda v: 255 * (v > 127))).mean[0] < 50:
            im = Image.new("RGBA", im.size, "white")
            im.putalpha(a)
        out[k] = im
    return out


def cached(steam, name):
    """Файл у кеші клієнта: 219150/[<хеш>/]назва, у старіших — 219150_назва"""
    if not steam:
        return []
    d = os.path.join(glob.escape(steam), "appcache", "librarycache")
    return sorted(glob.glob(os.path.join(d, "219150", "**", name), recursive=True)) + glob.glob(os.path.join(d, "219150_" + name))


def pictures(steam="", fetch=False, raw=RAW, timeout=15.0):
    """{вид: зображення}: raw_dump/steam_art, кеш Steam, сервер. Чого немає або не читається — без нього"""
    out = {}
    for kind, files in PICTURES.items():
        for name, least in files:
            data = None
            kept = os.path.join(raw, name)
            for p in [kept] + cached(steam, name):
                if os.path.isfile(p):
                    with open(p, "rb") as f:
                        data = f.read()
                    break
            if data is None and fetch:
                import http.client
                import urllib.request
                try:
                    with urllib.request.urlopen(URL % name, timeout=timeout) as r:
                        data = r.read(8 << 20)
                except (OSError, http.client.HTTPException) as e:
                    print(f"[opl_art] {name}: {e}")
            if data is None:
                continue
            try:
                im = opened(data)
            except (OSError, ValueError) as e:
                print(f"[opl_art] {name}: {e}")
                continue
            if im.width < least[0] or im.height < least[1]:
                continue
            os.makedirs(raw, exist_ok=True)
            with open(kept, "wb") as f:
                f.write(data)
            out[kind] = im
            break
    return out


def own(w, h, horizon, sun, palms):
    """Без картинок гри: захід сонця й пальми, у малій роздільності"""
    from PIL import ImageDraw
    im = repo_art.scene(w, h, horizon, sun)
    for x, tall in palms:
        repo_art.palm(ImageDraw.Draw(im), x, horizon, tall, (8, 2, 18))
    return im


def own_cover():
    """600×800: до заходу сонця — ромб зі слухавкою і назва"""
    from PIL import Image
    im = own(150, 200, 130, (75, 52), ((14, 54), (128, 68)))
    repo_art.mark(im, 75, 159, 31)
    repo_art.title(im, 32, 18, 2)
    return im.resize((600, 800), Image.NEAREST)


def crop(im, w, h, cx=0.5, cy=0.5, part=1.0):
    """Найбільша ділянка (або її частка) з відношенням сторін w : h навколо точки (cx, cy), зведена до w×h"""
    from PIL import Image
    k = part * min(im.width / w, im.height / h)
    cw, ch = w * k, h * k
    x, y = min(max(cx * im.width - cw / 2, 0), im.width - cw), min(max(cy * im.height - ch / 2, 0), im.height - ch)
    return im.convert("RGB").resize((round(w), round(h)), Image.LANCZOS, box=(x, y, x + cw, y + ch))


def shade(im, top, bottom):
    """Затемнити: яскравість top згори, bottom знизу"""
    from PIL import Image
    ramp = Image.new("L", (1, im.height))
    for y in range(im.height):
        ramp.putpixel((0, y), round(255 * (top + (bottom - top) * y / max(1, im.height - 1))))
    return Image.composite(im, Image.new("RGB", im.size, (6, 2, 14)), ramp.resize(im.size))


def ring(size, outer, inner):
    from PIL import Image, ImageDraw
    m = Image.new("L", (size * 4, size * 4))
    d = ImageDraw.Draw(m)
    for r, v in ((outer, 255), (inner, 0)):
        d.ellipse((2 * size - 4 * r, 2 * size - 4 * r, 2 * size + 4 * r, 2 * size + 4 * r), fill=v)
    return m.resize((size, size), Image.LANCZOS)


def disc_face(pics, size):
    """Квадрат для диска: напис — поза отвором посередині"""
    from PIL import Image
    cover, logo = pics.get("cover"), pics.get("logo")
    if logo and "hero" in pics:
        im = shade(crop(pics["hero"], size, size, *HEAD), 1.0, 0.35)
        a = trimmed(logo)
        a = a.resize((round(size * 0.66), round(size * 0.66 * a.height / a.width)), Image.LANCZOS)
        im.paste(a, ((size - a.width) // 2, round(size * 0.78) - a.height // 2), a)
        return im
    if cover:
        return crop(cover, size, size, 0.5, 0.0)
    im = own(150, 150, 112, (75, 42), ((18, 40), (124, 50)))
    repo_art.title(im, 32, 20, 2)
    return im.resize((size, size), Image.NEAREST if size > 150 else Image.LANCZOS)


def trimmed(logo):
    """Логотип без прозорих полів"""
    a = logo.convert("RGBA")
    return a.crop(a.getchannel("A").point(lambda v: 255 * (v > 24)).getbbox() or (0, 0, *a.size))


def spaced(s, size, gap, fill):
    """Рядок із розрядкою, на прозорому, без полів. Шрифт — той, що в Pillow: знаків Sony тут немає"""
    from PIL import Image, ImageDraw, ImageFont
    font, x = ImageFont.load_default(size), size
    im = Image.new("RGBA", (round(size * 2 + len(s) * size * (1 + gap)), round(size * 2)), (*fill, 0))
    d = ImageDraw.Draw(im)
    for c in s:
        d.text((x, size * 0.3), c, font=font, fill=fill)
        x += d.textlength(c, font=font) + size * gap
    return im.crop(im.getbbox())


def fitted(im, w, h):
    """Зменшити або збільшити так, щоб вмістилося в w×h"""
    from PIL import Image
    k = min(w / im.width, h / im.height)
    return im.resize((max(1, round(im.width * k)), max(1, round(im.height * k))), Image.LANCZOS)


def plate(w, h, note=False, logo=None):
    """Чорна смуга згори обкладинки, як на іграх для PS2; note — праворуч дрібно «unofficial fan port»"""
    from PIL import Image, ImageDraw
    k = 1 if h > 60 else 4   # дрібне малюється більшим
    im = Image.new("RGB", (w * k, h * k), "black")
    d = ImageDraw.Draw(im)
    for y in range(h * k):
        d.line((0, y, w * k, y), fill=repo_art.mix((22, 26, 44), (0, 0, 0), min(1, 1.6 * y / (h * k))))
    a = fitted(logo, w * k * 0.6, h * k * 0.55) if logo else spaced("PlayStation 2", h * k * 0.5, 0.16, (255, 255, 255))
    im.paste(a, (round(h * k * 0.45), (h * k - a.height) // 2), a)
    if note:
        b = spaced("unofficial fan port", h * k * 0.19, 0.08, (170, 176, 196))
        im.paste(b, (w * k - b.width - round(h * k * 0.45), (h * k - b.height) // 2), b)
    return im.resize((w, h), Image.LANCZOS) if k > 1 else im


def front(pics, w, h, note=False):
    """Лицьовий бік: плашка й обкладинка гри під нею"""
    from PIL import Image
    top, im = round(h * PLATE), Image.new("RGB", (w, h))
    im.paste(plate(w, top, note, pics.get("front")), (0, 0))
    im.paste(crop(pics.get("cover") or own_cover(), w, h - top, 0.5, 0.45), (0, top))
    return im


def art(pics):
    """{вид OPL: зображення}"""
    from PIL import Image
    back = crop(pics["hero"], 640, 480, *HEAD) if "hero" in pics else crop(pics["cover"], 640, 480) if "cover" in pics else \
        own(160, 120, 88, (80, 50), ((18, 44), (134, 56))).resize((640, 480), Image.NEAREST)
    disc = disc_face(pics, 128).convert("RGBA")
    disc.putalpha(ring(128, 63, 11))
    out = {"COV": front(pics, 140, 200), "ICO": disc, "BG": shade(back, 0.45, 0.75)}
    if "logo" in pics:
        logo = trimmed(pics["logo"])
        logo.thumbnail((300, 125), Image.LANCZOS)
        out["LGO"] = logo
    return out


def info(old=""):
    """Опис; рядки, яких ми не пишемо (зокрема налаштування OPL), лишаються"""
    kept = [line for line in old.replace("\r", "").split("\n") if line.strip() and line.split("=")[0] not in INFO]
    return "\r\n".join([f"{k}={v}" for k, v in INFO.items()] + kept) + "\r\n"


def write_opl(root, pics):
    done = []
    for d in ("ART", "CFG"):
        os.makedirs(os.path.join(root, d), exist_ok=True)
    for kind, im in art(pics).items():
        path = os.path.join(root, "ART", f"{GAME}_{kind}.png")
        (im if im.mode == "RGBA" else im.quantize(256)).save(path, optimize=True)
        done.append(path)
    path, old = os.path.join(root, "CFG", GAME + ".cfg"), ""
    if os.path.isfile(path):
        with open(path, encoding="utf-8", errors="replace", newline="") as f:
            old = f.read()
    with open(path, "w", encoding="utf-8", newline="") as f:
        f.write(info(old))
    return done + [path]


# ---------------- друк ----------------

def text(d, xy, s, size, width, fill=(255, 240, 220), gap=1.35):
    """Абзац із переносом по словах; повертає y під ним"""
    from PIL import ImageFont
    font, (x, y), line = ImageFont.load_default(size), xy, ""
    for word in s.split() + [None]:
        if word is not None and d.textlength((line + " " + word).strip(), font=font) <= width:
            line = (line + " " + word).strip()
            continue
        d.text((x, y), line, font=font, fill=fill)
        y, line = y + size * gap, word or ""
    return y


def sign(s, k, top, bottom, side=(90, 10, 90)):
    """Напис власними піксельними літерами, на прозорому"""
    from PIL import Image, ImageChops
    m = repo_art.letters(s, 1)
    im = Image.new("RGB", (m.width + 3, m.height + 3), (1, 2, 3))
    repo_art.paint(im, m, 1, 1, top, bottom, 1, side)
    x, y, z = ImageChops.difference(im, Image.new("RGB", im.size, (1, 2, 3))).split()
    im.putalpha(ImageChops.lighter(ImageChops.lighter(x, y), z).point(lambda v: 255 * (v > 0)))
    return im.resize((im.width * k, im.height * k), Image.NEAREST)


def marks(d, box, n=round(4 * MM)):
    """Мітки різу навколо прямокутника"""
    x0, y0, x1, y1 = box
    for x in (x0, x1):
        d.line((x, y0 - 2 * n, x, y0 - n), fill=(120, 120, 120), width=2)
        d.line((x, y1 + n, x, y1 + 2 * n), fill=(120, 120, 120), width=2)
    for y in (y0, y1):
        d.line((x0 - 2 * n, y, x0 - n, y), fill=(120, 120, 120), width=2)
        d.line((x1 + n, y, x1 + 2 * n, y), fill=(120, 120, 120), width=2)


def case_page(pics):
    from PIL import Image, ImageDraw
    R = repo_art
    cover = pics.get("cover") or own_cover()
    page = Image.new("RGB", (round(A4[0] * MM), round(A4[1] * MM)), "white")
    w, h, sp = round(CASE[0] * MM), round(CASE[1] * MM), round(SPINE * MM)
    side = (w - sp) // 2
    im = Image.new("RGB", (w, h), R.NIGHT)
    im.paste(front(pics, side, h, True), (w - side, 0))
    # спинка
    hero = pics.get("hero")
    im.paste(shade(crop(hero or cover, side, h), 0.16, 0.10), (0, 0))
    d, m = ImageDraw.Draw(im), round(9 * MM)
    if hero:
        strip = crop(hero, side, round(side * 0.42))
        im.paste(strip, (0, 0))
        y = strip.height + round(8 * MM)
    else:
        y = round(20 * MM)
    logo = pics.get("logo")
    if logo:
        a = logo.convert("RGBA").resize((round(78 * MM), round(78 * MM * logo.height / logo.width)), Image.LANCZOS)
        im.paste(a, ((side - a.width) // 2, y - round(14 * MM)), a)
        y += a.height - round(12 * MM)
    else:
        a = sign("HOTLINE MIAMI", 13, R.CREAM, R.CYAN, R.TEAL)
        im.paste(a, ((side - a.width) // 2, y), a)
        y += a.height + round(8 * MM)
    size = round(3.5 * MM)
    y = text(d, (m, y), INFO["Description"], size, side - 2 * m) + round(4 * MM)
    for s in ("All levels, the epilogue and both bonus levels", "The gameplay of the updated version, 27 masks, 35 achievements", "Nine languages",
              "480i, or 240p for tube TVs", "Memory card saves, DualShock 2 vibration"):
        d.rectangle((m, y + size * 0.35, m + size * 0.45, y + size * 0.8), fill=R.PINK)
        y = text(d, (m + size, y), s, size, side - 2 * m - size) + round(0.8 * MM)
    text(d, (m, h - round(20 * MM)), "Unofficial, non-commercial fan port for PlayStation 2. Made by its owner from their own copy of the game; not for sale or sharing. "
         "Hotline Miami belongs to Dennaton Games and Devolver Digital.", round(2.3 * MM), side - 2 * m, (190, 170, 200))
    # корінець: назва згори вниз
    d.rectangle((side, 0, side + sp, h), fill=R.NIGHT)
    d.line((side, 0, side, h), fill=R.PINK, width=3)
    d.line((side + sp, 0, side + sp, h), fill=R.PINK, width=3)
    top = round(h * PLATE)
    d.rectangle((side, 0, side + sp, top), fill="black")
    a = fitted(pics["spine"], sp * 0.76, top * 0.6) if "spine" in pics else spaced("PS2", 4.6 * MM, 0.1, (255, 255, 255))
    im.paste(a, (side + (sp - a.width) // 2, (top - a.height) // 2), a)
    a = sign("HOTLINE MIAMI", 11, R.CREAM, R.PINK).rotate(-90, expand=True)
    im.paste(a, (side + (sp - a.width) // 2, top + round(9 * MM)), a)
    a = sign("FAN PORT", 6, R.CYAN, R.CYAN, R.TEAL).rotate(-90, expand=True)
    im.paste(a, (side + (sp - a.width) // 2, h - a.height - round(10 * MM)), a)
    x, y = (page.width - w) // 2, (page.height - h) // 2
    page.paste(im, (x, y))
    d = ImageDraw.Draw(page)
    marks(d, (x, y, x + w, y + h), round(2.5 * MM))
    for fold in (side, side + sp):
        for a, b in ((y - round(5 * MM), y - round(1 * MM)), (y + h + round(1 * MM), y + h + round(5 * MM))):
            d.line((x + fold, a, x + fold, b), fill=(180, 180, 180), width=1)
    return page


def disc_page(pics):
    from PIL import Image, ImageDraw
    page = Image.new("RGB", (round(A4[0] * MM), round(A4[1] * MM)), "white")
    n = round(DISC * MM)
    im = disc_face(pics, n)
    a = sign("UNOFFICIAL PS2 PORT", 5, repo_art.CREAM, repo_art.CREAM, (60, 10, 70))
    im.paste(a, ((n - a.width) // 2, round(n * 0.9)), a)
    x, y = (page.width - n) // 2, (page.height - n) // 2
    page.paste(im, (x, y), ring(n, n / 2, HOLE * MM / 2))
    d = ImageDraw.Draw(page)
    for r in (n / 2, HOLE * MM / 2):
        d.ellipse((x + n / 2 - r, y + n / 2 - r, x + n / 2 + r, y + n / 2 + r), outline=(120, 120, 120), width=2)
    return page


def write_pdf(path, pics):
    a, b = case_page(pics), disc_page(pics)
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    a.save(path, "PDF", resolution=300.0, save_all=True, append_images=[b], quality=92)
    return path


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--steam", default="", help="folder of the Steam client with the game's pictures in its cache")
    ap.add_argument("--fetch", action="store_true", help="download missing pictures from Steam's public server")
    ap.add_argument("--logos", default=LOGOS, help="folder with your own front.png and spine.png for the black strip")
    ap.add_argument("--opl", help="root of the USB stick for Open PS2 Loader: writes ART and CFG")
    ap.add_argument("--print", dest="pdf", help="PDF with a DVD case cover and a disc label, A4, to be printed at 100 %%")
    a = ap.parse_args(argv)
    pics = pictures(a.steam, a.fetch)
    print("[opl_art] pictures of the game:", ", ".join(f"{k} {v.width}x{v.height}" for k, v in pics.items()) or "none, drawing our own cover")
    pics.update(own_logos(a.logos))
    for p in (write_opl(a.opl, pics) if a.opl else []) + ([write_pdf(a.pdf, pics)] if a.pdf else []):
        print(f"[opl_art] {p}: {os.path.getsize(p) // 1024 or 1} KB")
    return 0


if __name__ == "__main__":
    sys.exit(main())
