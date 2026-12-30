"""Читання таблиць WAD-порту (HotlineMiami_GL.wad від Abstraction Games) та звірка з exe.

WAD використовується лише як довідник: база проєкту — дані GM-exe. Порт змінив частину даних
(виправлення рівнів, власні об'єкти 870–875, «білі» версії спрайтів замість d3d_set_fog,
додатковий кадр у наборах масок) — усе це фіксується у wad_map.json.

Формати таблиць (поля перевірено звіркою з exe):
  hotline_objects.bin : count, gm_id_to_idx[count], valid, записи по 40 Б:
                        (gm_id, sprite, depth, parent, mask, f5, f6, f7, f8, f9)
  hotline_sprites.bin : count, offsets[count], valid, записи по 148 Б:
                        (gm_id, w, h, xorig, yorig, bbox_l, bbox_r, bbox_t, bbox_b, frames), ім'я @+56
  hotline_rooms.bin   : count, map[count], valid, ids[valid], dup, далі записи:
                        (gm_id, w, h, flags), 8 views × 14, tiles (8 × i32), instances (5 × i32),
                        backgrounds (10 × i32)
"""

import os
import struct

TABLES = ("hotline_objects.bin", "hotline_sprites.bin", "hotline_rooms.bin")


class WadSource:
    """Джерело таблиць: або файл HotlineMiami_GL.wad, або тека з розпакованими GL/*.bin."""

    def __init__(self, path: str):
        self.path = path
        self.entries = None
        if os.path.isdir(path):
            gl = os.path.join(path, "GL") if os.path.isdir(os.path.join(path, "GL")) else path
            wad = os.path.join(path, "HotlineMiami_GL.wad")
            if os.path.isfile(wad):
                self._open_wad(wad)
            else:
                self.dir = gl
        else:
            self._open_wad(path)

    def _open_wad(self, wad: str) -> None:
        self.wad = wad
        with open(wad, "rb") as f:
            data_off, n = struct.unpack("<II", f.read(8))
            self.entries = {}
            for _ in range(n):
                ln = struct.unpack("<I", f.read(4))[0]
                name = f.read(ln).decode("utf-8", errors="replace")
                size, off = struct.unpack("<II", f.read(8))
                self.entries[name.replace("\\", "/")] = (data_off + off, size)

    def read(self, name: str) -> bytes:
        if self.entries is None:
            with open(os.path.join(self.dir, name), "rb") as f:
                return f.read()
        for key, (off, size) in self.entries.items():
            if key.endswith("/" + name) or key == name:
                with open(self.wad, "rb") as f:
                    f.seek(off)
                    return f.read(size)
        raise FileNotFoundError(name)


def _find_dir_file(src: "WadSource", name: str) -> str:
    """Розпакована тека WAD: файл шукаємо в теці GL і на рівень вище (Fonts/*.fnt лежать поруч із GL)."""
    roots = [src.dir, os.path.dirname(os.path.abspath(src.dir))]
    for r in roots:
        for dp, _dn, fn in os.walk(r):
            if name in fn:
                return os.path.join(dp, name)
    raise FileNotFoundError(name)


def read_any(src: "WadSource", name: str) -> bytes:
    """Як WadSource.read, але для розпакованої теки шукає і поза GL (для .fnt)."""
    try:
        return src.read(name)
    except FileNotFoundError:
        if src.entries is not None:
            raise
        with open(_find_dir_file(src, name), "rb") as f:
            return f.read()


# Гліфи кнопок у шрифтах порту (BMFont XML + сторінка <шрифт>_0.png.phyre): коди керівних символів
# і 127–159 — значки геймпадів (PlayStation 1–31, Xbox 8, 11, 12, 128–144). Перевірено візуально 2026-11-09.
GLYPH_FONTS = ("fntDate", "fntScore")
GLYPH_IDS = tuple(range(1, 32)) + tuple(range(127, 160))


def font_page_rgba(phyre: bytes, w: int, h: int):
    """Сторінка шрифту з .png.phyre (ПК-порт, PCGL): RGBA8 у кінці файла, рядки знизу вгору → PIL RGBA."""
    from PIL import Image
    n = w * h * 4
    if len(phyre) < n:
        raise ValueError("сторінка шрифту коротша за RGBA8 %dx%d" % (w, h))
    return Image.frombytes("RGBA", (w, h), phyre[-n:]).transpose(Image.FLIP_TOP_BOTTOM)


def export_font_glyphs(src: "WadSource", out_dir: str, fonts=GLYPH_FONTS, ids=GLYPH_IDS) -> dict:
    """Гліфи кнопок → out_dir/<шрифт>/<код>.png і out_dir/glyphs.json (розміри, зсуви, xadvance).
    Похідне від даних гри — лише в build/ (поза git)."""
    import json
    import re
    meta = {}
    for font in fonts:
        fnt = read_any(src, font + ".fnt").decode("utf-8", errors="replace")
        m = re.search(r'scaleW="(\d+)" scaleH="(\d+)"', fnt)
        page = font_page_rgba(read_any(src, font + "_0.png.phyre"), int(m.group(1)), int(m.group(2)))
        os.makedirs(os.path.join(out_dir, font), exist_ok=True)
        meta[font] = {}
        for c in re.finditer(r'<char id="(\d+)" x="(\d+)" y="(\d+)" width="(\d+)" height="(\d+)" '
                             r'xoffset="(-?\d+)" yoffset="(-?\d+)" xadvance="(\d+)"', fnt):
            i, x, y, w, h, xo, yo, adv = map(int, c.groups())
            if i == ord("T"):   # велика літера: вертикальне вирівнювання гліфів кнопок у рядку тексту
                meta[font]["letter_T"] = {"w": w, "h": h, "xoffset": xo, "yoffset": yo, "xadvance": adv}
            if i not in ids or not w or not h:
                continue
            page.crop((x, y, x + w, y + h)).save(os.path.join(out_dir, font, "%d.png" % i))
            meta[font][i] = {"w": w, "h": h, "xoffset": xo, "yoffset": yo, "xadvance": adv}
    with open(os.path.join(out_dir, "glyphs.json"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(meta, f, indent=1)
    return meta


ATLAS_SIZE = 2048   # AssetScripts/p/player.ags.phyre (PCGL): RGBA8 у кінці файла


def parse_atlas(phyre: bytes, size: int = ATLAS_SIZE) -> list:
    """Атлас спрайтів порту *.ags.phyre (PhyreEngine, кластер «PHYR») → анімації: списки прямокутників (x, y, w, h).

    Розбір — за будовою, без таблиць зсувів: номери підтекстур кадрів (0, 1, 2…; дві анімації можуть ділити одну — тоді номер
    повторюється); перед ними — по 20 байтів на анімацію (кількість кадрів); за ними — імена «/тека/спрайт»; далі n записів по
    24 байти (0, 0, u, v, ширина, висота — float у частках атласу). Порядок анімацій не збігається з порядком імен, тож спрайт
    шукають за розміром, кількістю кадрів і рамкою (find_atlas_sprite)."""
    import re
    hdr = phyre[:len(phyre) - size * size * 4]
    ids = hdr.find(struct.pack("<8I", *range(8)))
    if not phyre.startswith(b"RYHP") or ids < 0:
        raise ValueError("не атлас PhyreEngine")
    m = re.compile(rb"/[ -~]+\0").search(hdr, ids)
    if not m or (m.start() - ids) % 4:
        raise ValueError("атлас: немає імен після номерів підтекстур")
    idx = struct.unpack_from(f"<{(m.start() - ids) // 4}I", hdr, ids)
    n = max(idx) + 1
    if set(idx) != set(range(n)):
        raise ValueError("атлас: номери підтекстур — не поспіль")
    names, p, end = 0, m.start(), 0
    while True:
        m = re.compile(rb"(/[ -~]+\0)\0*").match(hdr, p)
        if not m:
            break
        names, p, end = names + 1, m.end(), m.end(1)
    counts = [struct.unpack_from("<I", hdr, ids - 8 - 20 * k)[0] for k in range(names)][::-1]
    if sum(counts) != len(idx):
        raise ValueError(f"атлас: кадрів {sum(counts)}, номерів підтекстур {len(idx)}")
    for start in range(end, end + 16):   # нулі після останнього імені — вже поля першого запису
        e = [struct.unpack_from("<2I4f", hdr, start + 24 * i) for i in range(n)]
        if all(x[0] == x[1] == 0 and 0 <= x[2] < 1 and 0 <= x[3] < 1 and 0 < x[4] <= 1 and 0 < x[5] <= 1 for x in e):
            break
    else:
        raise ValueError("атлас: таблицю підтекстур не знайдено")
    rects = [tuple(round(v * size) for v in x[2:]) for x in e]
    out, i = [], 0
    for c in counts:
        out.append([rects[k] for k in idx[i:i + c]])
        i += c
    return out


def find_atlas_sprite(phyre: bytes, spr: dict, size: int = ATLAS_SIZE, other=()) -> list:
    """Кадри спрайта spr (запис parse_sprites) з атласу — PIL RGBA. Рядки текстури — знизу вгору; рамка непрозорих
    пікселів має дорівнювати рамці з метаданих, і такий спрайт має бути один. other — кадри (PIL) інших спрайтів того самого
    розміру, уже відомі з exe: їх відкидають за пікселями."""
    from PIL import Image
    page = Image.frombytes("RGBA", (size, size), phyre[-size * size * 4:])
    box = (spr["bbox_left"], spr["bbox_top"], spr["bbox_right"] + 1, spr["bbox_bottom"] + 1)
    hit = []
    for anim in parse_atlas(phyre, size):
        if len(anim) != spr["frames"] or any(r[2:] != (spr["width"], spr["height"]) for r in anim):
            continue
        fr = [page.crop((x, y, x + w, y + h)).transpose(Image.FLIP_TOP_BOTTOM) for x, y, w, h in anim]
        if fr[0].getchannel("A").getbbox() != box or any(fr[0].tobytes() == o.convert("RGBA").tobytes() for o in other):
            continue
        if not any(anim == a for a, _ in hit):   # та сама підтекстура під двома іменами
            hit.append((anim, fr))
    if len(hit) != 1:
        raise ValueError(f"атлас: {spr['name']} — збігів {len(hit)}")
    return hit[0][1]


# власні спрайти порту для накладки Updated: ім'я → атлас
PORT_SPRITES = {"sprOffscreenLock": "player.ags.phyre", "sprAbstraction": "Splash.ags.phyre"}
# у тому самому атласі є спрайт exe такого самого розміру й рамки — відрізняємо за його пікселями
PORT_SPRITES_NOT = {"sprAbstraction": ("sprDevolver",)}


def export_port_sprites(src: "WadSource", out_dir: str, exe_sprites: str) -> list:
    """→ out_dir/<ім'я>.png (кадр 0). exe_sprites — тека спрайтів exe. Похідне від даних гри — лише в build/ (поза git)."""
    from PIL import Image
    os.makedirs(out_dir, exist_ok=True)
    meta = {s["name"]: s for s in parse_sprites(src.read("hotline_sprites.bin"))}
    for name, atlas in PORT_SPRITES.items():
        other = [Image.open(os.path.join(exe_sprites, n, "0.png")) for n in PORT_SPRITES_NOT.get(name, ())]
        find_atlas_sprite(read_any(src, atlas), meta[name], other=other)[0].save(os.path.join(out_dir, name + ".png"))
    return list(PORT_SPRITES)


# анімація збереження порту (D-96): AssetScript з однією текстурою RGBA8 і таблицею кадрів
SAVING = ("savingAnimation.ags.phyre", 128, 64, 11)


def saving_frames(phyre: bytes, w: int, h: int, n: int) -> list:
    """Кадри анімації порту — PIL RGBA. Таблиця — n записів по 24 байти, як в атласі (parse_atlas); рядки текстури — знизу вгору
    (перевірено на loadingAnimation: 35 із 35 кадрів збігаються зі спрайтами exe лише перевернутими)."""
    from PIL import Image
    hdr, page = phyre[:-w * h * 4], Image.frombytes("RGBA", (w, h), phyre[-w * h * 4:])
    for start in range(len(hdr) - 24 * n):
        e = [struct.unpack_from("<2I4f", hdr, start + 24 * i) for i in range(n)]
        if all(x[0] == x[1] == 0 and 0 <= x[2] < 1 and 0 <= x[3] < 1 and 0.01 < x[4] <= 1 and 0.01 < x[5] <= 1 for x in e):
            break
    else:
        raise ValueError("анімація збереження: таблицю кадрів не знайдено")
    r = [(round(x * w), round(y * h), round(fw * w), round(fh * h)) for _, _, x, y, fw, fh in e]
    return [page.crop((x, y, x + fw, y + fh)).transpose(Image.FLIP_TOP_BOTTOM) for x, y, fw, fh in r]


def export_saving_icon(src: "WadSource", out_dir: str) -> int:
    """→ out_dir/savingAnimation/<кадр>.png; кількість кадрів. Похідне від даних гри — лише в build/ (поза git)."""
    name, w, h, n = SAVING
    d = os.path.join(out_dir, "savingAnimation")
    os.makedirs(d, exist_ok=True)
    for k, im in enumerate(saving_frames(read_any(src, name), w, h, n)):
        im.save(os.path.join(d, "%d.png" % k))
    return n


# маска Рассела (D-99): 27-й кадр чотирьох спрайтів масок exe, маска блювотини й шум; спрайт → атлас і його розмір
MASK_FRAMES = {"sprMasks": ("player.ags.phyre", 2048), "sprMaskDropFront": ("player.ags.phyre", 2048),
               "sprMaskDropBack": ("player.ags.phyre", 2048), "sprMasksBig": ("furniture.ags.phyre", 2048)}
COW_MASK, COW_NOISE = ("sprCowMask", "player.ags.phyre", 2048), ("sprCowNoise.ags.phyre", 512, 512, 2)


def _anim_frames(page, anim) -> list:
    from PIL import Image
    return [page.crop((x, y, x + w, y + h)).transpose(Image.FLIP_TOP_BOTTOM) for x, y, w, h in anim]


def _opaque(im) -> tuple:
    """Пікселі без кольору прозорих: в exe й порті він різний."""
    return tuple(p if p[3] else (0, 0, 0, 0) for p in im.convert("RGBA").getdata())


def export_masks(src: "WadSource", out_dir: str, exe_sprites: str) -> list:
    """→ out_dir/<спрайт>/<кадр>.png. Кадр 26 спрайтів масок (решта 26 мають збігатися з exe піксель у піксель — так анімацію й знайдено),
    усі кадри sprCowMask (рамка всіх кадрів разом — як у метаданих) і sprCowNoise. Похідне від даних гри — лише в build/ (поза git)."""
    from PIL import Image
    meta = {s["name"]: s for s in parse_sprites(src.read("hotline_sprites.bin"))}
    atlas, out = {}, {}

    def load(name, size):
        if name not in atlas:
            d = read_any(src, name)
            atlas[name] = (Image.frombytes("RGBA", (size, size), d[-size * size * 4:]), parse_atlas(d, size))
        return atlas[name]

    def same_size(anims, m):
        seen = []
        for a in anims:
            if len(a) == m["frames"] and all(r[2:] == (m["width"], m["height"]) for r in a) and a not in seen:
                seen.append(a)
        return seen
    for name, (file, size) in MASK_FRAMES.items():
        page, anims = load(file, size)
        n = meta[name]["frames"] - 1
        exe = [_opaque(Image.open(os.path.join(exe_sprites, name, "%d.png" % k))) for k in range(n)]
        hit = [f for f in (_anim_frames(page, a) for a in same_size(anims, meta[name])) if [_opaque(x) for x in f[:n]] == exe]
        if len(hit) != 1:
            raise ValueError(f"атлас: {name} — збігів {len(hit)}")
        out[name] = {n: hit[0][n]}
    name, file, size = COW_MASK
    page, anims = load(file, size)
    m = meta[name]
    hit = []
    for a in same_size(anims, m):
        f = _anim_frames(page, a)
        b = [x for x in (i.getchannel("A").getbbox() for i in f) if x]
        if b and (min(x[0] for x in b), min(x[1] for x in b), max(x[2] for x in b) - 1, max(x[3] for x in b) - 1) == \
                (m["bbox_left"], m["bbox_top"], m["bbox_right"], m["bbox_bottom"]):
            hit.append(f)
    if len(hit) != 1:
        raise ValueError(f"атлас: {name} — збігів {len(hit)}")
    out[name] = dict(enumerate(hit[0]))
    file, w, h, n = COW_NOISE
    out["sprCowNoise"] = dict(enumerate(saving_frames(read_any(src, file), w, h, n)))
    for name, frames in out.items():
        os.makedirs(os.path.join(out_dir, name), exist_ok=True)
        for k, im in frames.items():
            im.save(os.path.join(out_dir, name, "%d.png" % k))
    return ["%s %s" % (k, ",".join(map(str, v))) for k, v in out.items()]


def parse_sounds(data: bytes) -> list:
    """hotline_sounds.bin: n, i32 idx[n] (−1 — немає), valid, далі записи по 60 Б: i32 gm_id, i32 0, ім'я файла char[40], i32 гучність
    (0…100: у спільних з exe звуків — та сама, sndShotgun 96 ↔ 0.96), i32 0, i32 1."""
    n = struct.unpack_from("<I", data, 0)[0]
    valid = struct.unpack_from("<I", data, 4 + 4 * n)[0]
    base = 8 + 4 * n
    if len(data) != base + 60 * valid:
        raise ValueError("hotline_sounds.bin: розмір не збігається")
    out = []
    for k in range(valid):
        gm_id, _, name, vol, _, _ = struct.unpack_from("<2i40s3i", data, base + 60 * k)
        path = name.split(b"\0")[0].decode("ascii")
        out.append({"gm_id": gm_id, "name": path.split("/")[-1], "path": path, "volume": vol / 100})
    return out


# власні звуки порту для накладки Updated (D-87): захоплення й зняття цілі
PORT_SOUNDS = ("sndLock", "sndRelease")


def export_port_sounds(src: "WadSource", out_dir: str) -> list:
    """→ out_dir/<ім'я>.wav і sounds.json (gm_id, гучність). Похідне від даних гри — лише в build/ (поза git)."""
    import json
    os.makedirs(out_dir, exist_ok=True)
    meta = {s["name"]: s for s in parse_sounds(src.read("hotline_sounds.bin"))}
    for name in PORT_SOUNDS:
        with open(os.path.join(out_dir, name + ".wav"), "wb") as f:
            f.write(read_any(src, name + ".wav"))
    with open(os.path.join(out_dir, "sounds.json"), "w", encoding="utf-8", newline="\n") as f:
        json.dump([meta[n] for n in PORT_SOUNDS], f, indent=1)
    return list(PORT_SOUNDS)


LANGUAGES = {"English": "en", "French": "fr", "Brazilian": "pt", "Spanish": "es", "Russian": "ru", "German": "de", "Polish": "pl", "Japanese": "ja"}


def parse_localization(data: bytes) -> dict:
    """hotline_localization.bin: u32 рядків на мову, u32 мов; для кожної мови u32 довжина + назва UTF-16 + u32 зміщення блоку; блок —
    u32 номер мови, u32 0, далі записи (u32 довжина в байтах, текст UTF-16, u32 id). → {мова: {id: текст}}. Італійська й «変更履歴» (журнал змін) у
    файлі майже порожні: порт їх у меню не показує — не беруться."""
    import struct
    count, nlang = struct.unpack_from("<II", data, 0)
    p, langs = 8, []
    for _ in range(nlang):
        ln = struct.unpack_from("<I", data, p)[0]
        name = data[p + 4:p + 4 + ln].decode("utf-16-le")
        off = struct.unpack_from("<I", data, p + 4 + ln)[0]
        langs.append((name, off))
        p += 8 + ln
    out = {}
    for li, (name, off) in enumerate(langs):
        if name not in LANGUAGES:
            continue
        end = langs[li + 1][1] if li + 1 < len(langs) else len(data)
        if struct.unpack_from("<II", data, off) != (li, 0):
            raise ValueError(f"hotline_localization.bin: блок {name} не розібрано")
        q, table = off + 8, {0: ""}
        for _ in range(count - 1):
            ln = struct.unpack_from("<I", data, q)[0]
            if ln % 2 or q + 8 + ln > end:
                raise ValueError(f"hotline_localization.bin: блок {name} не розібрано")
            table[struct.unpack_from("<I", data, q + 4 + ln)[0]] = data[q + 4:q + 4 + ln].decode("utf-16-le")
            q += 8 + ln
        out[name] = table
    if "English" not in out:
        raise ValueError("hotline_localization.bin: англійський блок не розібрано")
    return out


def font_page_alpha(phyre: bytes, w: int, h: int):
    """Сторінка шрифту: RGBA8 (шрифти зі значками кнопок — альфа) або L8 → PIL L"""
    from PIL import Image
    if b"RGBA8" in phyre[:4096]:
        return font_page_rgba(phyre, w, h).getchannel("A")
    if b"L8" not in phyre[:4096] or len(phyre) < w * h:
        raise ValueError("сторінка шрифту: невідомий формат")
    return Image.frombytes("L", (w, h), phyre[-w * h:]).transpose(Image.FLIP_TOP_BOTTOM)


def export_lang_fonts(src: "WadSource", out_dir: str, names) -> list:
    """Шрифти порту для інших мов: <шрифт>_INT і <шрифт>_JP (порт бере їх замість <шрифт>, якщо файл є: 0x418a20) → out_dir/<назва>.png і fonts.json:
    {назва: {"line": висота рядка, "glyphs": {код: [x, y, w, h, зсув x, зсув y, крок]}}}"""
    import json
    import re
    meta = {}
    os.makedirs(out_dir, exist_ok=True)
    for n in names:
        for suf in ("_INT", "_JP"):
            try:
                fnt = read_any(src, n + suf + ".fnt").decode("utf-8", errors="replace")
            except (FileNotFoundError, KeyError):
                continue
            c = dict(re.findall(r'(\w+)="(-?\d+)"', re.search(r"<common ([^>]*)/>", fnt)[1]))
            font_page_alpha(read_any(src, n + suf + "_0.png.phyre"), int(c["scaleW"]), int(c["scaleH"])).save(os.path.join(out_dir, n + suf + ".png"))
            g = {}
            for m in re.finditer(r"<char ([^>]*)/>", fnt):
                a = {k: int(v) for k, v in re.findall(r'(\w+)="(-?\d+)"', m[1])}
                g[a["id"]] = [a[k] for k in ("x", "y", "width", "height", "xoffset", "yoffset", "xadvance")]
            meta[n + suf] = {"line": int(c["lineHeight"]), "glyphs": g}
    with open(os.path.join(out_dir, "fonts.json"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(meta, f)
    return sorted(meta)


def parse_objects(data: bytes) -> list:
    n = struct.unpack_from("<I", data, 0)[0]
    valid = struct.unpack_from("<I", data, 4 + n * 4)[0]
    base = 4 + n * 4 + 4
    out = []
    for i in range(valid):
        f = struct.unpack_from("<10i", data, base + i * 40)
        out.append({"index": f[0], "sprite": f[1], "depth": f[2], "parent": f[3], "mask": f[4],
                    "unknown": list(f[5:])})
    return out


def parse_sprites(data: bytes) -> list:
    n = struct.unpack_from("<I", data, 0)[0]
    valid = struct.unpack_from("<I", data, 4 + n * 4)[0]
    base = 4 + n * 4 + 4
    out = []
    for i in range(valid):
        o = base + i * 148
        f = struct.unpack_from("<10i", data, o)
        name = data[o + 56:o + 120].split(b"\0")[0].decode("latin1")
        out.append({"index": f[0], "path": name, "name": name.split("/")[-1],
                    "width": f[1], "height": f[2], "xorig": f[3], "yorig": f[4],
                    "bbox_left": f[5], "bbox_right": f[6], "bbox_top": f[7], "bbox_bottom": f[8],
                    "frames": f[9]})
    return out


def parse_rooms(data: bytes) -> list:
    n = struct.unpack_from("<I", data, 0)[0]
    p = 4 + n * 4
    valid = struct.unpack_from("<I", data, p)[0]
    p += 4 + valid * 4 + 4
    out = []
    for _ in range(valid):
        idx, w, h, flags = struct.unpack_from("<4i", data, p)
        p += 16 + 448
        nt = struct.unpack_from("<I", data, p)[0]
        tiles = [struct.unpack_from("<8i", data, p + 4 + t * 32) for t in range(nt)]
        p += 4 + nt * 32
        ni = struct.unpack_from("<I", data, p)[0]
        inst = [struct.unpack_from("<5i", data, p + 4 + k * 20) for k in range(ni)]
        p += 4 + ni * 20
        nb = struct.unpack_from("<I", data, p)[0]
        p += 4 + nb * 40
        out.append({"index": idx, "width": w, "height": h, "flags": flags,
                    "tiles": tiles, "instances": [{"id": a, "object": b, "x": c, "y": d, "cc": e}
                                                  for a, b, c, d, e in inst]})
    if p != len(data):
        raise ValueError(f"hotline_rooms.bin: {len(data) - p} unread bytes")
    return out


# Кімнати, які порт змінив не заради рівня: 158 rmBikeEnding — ширша під широкий екран разом зі своїм Draw
PORT_ROOMS_SKIP = (158,)


def port_rooms(game: dict, src: WadSource) -> list:
    """Рівні, змінені в порту (D-98): [{index, width, height, instances: [[id, об'єкт, x, y]], tiles: [[x, y, фон, tx, ty, w, h, глибина]] або
    None, якщо плитки ті самі}]. Інстанси — у порядку порту; власних об'єктів порту (870–875) немає: вони обслуговують сенсор, таблиці
    лідерів і швидше малювання (docs/UPDATED_PORT.md). Код створення інстансів у таблиці порту не записано — він береться з exe за id."""
    out = []
    for w in parse_rooms(src.read("hotline_rooms.bin")):
        e = game["rooms"][w["index"]] if w["index"] < len(game["rooms"]) else None
        if not e or w["index"] in PORT_ROOMS_SKIP:
            continue
        inst = [[i["id"], i["object"], i["x"], i["y"]] for i in w["instances"] if i["object"] < len(game["objects"])]
        old = [[i["id"], i["object"], i["x"], i["y"]] for i in e["instances"]]
        keys = ("x", "y", "background", "tile_x", "tile_y", "width", "height", "depth")
        tiles, old_tiles = [list(t) for t in w["tiles"]], [[t[k] for k in keys] for t in e["tiles"]]
        if (inst, w["width"], w["height"], tiles) == (old, e["width"], e["height"], old_tiles):
            continue
        out.append({"index": w["index"], "width": w["width"], "height": w["height"], "instances": inst,
                    "tiles": None if tiles == old_tiles else tiles})
    return out


def compare(game: dict, src: WadSource) -> dict:
    """Звірка exe ↔ WAD. game — результат sections.parse_stream."""
    names = {k: [x["name"] if x else None for x in game[k]] for k in ("objects", "sprites", "rooms")}

    def nm(kind, i):
        lst = names[kind]
        return lst[i] if 0 <= i < len(lst) and lst[i] else None

    # --- об'єкти
    wobj = parse_objects(src.read("hotline_objects.bin"))
    obj = {"same": 0, "differ": [], "port_only": []}
    for o in wobj:
        e = game["objects"][o["index"]] if o["index"] < len(game["objects"]) else None
        if not e:
            obj["port_only"].append(o)
            continue
        fields = ("sprite", "depth", "parent", "mask")
        diff = {f: [e[f], o[f]] for f in fields if e[f] != o[f]}
        if diff:
            obj["differ"].append({"index": o["index"], "name": e["name"], "exe_vs_wad": diff})
        else:
            obj["same"] += 1

    # --- спрайти
    wspr = parse_sprites(src.read("hotline_sprites.bin"))
    spr = {"same": 0, "differ": [], "port_only": []}
    for s in wspr:
        e = game["sprites"][s["index"]] if s["index"] < len(game["sprites"]) else None
        if not e:
            spr["port_only"].append({"index": s["index"], "name": s["name"], "path": s["path"]})
            continue
        ex = (e["name"], e["width"], e["height"], e["xorig"], e["yorig"], e["bbox_left"],
              e["bbox_right"], e["bbox_top"], e["bbox_bottom"], len(e["frames"]))
        wd = (s["name"], s["width"], s["height"], s["xorig"], s["yorig"], s["bbox_left"],
              s["bbox_right"], s["bbox_top"], s["bbox_bottom"], s["frames"])
        if ex == wd:
            spr["same"] += 1
        else:
            spr["differ"].append({"index": s["index"], "exe": ex, "wad": wd})

    # --- кімнати
    wrooms = parse_rooms(src.read("hotline_rooms.bin"))
    rms = {"same": 0, "differ": [], "port_only": []}
    for w in wrooms:
        e = game["rooms"][w["index"]] if w["index"] < len(game["rooms"]) else None
        if not e:
            rms["port_only"].append(w["index"])
            continue
        a = {}
        for i in e["instances"]:
            k = (i["object"], i["x"], i["y"])
            a[k] = a.get(k, 0) + 1
        b = {}
        for i in w["instances"]:
            k = (i["object"], i["x"], i["y"])
            b[k] = b.get(k, 0) + 1
        removed = [k for k in a if a[k] > b.get(k, 0)]
        added = [k for k in b if b[k] > a.get(k, 0)]
        size_diff = (e["width"], e["height"]) != (w["width"], w["height"])
        tiles_diff = len(e["tiles"]) != len(w["tiles"])
        if removed or added or size_diff or tiles_diff:
            fmt = lambda k: {"object": k[0], "name": nm("objects", k[0]), "x": k[1], "y": k[2]}  # noqa: E731
            rms["differ"].append({
                "index": w["index"], "name": e["name"],
                "size_exe": [e["width"], e["height"]], "size_wad": [w["width"], w["height"]],
                "tiles_exe": len(e["tiles"]), "tiles_wad": len(w["tiles"]),
                "removed_in_port": [fmt(k) for k in removed],
                "added_in_port": [fmt(k) for k in added]})
        else:
            rms["same"] += 1

    return {"objects": obj, "sprites": spr, "rooms": rms,
            "id_spaces": "WAD object/sprite/room ids == GM exe indices"}
