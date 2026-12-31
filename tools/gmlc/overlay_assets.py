"""Спрайти накладки Updated (D-73): опис у git, пікселі — з копії гри під час збірки.

Значки кнопок PlayStation — гліфи шрифтів ПК-порту (fntDate / fntScore, коди 1–31), які
tools/gm7dec/extract_all.py --wad витягує в build/extracted/wad_glyphs/. Тут лише вибір гліфа й точка
прив'язки; самі зображення (похідні від гри) у git не потрапляють.

Значок над стрілкою sprArrow: на ПК над стрілкою — гліф 8 (A) шрифту fntDate, 11×11 (розмір збігається з
виміряним з відео автора, 2026-11-09); у розкладці PS — гліф 2 (×) того самого шрифту. Точка прив'язки —
з метаданих спрайта порту AG/sprCrossButtonPS3 (11×11, origin (5, 25)), що відповідає виміряному положенню:
та сама точка, що й у стрілки, верх значка ~14 px вище верху стрілки.
"""

import json
import os

SPRITES = [
    {"name": "sprUpdCrossButton", "font": "fntDate", "glyph": 2, "xorig": 5, "yorig": 25},
]

# Гліфи кнопок у тексті (тексти Updated): шрифт порту fntScore — той самий масштаб, що й fntScore exe
# (ширина літер 11 px в обох). Точку прив'язки по вертикалі рахує pack_data з даних: у порту гліф стоїть на
# (yoffset літери 'T' − yoffset гліфа) px вище верху літери; верх літери в шрифті exe — з його текстури.
TEXT_GLYPH_FONT, TEXT_GLYPH_GM_FONT = "fntScore", "fntScore"
for _g in (2, 14, 15, 26, 27, 28):   # updated_text.GLYPHS_USED
    SPRITES.append({"name": "sprUpdGlyph%d" % _g, "font": TEXT_GLYPH_FONT, "glyph": _g, "xorig": 0,
                    "yorig": None, "text": True})
# Стрілка до захопленої цілі за краєм екрана (D-87): спрайт порту AG/sprOffscreenLock, 11×11, вістря вгору; точка прив'язки (4, 0) —
# з його метаданих (gm7dec/wad.py: export_port_sprites). Останнім: номери решти спрайтів накладки не зсуваються.
SPRITES.append({"name": "sprUpdOffscreenLock", "wad_sprite": "sprOffscreenLock", "xorig": 4, "yorig": 0})
for _g in (1, 16, 23):   # екран CONTROLS (D-89): ○, лівий стік, START
    SPRITES.append({"name": "sprUpdGlyph%d" % _g, "font": TEXT_GLYPH_FONT, "glyph": _g, "xorig": 0, "yorig": None, "text": True})
# Заставка Abstraction Games (D-94): спрайт порту AG/sprAbstraction, 1200×768, точка прив'язки — з його метаданих, як у sprDevolver
SPRITES.append({"name": "sprUpdAbstraction", "wad_sprite": "sprAbstraction", "xorig": 600, "yorig": 384})
# Значок збереження (D-96): анімація порту savingAnimation, 11 кадрів 27×21; точка прив'язки — правий нижній кут, бо порт ставить його на
# 0.925 ширини й висоти екрана (0x425a10)
SPRITES.append({"name": "sprUpdSaving", "wad_sprite": "savingAnimation", "frames": 11, "xorig": 27, "yorig": 21})
# SPRITES більше не доповнювати: спрайти, створені під час гри, нумеруються після таблиці, і їхні номери входять у стан гри — хеші старих
# записів і журналів консолі перестали б збігатися. Нові — на порожні місця таблиці exe (видалені ресурси), HOLES.
# Маска Рассела (D-99): маска блювотини (1484 порту) і шум на весь екран (1485); точки прив'язки — з метаданих порту
HOLES = {6: {"name": "sprUpdCowMask", "wad_sprite": "sprCowMask", "frames": 4, "xorig": 14, "yorig": 14},
         7: {"name": "sprUpdCowNoise", "wad_sprite": "sprCowNoise", "frames": 2, "xorig": 0, "yorig": 0}}
# спрайти масок exe, яким порт додав 27-й кадр (gm7dec/wad.py: export_masks)
MASK_FRAMES = ("sprMasks", "sprMaskDropFront", "sprMaskDropBack", "sprMasksBig")


# Значки досягнень (D-97) — з кешу Steam (gm7dec/steam_icons.py): 35 у порядку TABLE і «ще не відкрито»; малі — для плашки під час гри
ACH_ICONS = ((8, "sprUpdAchievement", "", 36, 32), (9, "sprUpdAchievementMini", "m", 35, 16))   # місце, назва, префікс файла, кадрів, розмір


def add_ach_icons(extracted: str, sprites: list) -> None:
    for k, name, prefix, n, size in ACH_ICONS:
        files = [os.path.join(extracted, "steam_icons", f"{prefix}{i}.png") for i in range(n)]
        if not all(os.path.exists(p) for p in files):
            continue   # немає — плитки без малюнка (achieve.c)
        if any(s["index"] == k for s in sprites):
            raise ValueError(f"sprite {k} is not empty in the exe")
        sprites.append({"index": k, "name": name, "dir": "", "width": size, "height": size, "xorig": 0, "yorig": 0, "bbox_left": 0,
                        "bbox_right": size - 1, "bbox_top": 0, "bbox_bottom": size - 1, "precise": 0,
                        "frames": [{"w": size, "h": size, "file": p} for p in files]})


def add_port_sprites(extracted: str, sprites: list) -> list:
    """sprites (sprites.json) з 27-м кадром масок і спрайтами HOLES: у кадрів порту — свій шлях (ключ file). Немає файлів порту — без змін
    (масок 26)."""
    add_ach_icons(extracted, sprites)
    paths = {n: os.path.join(extracted, "wad_sprites", n, "26.png") for n in MASK_FRAMES}
    if not all(os.path.exists(p) for p in paths.values()):
        return sprites
    for s in sprites:
        if s["name"] in paths:
            if len(s["frames"]) != 26:
                raise ValueError(f"{s['name']}: {len(s['frames'])} frames, expected 26")
            s["frames"].append(dict(s["frames"][0], file=paths[s["name"]]))
    used = {s["index"] for s in sprites}
    for k, o in HOLES.items():
        if k in used:
            raise ValueError(f"sprite {k} is not empty in the exe")
        im = [image(extracted, o, n) for n in range(o["frames"])]
        b = [bbox(x) for x in im if x.getchannel("A").getbbox()]
        sprites.append({"index": k, "name": o["name"], "dir": "", "width": im[0].width, "height": im[0].height, "xorig": o["xorig"],
                        "yorig": o["yorig"], "bbox_left": min(x[0] for x in b), "bbox_right": max(x[1] for x in b),
                        "bbox_top": min(x[2] for x in b), "bbox_bottom": max(x[3] for x in b), "precise": 0,
                        "frames": [{"w": x.width, "h": x.height, "file": glyph_path(extracted, o, n)} for n, x in enumerate(im)]})
    return sprites


# Режим Рассела: плитки малює шейдер CowMaskFP порту (docs/UPDATED_PORT.md). Кожен фон має дві копії: номер + n — сіра, номер + 2n —
# сіра з інверсією (плитки з глибиною > 0), n — кількість фонів (draw.c: gm_draw_tiles_cow). Формула — ще й у cowmask.c (спрайти).
def cow_level(r: int, g: int, b: int) -> int:
    t = 30 * r + 59 * g + 11 * b   # t · 25500; 0.15 t / (1.15 − t) · 255 із заокругленням — у цілих, однаково в C і тут
    d = 29325 - t
    return (153 * t + 2 * d) // (4 * d)


def cow_background(img, invert: bool):
    """PIL RGBA копії фону. Прозорі пікселі — без кольору: тоді background0 має до 256 кольорів і на PS2 лягає в T8 (336 КБ, а не 1344)."""
    px, out, memo = img.convert("RGBA"), img.convert("RGBA").copy(), {}

    def conv(p):
        if not p[3]:
            return (0, 0, 0, 0)
        w = cow_level(*p[:3])
        if invert and w < 128:
            w = 255 - w
        return (w, w, w, p[3])
    out.putdata([memo[p] if p in memo else memo.setdefault(p, conv(p)) for p in px.getdata()])
    return out


# Звуки порту (D-87): захоплення й зняття цілі; індекси — після звуків exe (71, 72 — ті самі, що в порту). Файли — gm7dec/wad.py: export_port_sounds.
SOUNDS = ("sndLock", "sndRelease")


def sounds(extracted: str) -> list:
    """[(ім'я, шлях, гучність 0…1)]; шлях None — файла немає (extract_all без --wad): звук є, але мовчить."""
    d = os.path.join(extracted, "wad_sounds")
    vol = {}
    if os.path.exists(os.path.join(d, "sounds.json")):
        with open(os.path.join(d, "sounds.json"), encoding="utf-8") as f:
            vol = {s["name"]: s["volume"] for s in json.load(f)}
    paths = [(n, os.path.join(d, n + ".wav")) for n in SOUNDS]
    return [(n, p if n in vol and os.path.exists(p) else None, vol.get(n, 1.0)) for n, p in paths]


def glyph_path(extracted: str, spec: dict, frame: int = 0) -> str:
    if "frames" in spec:
        return os.path.join(extracted, "wad_sprites", spec["wad_sprite"], "%d.png" % frame)
    if "wad_sprite" in spec:
        return os.path.join(extracted, "wad_sprites", spec["wad_sprite"] + ".png")
    return os.path.join(extracted, "wad_glyphs", spec["font"], "%d.png" % spec["glyph"])


def image(extracted: str, spec: dict, frame: int = 0):
    """PIL RGBA гліфа або None, якщо гліфи не витягнуто (немає --wad під час extract_all)."""
    from PIL import Image
    p = glyph_path(extracted, spec, frame)
    return Image.open(p).convert("RGBA") if os.path.exists(p) else None


def bbox(img):
    """(left, right, top, bottom) непрозорих пікселів."""
    b = img.getchannel("A").getbbox()
    return b[0], b[2] - 1, b[1], b[3] - 1
