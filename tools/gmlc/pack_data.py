#!/usr/bin/env python3
"""Пакування даних гри для рантайму: build/game/gm_data.c, masks.bin, gm_builtin_stubs.c.

    python3 -I tools/gmlc/pack_data.py [-o build/game]

Запускати після codegen_c.py (бере таблицю коду створення інстансів з того самого вводу).
Маски: для спрайтів з precise=1 — біти пікселів з alpha>0 у межах bbox, по кадру (PNG з
build/extracted/sprites/<name>/<n>.png). Похідне від гри — поза git.
"""

import argparse
import json
import os
import re
import sys

TOOLS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)

from gmlc.check_all import EXTRACTED  # noqa: E402
from gmlc.codegen_c import c_string, cident  # noqa: E402
from gmlc import achievements, overlay_assets, pack_lang, updated_rooms  # noqa: E402


def load(name):
    with open(os.path.join(EXTRACTED, name), encoding="utf-8") as f:
        return json.load(f)


def room_arrays(L, pre, i, rm, tiles=True):
    """масиви інстансів і плиток кімнати i"""
    L.append(f"static const GMRoomInstDef {pre}_inst[{max(1, len(rm['instances']))}] = {{")
    for inst in rm["instances"]:
        cc = f"gmi_{i}_{inst['id']}" if inst["creation_code"].strip() else "0"
        L.append(f"    {{ {inst['x']}, {inst['y']}, {inst['object']}, {inst['id']}, {cc} }},")
    if not rm["instances"]:
        L.append("    { 0, 0, -1, -1, 0 },")
    L += ["};", ""]
    if not tiles:
        return
    L.append(f"static const GMTileDef {pre}_tiles[{max(1, len(rm['tiles']))}] = {{")
    for t in rm["tiles"]:
        for k in ("x", "y", "background", "tile_x", "tile_y", "width", "height"):
            assert -32768 <= t[k] <= 32767, f"tile {t['id']} of room {rm['name']}: {k}={t[k]} does not fit into a short"
        L.append(f"    {{ {t['depth']}, {t['id']}, {t['x']}, {t['y']}, {t['background']}, {t['tile_x']}, "
                 f"{t['tile_y']}, {t['width']}, {t['height']} }},")
    if not rm["tiles"]:
        L.append("    { 0, -1, 0, 0, -1, 0, 0, 0, 0 },")
    L += ["};", ""]


def room_def(rm, inst_pre, tile_pre):
    """GMRoomDef кімнати"""
    cc = f"gmr_{cident(rm['name'])}" if rm["creation_code"].strip() else "0"
    views = ", ".join("{ " + ", ".join(str(v[k]) for k in ("visible", "xview", "yview", "wview", "hview", "xport",
                      "yport", "wport", "hport", "hborder", "vborder", "hspeed", "vspeed", "follow")) + " }" for v in rm["views"])
    bgs = ", ".join("{ " + ", ".join(str(b[k]) for k in ("visible", "foreground", "background", "x", "y", "htiled",
                    "vtiled", "hspeed", "vspeed", "stretch")) + " }" for b in rm["backgrounds"])
    return (f'{{ {c_string(rm["name"])}, {rm["width"]}, {rm["height"]}, {rm["speed"]}, {rm["persistent"]}, {rm["color"]}, '
            f'{rm["draw_background_color"]}, {cc}, {rm["views_enabled"]}, {{ {views} }}, {{ {bgs} }}, '
            f'{inst_pre}_inst, {len(rm["instances"])}, {tile_pre}_tiles, {len(rm["tiles"])} }}')


def pack(out_dir):
    from PIL import Image
    ids = load("ids.json")
    objects = {o["index"]: o for o in load("objects.json")}
    sprites = {s["index"]: s for s in overlay_assets.add_port_sprites(EXTRACTED, load("sprites.json"))}
    rooms_meta = load("rooms.json")
    settings = load("settings.json")

    L = ['/* gm_data.c — АВТОГЕН tools/gmlc/pack_data.py. НЕ РЕДАГУВАТИ. Похідне від гри — поза git. */',
         '#include "gm_data.h"', '#include "gm_ids.h"', ""]

    # --- об'єкти
    L.append(f"const GMObjectDef gm_objects[{len(ids['objects'])}] HM_TAB(2) = {{")
    for i, name in enumerate(ids["objects"]):
        o = objects.get(i)
        if not o:
            L.append('    { 0, -1, -1, -100, 0, 0, 0, 0 },')
            continue
        L.append(f'    {{ {c_string(o["name"])}, {o["sprite"]}, {o["mask"]}, {o["parent"]}, {o["depth"]}, '
                 f'{o["solid"]}, {o["visible"]}, {o["persistent"]} }},')
    L += ["};", f"const int gm_object_count = {len(ids['objects'])};", ""]

    # --- спрайти + маски
    masks = bytearray()
    mask_blocks = {}   # індекс спрайта → (зсув, розмір) у masks.bin — для masks_z.bin
    # спрайти накладки Updated (D-73) — у кінці таблиці; пікселі — гліфи шрифтів порту з копії гри
    ovl = [(o, overlay_assets.image(EXTRACTED, o)) for o in overlay_assets.SPRITES]
    text_yorig = text_glyph_yorig()
    for o, img in ovl:
        if img is None:
            print(f"[pack_data] warning: {overlay_assets.glyph_path(EXTRACTED, o)} is missing "
                  f"(extract_all without --wad), {o['name']} is empty")
    n_spr = len(ids["sprites"]) + len(ovl)
    L.append(f"const GMSpriteDef gm_sprites[{n_spr}] HM_TAB(1) = {{")
    for i, name in enumerate(ids["sprites"]):
        s = sprites.get(i)
        if not s:
            L.append("    { 0, 0, 0, 0, 0, 0, -1, 0, -1, 0, 0, -1 },")
            continue
        off = -1
        if s["precise"] and s["frames"]:
            off = len(masks)
            bl, br, bt, bb = s["bbox_left"], s["bbox_right"], s["bbox_top"], s["bbox_bottom"]
            w, h = br - bl + 1, bb - bt + 1
            for n, fr in enumerate(s["frames"]):
                bits = bytearray((w * h + 7) // 8)
                p = fr.get("file") or os.path.join(EXTRACTED, "sprites", s["dir"], f"{n}.png")
                if fr["w"] and fr["h"] and os.path.exists(p):
                    alpha = Image.open(p).convert("RGBA").getchannel("A")
                    px = alpha.load()
                    for yy in range(h):
                        for xx in range(w):
                            sx, sy = bl + xx, bt + yy
                            if sx < fr["w"] and sy < fr["h"] and px[sx, sy] > 0:
                                k = yy * w + xx
                                bits[k >> 3] |= 1 << (k & 7)
                masks += bits
            mask_blocks[i] = (off, len(masks) - off)
        L.append(f'    {{ {c_string(s["name"])}, {s["width"]}, {s["height"]}, {s["xorig"]}, {s["yorig"]}, '
                 f'{s["bbox_left"]}, {s["bbox_right"]}, {s["bbox_top"]}, {s["bbox_bottom"]}, {s["precise"]}, '
                 f'{len(s["frames"])}, {off} }},')
    for o, img in ovl:
        if img is None:
            L.append(f'    {{ {c_string(o["name"])}, 0, 0, 0, 0, 0, -1, 0, -1, 0, 0, -1 }},')
            continue
        bl, br, bt, bb = overlay_assets.bbox(img)
        yo = text_yorig.get(o["glyph"], 0) if o.get("text") else o["yorig"]
        L.append(f'    {{ {c_string(o["name"])}, {img.width}, {img.height}, {o["xorig"]}, {yo}, '
                 f'{bl}, {br}, {bt}, {bb}, 0, {o.get("frames", 1)}, -1 }},')
    L += ["};", f"const int gm_sprite_count = {n_spr};", ""]
    with open(os.path.join(out_dir, "masks.bin"), "wb") as f:
        f.write(masks)
    write_masks_z(os.path.join(out_dir, "masks_z.bin"), masks, mask_blocks, n_spr)

    # --- кімнати
    rooms_by_index = {r["index"]: r for r in rooms_meta["rooms"]}
    room_defs = []
    for i in range(len(ids["rooms"])):
        r = rooms_by_index.get(i)
        rm = None
        if r:
            with open(os.path.join(EXTRACTED, "rooms", r["file"]), encoding="utf-8") as f:
                rm = json.load(f)
        room_defs.append(rm)
    upd = updated_rooms.build(EXTRACTED, room_defs)
    for i, rm in enumerate(room_defs):
        if rm:
            longer = [u["tiles"] for u in upd if u["index"] == i]
            room_arrays(L, f"s_room{i}", i, dict(rm, tiles=longer[0]) if longer else rm)

    L.append(f"const GMRoomDef gm_rooms[{len(ids['rooms'])}] = {{")
    for i, rm in enumerate(room_defs):
        if rm is None:
            L.append("    { 0 },")
            continue
        L.append("    " + room_def(rm, f"s_room{i}", f"s_room{i}") + ",")
    L += ["};", f"const int gm_room_count = {len(ids['rooms'])};", ""]

    # --- рівні, змінені в порту (D-98): повний другий опис; плитки — спільні, якщо ті самі. Немає wad_rooms.json — лише рівні exe
    last_upd = 0
    for rm in upd:
        room_arrays(L, f"s_uroom{rm['index']}", rm["index"], rm, tiles=False)
        last_upd = max([last_upd] + [x["id"] for x in rm["instances"]])
    L.append(f"const GMRoomDef gm_rooms_upd[{max(1, len(upd))}] = {{")
    L += ["    " + room_def(rm, f"s_uroom{rm['index']}", f"s_room{rm['index']}") + "," for rm in upd] or ["    { 0 },"]
    L += ["};", f"const short gm_rooms_upd_index[{max(1, len(upd))}] = {{ {', '.join(str(rm['index']) for rm in upd) or '-1'} }};",
          f"const int gm_rooms_upd_count = {len(upd)};",
          f"const int gm_last_instance_id_upd = {max(last_upd, settings['last_instance_id'])};", ""]

    # --- фони (метадані) та шрифти (метрики гліфів: x, y, w, h, крок курсора, зсув малювання)
    bgs = {b["index"]: b for b in load("backgrounds.json")}
    L.append(f"const GMBackgroundDef gm_backgrounds[{max(1, len(ids['backgrounds']))}] = {{")
    for i, name in enumerate(ids["backgrounds"]):
        b = bgs.get(i)
        L.append(f'    {{ {c_string(b["name"])}, {b["width"]}, {b["height"]} }},' if b else "    { 0, 0, 0 },")
    L += ["};", ""]
    fonts = {f["index"]: f for f in load("fonts.json")}
    names_f = list(ids["fonts"])
    achievements.write(EXTRACTED, os.path.join(out_dir, "gm_achieve.inc"))   # до мов: назви досягнень теж перекладаються (loc/extract.py)
    for old, new, m, atlas, glyphs, kind in pack_lang.fonts(EXTRACTED):   # шрифти інших мов (D-101, D-105)
        if new in fonts:
            continue
        fonts[new] = dict(m, name=f"{m['name']}_{kind}", glyphs=glyphs, range_last=255, texture_width=atlas.width, texture_height=atlas.height)
        names_f += [""] * (new + 1 - len(names_f))
        names_f[new] = f"{m['name']}_{kind}"
    pack_lang.write(EXTRACTED, os.path.join(out_dir, "gm_lang.inc"), len(ids["fonts"]))
    jf = [i for i, _ in pack_lang.ja_fonts(EXTRACTED)]
    if jf:   # коди 128–255 дістають знаки в грі (src/gm/lang.c: ja_slot)
        L += ["/* На PS2 — серед сталих: пам'ять там звичайна, а в .bss таблиця зсунула б купу (tools/ps2_linkfile.py) */", "#ifdef _EE", "const", "#endif",
              f"short gm_ja_glyphs[{len(jf)}][256][6] = {{ {{ {{ 1 }} }} }};"]
        L += [f"#define s_font{i}_glyphs gm_ja_glyphs[{k}]" for k, i in enumerate(jf)]
    for i, f in fonts.items():
        if i in jf:
            continue
        L.append(f"static const short s_font{i}_glyphs[256][6] = {{")
        L.append("    " + ", ".join("{" + ",".join(str(v) for v in g) + "}" for g in f["glyphs"]))
        L.append("};")
    L.append(f"const GMFontDef gm_fonts[{max(1, len(names_f))}] = {{")
    for i, name in enumerate(names_f):
        f = fonts.get(i)
        L.append(f'    {{ {c_string(f["name"])}, {f["size"]}, {f["bold"]}, {f["italic"]}, {f["range_first"]}, '
                 f'{f["range_last"]}, {f["texture_width"]}, {f["texture_height"]}, s_font{i}_glyphs }},'
                 if f else "    { 0 },")
    L += ["};", ""]

    order = rooms_meta["room_order"]
    L.append(f"const int gm_room_order[{len(order)}] = {{ {', '.join(map(str, order))} }};")
    L.append(f"const int gm_room_order_count = {len(order)};")
    L.append(f"const int gm_last_instance_id = {settings['last_instance_id']};")
    for kind, var in (("sounds", "gm_sound"), ("backgrounds", "gm_background"), ("fonts", "gm_font")):
        names = names_f if kind == "fonts" else ids[kind] + (list(overlay_assets.SOUNDS) if kind == "sounds" else [])
        L.append(f"const char *const {var}_names[{max(1, len(names))}] = {{ "
                 + ", ".join(c_string(n) if n else "0" for n in names) + " };")
        L.append(f"const int {var}_count = {len(names)};")
    # шляхи-ресурси: у HM лише порожні слоти. Номер першого path_add = кількість слотів (раннер 0x4abeec)
    if any(ids["paths"]):
        raise SystemExit("pack_data: game paths present — path resources are not supported (tools/gm7dec/sections.py)")
    L.append(f"const int gm_path_slots = {len(ids['paths'])};")
    with open(os.path.join(out_dir, "gm_data.c"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(L) + "\n")
    return {"masks_bytes": len(masks), "rooms": sum(1 for r in room_defs if r)}


def write_masks_z(path, masks, blocks, n_spr):
    """masks_z.bin — ті самі маски, стиснуті окремо для кожного спрайта (розпаковка на вимогу в рантаймі; на PS2
    замість 2.5 МБ masks.bin у RAM). Формат (LE): "HMMZ", u32 n_spr, n_spr × (u32 zoff, u32 zsize, u32 rawsize),
    далі блоки zlib. Без маски — нулі."""
    import struct
    import zlib
    hdr = bytearray(b"HMMZ") + struct.pack("<I", n_spr)
    blobs = bytearray()
    base = 8 + 12 * n_spr
    for i in range(n_spr):
        if i in blocks:
            off, size = blocks[i]
            z = zlib.compress(bytes(masks[off:off + size]), 9)
            hdr += struct.pack("<III", base + len(blobs), len(z), size)
            blobs += z
        else:
            hdr += struct.pack("<III", 0, 0, 0)
    with open(path, "wb") as f:
        f.write(hdr)
        f.write(blobs)


def text_glyph_yorig() -> dict:
    """Гліф кнопки в рядку fntScore exe: yorig = (yoffset 'T' − yoffset гліфа у порту) − верх 'T' у шрифті exe.
    Ширина гліфа = xadvance порту (перевіряється). Порожньо, якщо гліфи порту не витягнуто."""
    from PIL import Image
    p = os.path.join(EXTRACTED, "wad_glyphs", "glyphs.json")
    if not os.path.exists(p):
        return {}
    with open(p, encoding="utf-8") as f:
        meta = json.load(f)[overlay_assets.TEXT_GLYPH_FONT]
    gmf = [f for f in load("fonts.json") if f["name"] == overlay_assets.TEXT_GLYPH_GM_FONT][0]
    gx, gy, gw, gh = gmf["glyphs"][ord("T")][:4]
    tex = Image.open(os.path.join(EXTRACTED, "fonts", re.sub(r"[^A-Za-z0-9_.-]", "_", gmf["name"]) + ".png")).convert("L")
    rows = [r for r in range(gh) if any(tex.getpixel((gx + c, gy + r)) for c in range(gw))]
    gm_top = rows[0]
    out = {}
    for g, m in meta.items():
        if g == "letter_T":
            continue
        if m["xadvance"] != m["w"] or m["xoffset"] != 0:
            raise ValueError(f"glyph {g}: xadvance/xoffset do not match its width, the layout of the line would differ")
        out[int(g)] = (meta["letter_T"]["yoffset"] - m["yoffset"]) - gm_top
    return out


def pack_textures(out_dir):
    """textures.bin: усі кадри спрайтів, фони й текстури шрифтів як zlib(RGBA).

    Формат (little-endian): "HMTX", u32 count, далі count записів по 20 Б
    (u8 kind: 0 спрайт / 1 фон / 2 шрифт, u8 0, u16 index, u16 frame, u16 w, u16 h, u16 0,
     u32 offset, u32 zsize), далі блоки даних. Шрифти: альфа-карта → білий RGBA."""
    import struct
    import zlib
    from PIL import Image
    entries, blobs = [], bytearray()

    def add(kind, index, frame, img):
        nonlocal blobs
        img = img.convert("RGBA")
        z = zlib.compress(img.tobytes(), 6)
        entries.append((kind, index, frame, img.width, img.height, len(blobs), len(z)))
        blobs += z

    for s in overlay_assets.add_port_sprites(EXTRACTED, load("sprites.json")):
        for n, fr in enumerate(s["frames"]):
            p = fr.get("file") or os.path.join(EXTRACTED, "sprites", s["dir"], f"{n}.png")
            if fr["w"] and fr["h"] and os.path.exists(p):
                add(0, s["index"], n, Image.open(p))
    base = len(load("ids.json")["sprites"])
    for k, o in enumerate(overlay_assets.SPRITES):   # спрайти накладки Updated (D-73): гліфи шрифтів порту
        for n in range(o.get("frames", 1)):
            img = overlay_assets.image(EXTRACTED, o, n)
            if img is not None:
                add(0, base + k, n, img)
    for b in load("backgrounds.json"):
        p = os.path.join(EXTRACTED, "backgrounds", re.sub(r"[^A-Za-z0-9_.-]", "_", b["name"]) + f"__{b['index']}.png")
        if os.path.exists(p):
            add(1, b["index"], 0, Image.open(p))
            for k in (1, 2):   # копії для режиму Рассела (D-99)
                add(1, b["index"] + k * len(load("ids.json")["backgrounds"]), 0, overlay_assets.cow_background(Image.open(p), k == 2))
    for f in load("fonts.json"):
        p = os.path.join(EXTRACTED, "fonts", re.sub(r"[^A-Za-z0-9_.-]", "_", f["name"]) + ".png")
        if os.path.exists(p):
            a = Image.open(p).convert("L")
            white = Image.new("RGBA", a.size, (255, 255, 255, 0))
            white.putalpha(a)
            add(2, f["index"], 0, white)
    for new, atlas in {new: atlas for _, new, _, atlas, _, _ in pack_lang.fonts(EXTRACTED)}.items():
        white = Image.new("RGBA", atlas.size, (255, 255, 255, 0))
        white.putalpha(atlas)
        add(2, new, 0, white)
    hdr = bytearray(b"HMTX") + struct.pack("<I", len(entries))
    base = len(hdr) + 20 * len(entries)
    for kind, index, frame, w, h, off, zs in entries:
        hdr += struct.pack("<BBHHHHHII", kind, 0, index, frame, w, h, 0, base + off, zs)
    with open(os.path.join(out_dir, "textures.bin"), "wb") as fo:
        fo.write(hdr)
        fo.write(blobs)
    return len(entries), base + len(blobs)


def to_ps2_texture(rgba, w, h):
    """Перетворення кадру RGBA (bytes, w*h*4) у формат PS2 без втрат.

    Повертає (fmt, stride, ncolors, raw): fmt 1 — T8 (≤ 256 різних RGBA): raw = CLUT 256×RGBA
    (справжня 8-бітна альфа, за зростанням u32-значення кольору, без CSM1-свізлу) + індекси stride×h;
    fmt 0 — CT32: raw = RGBA stride×h×4. Рядок доповнюється до stride (T8 — кратно 16,
    CT32 — кратно 4, щоб передача в GS була кратна 16 Б) повтором останнього стовпчика.
    Свізл CLUT і шкала альфи GS (0x80 = 1.0) — справа рантайму (src/platform/ps2)."""
    import struct
    px = memoryview(bytes(rgba)).cast("I")   # RGBA little-endian як u32
    colors = set(px)
    if len(colors) <= 256:
        order = sorted(colors)
        pal = {c: n for n, c in enumerate(order)}
        idx = bytes(map(pal.__getitem__, px))
        stride = (w + 15) & ~15
        clut = bytearray(1024)
        for n, c in enumerate(order):
            clut[4 * n:4 * n + 4] = struct.pack("<I", c)
        out = bytearray()
        for y in range(h):
            row = idx[y * w:(y + 1) * w]
            out += row + bytes([row[-1]]) * (stride - w)
        return 1, stride, len(pal), bytes(clut) + bytes(out)
    stride = (w + 3) & ~3
    out = bytearray()
    for y in range(h):
        row = rgba[y * w * 4:(y + 1) * w * 4]
        out += row + row[-4:] * (stride - w)
    return 0, stride, 0, bytes(out)


# Усе, що гра розпаковує від старту до головного меню (hm_gssim --logo, 1000 кадрів): заставки Devolver, Abstraction Games і Dennaton
# (спрайти spl*), фон і шрифт меню. Ці потоки лежать у файлі першими й лишаються в ELF; решту release читає з art.bin, доки йдуть заставки
# (src/platform/ps2/res_load.c). Пропущена тут текстура — не помилка: гра дочекається її з файла.
BOOT_SPRITES = {"sprDevolver", "sprScanlines", "sprUpdAbstraction", "sprTitle", "sprPalmTrees", "sprNoise"}
BOOT_FONTS = {"fntMenu"}
ART_HEAD = 2048   # заголовок art.bin — сектор DVD: далі дані вирівняно на сектори флешки й диска


def is_boot_texture(kind, index, sprites, fonts):
    if kind == 0:
        name = sprites.get(index, "")
        return name in BOOT_SPRITES or name.startswith("spl")
    return kind == 2 and fonts.get(index) in BOOT_FONTS


def split_art(full, split, segs):
    """(частина в ELF, art.bin): повний textures_ps2.bin, розрізаний на межі split. Заголовок art.bin — "HMAR" і ArtInfo (res_load.h): CRC-32
    частини з ELF, довжина решти без шрифтів мов, split, межі шрифтів кожного набору мов від split (pack_lang.KINDS): у грі в пам'яті — лише
    набір вибраної мови. Файл від іншої збірки гра відхилить."""
    import struct
    import zlib
    boot, rest = full[:split], full[split:]
    assert segs[-1] == len(rest)
    return boot, struct.pack(f"<4sIII{len(segs)}I", b"HMAR", zlib.crc32(boot), segs[0], split, *segs).ljust(ART_HEAD, b"\0") + rest


def pack_textures_ps2(out_dir):
    """textures_ps2.bin — ті самі текстури, що й textures.bin, у форматі для GS (див. to_ps2_texture).

    Формат (little-endian): "HMP2", u32 count, далі count записів по 24 Б
    (u8 kind, u8 fmt, u16 index, u16 frame, u16 w, u16 h, u16 stride, u32 offset, u32 zsize, u32 rawsize),
    далі блоки zlib. Джерело — щойно записаний textures.bin (той самий набір і порядок записів); блоки заставок і меню — перші, шрифти інших
    мов — останні, набір за набором.
    Той самий файл двома частинами — textures_boot.bin (для ELF) і art.bin; розміри для data.S — art.inc."""
    import struct
    import zlib
    with open(os.path.join(out_dir, "textures.bin"), "rb") as f:
        src = f.read()
    assert src[:4] == b"HMTX"
    n = struct.unpack_from("<I", src, 4)[0]
    ids = load("ids.json")["sprites"]
    sprites = {s["index"]: s["name"] for s in load("sprites.json")}
    sprites.update({len(ids) + k: o["name"] for k, o in enumerate(overlay_assets.SPRITES)})
    fonts = {f["index"]: f["name"] for f in load("fonts.json")}
    langs = {new: pack_lang.KINDS.index(kind) for _, new, _, _, _, kind in pack_lang.fonts(EXTRACTED)}
    entries, parts, same, stats = [], [bytearray() for _ in range(2 + len(pack_lang.KINDS))], {}, [0, 0]
    for k in range(n):
        kind, _, index, frame, w, h, _, off, zs = struct.unpack_from("<BBHHHHHII", src, 8 + 20 * k)
        fmt, stride, _, raw = to_ps2_texture(zlib.decompress(src[off:off + zs]), w, h)
        z = zlib.compress(raw, 9)
        n_part = 0 if is_boot_texture(kind, index, sprites, fonts) else 2 + langs[index] if kind == 2 and index in langs else 1
        part = parts[n_part]
        if (n_part, z) not in same:   # однакові картинки (у грі кілька пар однакових шрифтів) — один потік
            same[n_part, z] = len(part)
            part += z
        entries.append((kind, fmt, index, frame, w, h, stride, n_part, same[n_part, z], len(z), len(raw)))
        stats[fmt] += 1
    hdr = bytearray(b"HMP2") + struct.pack("<I", len(entries))
    base = len(hdr) + 24 * len(entries)
    for part in parts[1:]:   # набори мов читаються окремо — з межі сектора
        part += bytes(-len(part) % 2048)
    start = [base + sum(map(len, parts[:k])) for k in range(len(parts) + 1)]
    split, segs = start[1], [x - start[1] for x in start[2:]]
    for kind, fmt, index, frame, w, h, stride, n_part, off, zs, rs in entries:
        hdr += struct.pack("<BBHHHHHIII", kind, fmt, index, frame, w, h, stride, start[n_part] + off, zs, rs)
    full = bytes(hdr) + b"".join(parts)
    head, art = split_art(full, split, segs)
    for name, data in (("textures_ps2.bin", full), ("textures_boot.bin", head), ("art.bin", art)):
        path = os.path.join(out_dir, name)
        if os.path.exists(path):
            os.unlink(path)   # новий файл, а не запис у старий: art.bin поруч зі старими ELF — жорстке посилання
        with open(path, "wb") as fo:
            fo.write(data)
    with open(os.path.join(out_dir, "art.inc"), "w", encoding="utf-8", newline="\n") as fo:
        fo.write(f"/* АВТОГЕН tools/gmlc/pack_data.py: розміри для src/platform/ps2/data.S */\n"
                 f".set HM_ART_SPLIT, {split}\n.set HM_ART_SIZE, {segs[0]}\n.set HM_ART_CRC, {zlib.crc32(head)}\n.set HM_ART_ALL, {segs[-1]}\n"
                 f".macro HM_ART_LANGS\n    .word {', '.join(map(str, segs))}\n.endm\n")
    return {"t8": stats[1], "ct32": stats[0], "bytes": len(full), "boot": split}


def stubs(out_dir):
    """Слабкі заглушки для всіх вбудованих функцій, які викликає гра: справжні реалізації
    в src/gm/builtins*.c їх перекривають. Заглушка повідомляє про виклик (один раз на функцію)."""
    with open(os.path.join(out_dir, "gm_ids.h"), encoding="utf-8") as f:
        hdr = f.read()
    names = re.findall(r"^GMValue gmb_(\w+)\(GMCtx \*ctx, int argc, const GMValue \*argv\);", hdr, re.M)
    L = ['/* АВТОГЕН tools/gmlc/pack_data.py: слабкі заглушки вбудованих функцій */', '#include "gm_ids.h"',
         "void gm_unimplemented(const char *name, int *seen);", ""]
    for n in names:
        L.append(f"__attribute__((weak)) GMValue gmb_{n}(GMCtx *ctx, int argc, const GMValue *argv) {{ "
                 f"static int seen; (void)ctx; (void)argc; (void)argv; gm_unimplemented(\"{n}\", &seen); return GM_UNDEF; }}")
    with open(os.path.join(out_dir, "gm_builtin_stubs.c"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(L) + "\n")
    return len(names)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-o", "--out", default=os.path.join(ROOT, "build", "game"))
    a = ap.parse_args()
    r = pack(a.out)
    n = stubs(a.out)
    nt, tb = pack_textures(a.out)
    p2 = pack_textures_ps2(a.out)
    print(f"[pack_data] → {a.out}: rooms {r['rooms']}, masks {r['masks_bytes']} B, stubs of built-in functions {n}, "
          f"textures {nt} ({tb // 1024} KB); PS2: T8 {p2['t8']}, CT32 {p2['ct32']} ({p2['bytes'] // 1024} KB, {p2['boot'] // 1024} KB of them in a release ELF)")


if __name__ == "__main__":
    main()
