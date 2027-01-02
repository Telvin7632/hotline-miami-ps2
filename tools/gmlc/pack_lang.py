"""Мови в збірці (R8, D-101; R8.9, D-105): переклади → build/game/gm_lang.inc і шрифти.

  * українська — lang/uk.po, шрифти — копії шрифтів exe з намальованою кирилицею (loc/cyrillic.py);
  * решта сім — рядки порту Updated з копії гри (loc/port.py: build/extracted/wad_lang.json) і його ж шрифти: *_INT для шести європейських мов,
    *_JP для японської. Шість мов ділять одне кодування: ASCII і 128 знаків INT_CHARS за кодами 128–255, тож і набір шрифтів у них один.
    Японська має ≈ 780 знаків: у тексті знак — номер із двох байтів, а однобайтові коди знаки дістають уже в грі (lang.c: ja_slot). У кожному
    японському шрифті — лише ті знаки, які ним малюють (ja_chars): повний набір в усіх шрифтах — 820 КБ стиснених текстур.

Тексти мов стиснуто: у грі розпаковується лише вибрана (src/gm/lang.c). Немає перекладу — мови немає; немає жодного — таблиця порожня, збірка
така сама, як без локалізації, і пункту LANGUAGE у меню немає. Інший файл замість uk.po (псевдопереклад для перевірок, tools/loc/pseudo.py) —
змінна середовища HM_LANG_PO.
"""
import glob
import json
import os
import re
import struct
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from gmlc import hud_anchor  # noqa: E402
from loc import cyrillic, po, port  # noqa: E402

TYPO = str.maketrans({"\u2018": "’", "\u02bc": "’", "'": "’"})   # апостроф — один знак
# номер мови в збереженні й записах — місце в цьому списку (0 — англійська); далі лише дописувати. (код, напис у меню, набір шрифтів)
LANGS = (("en", "EN", ""), ("uk", "UA", "uk"), ("fr", "FR", "int"), ("pt", "PT", "int"), ("es", "ES", "int"), ("ru", "RU", "int"), ("de", "DE", "int"),
         ("pl", "PL", "int"), ("ja", "JP", "ja"))
MENU = ("en", "fr", "pt", "es", "ru", "de", "pl", "ja", "uk")   # порядок у меню: як у порту, українська — в кінці
# знаки шести мов порту поза ASCII — коди 128…255; великі літери до кожної малої (напис великими перекладається великими)
INT_CHARS = ("¡¿ÀÁÂÃÄÇÈÉÊÍÎÏÑÓÔÕÖÙÚÛÜßàáâãäçèéêíîïñóôõöùúûüĄąĆćĘęŁłŃńŒœŚśŹźŻż"
             "АБВГДЕЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯабвгдежзийклмнопрстуфхцчшщъыьэюя–")
INT_ASCII = str.maketrans({"’": "'", "‘": "'", "”": '"', "“": '"', "„": '"'})
LANGUAGE_KEY = "bc6690e6"   # «LANGUAGE EN»: з нього — підпис кожної мови
KINDS = ("uk", "int", "ja")   # набори шрифтів; порядок — у art.bin (pack_data.py: split_art) і LangDef.kind
PORT_FONTS = {"int": "_INT", "ja": "_JP"}
# fntWarning — наші екрани (карта пам'яті, досягнення): у порту його іншими мовами немає, тож найближчий за шириною літер. fntChapter — великі назви
# бонусів (objScoreDetails): у порту для них окремий шрифт; назви глав тим самим fntChapter лишаються літерами гри (hud_anchor.py: BASE_FONTS)
INSTEAD = {"fntWarning": "fntDate", "fntChapter": "fntFeatsBig"}


def po_path():
    return os.environ.get("HM_LANG_PO") or os.path.join(ROOT, "lang", "uk.po")


def encode_int(s):
    out = bytearray()
    for ch in s.translate(INT_ASCII):
        c = ord(ch)
        if c < 127:
            out.append(c)
        else:
            k = INT_CHARS.find(ch)
            if k < 0:
                raise ValueError(f"character {ch!r} is not in INT_CHARS")
            out.append(128 + k)
    return bytes(out)


class Ja:
    """знаки японської: номери 0–94 — ASCII 32–126, далі — усі знаки перекладу за кодом"""

    def __init__(self, texts):
        self.chars = [chr(c) for c in range(32, 127)] + sorted({c for t in texts for c in t if ord(c) > 126})
        self.id = {c: n for n, c in enumerate(self.chars)}

    def encode(self, s):
        return b"".join(bytes([ord(c)]) if ord(c) < 127 else bytes([128 | self.id[c] >> 7, 128 | self.id[c] & 127]) for c in s)

    def decode(self, b):
        out, i = "", 0
        while i < len(b):
            two = b[i] >= 128
            out += self.chars[(b[i] & 127) << 7 | b[i + 1] & 127] if two else chr(b[i])
            i += 1 + two
        return out


ja = None         # Ja — після translations()
_ja_font = {}     # знаки за шрифтами гри


def font_calls(extracted):
    """{об'єкт або скрипт: шрифти, які він вмикає} — без тих, що для мов порту лишаються шрифтом гри (hud_anchor.py: BASE_FONTS)"""
    base = {}
    for k, f in hud_anchor.BASE_FONTS.items():
        base.setdefault(k if isinstance(k, str) else k[0], set()).update(f)
    out = {}
    for p in sorted(glob.glob(os.path.join(extracted, "objects", "*.gml")) + glob.glob(os.path.join(extracted, "scripts", "*.gml"))):
        with open(p, encoding="utf-8") as f:
            got = set(re.findall(r"draw_set_font\((\w+)\)", re.sub(r"//.*|/\*[\s\S]*?\*/", "", f.read())))
        if got:
            out[os.path.basename(p)[:-4]] = got - base.get(os.path.basename(p)[:-4], set())
    return out


def ja_chars(extracted, rows, tr):
    """{шрифт гри: знаки}: текст об'єкта — усім шрифтам, які той об'єкт вмикає, решта — за роллю (редактор перекладу знає, чим її малюють); і те,
    і те — разом. Невідомо чим — усім. Пропуск видно з `hm_headless --lang ja --lang-log` (lang.c: miss)."""
    from loc import roles
    calls, every = font_calls(extracted), {"fntScore", "fntDate", "fntMenu", "fntWarning"}
    # рушій: карти пам'яті, досягнення й пункти меню — fntWarning і fntMenu (card.c, achieve.c, updated_menu.py)
    engine = {"рушій": {"fntWarning", "fntMenu"}, "досягнення": {"fntWarning", "fntMenu"}}
    out, seen = {}, set()
    for r in rows:
        if r["key"] in tr:
            seen.add(r["key"])
            for where, role in r["at"]:
                fs = {roles.ROLES[role]["font"]} if role in roles.ROLES and role and role not in roles.BASE else set()
                if role == "ds_list_add":   # назва бонусу спершу велика, потім — у списку
                    fs.add("fntChapter")
                own = calls.get(re.split("[ :]", where)[0], set())
                if role == "type" and fs <= own:   # «стиль гри» — лише дрібним шрифтом: у великому (fntChapter) цих знаків немає
                    own = set()
                for f in own | fs | engine.get(role, set()) or every:
                    out.setdefault(f, set()).update(tr[r["key"]])
    for k, t in tr.items():
        if k not in seen:   # пари реплік; підпис мови в меню
            for f in ("fntScore",) if port.PAIR in t else every:
                out.setdefault(f, set()).update(t)
    return out


def uk_translation():
    """{ключ: текст CP1251 (bytes)}"""
    p = po_path()
    if not os.path.exists(p):
        return {}
    with open(p, encoding="utf-8") as f:
        tr = po.load(f.read())
    out = {}
    for k, s in tr.items():
        try:
            out[k] = po.unshow(s.replace("\n", "#").translate(TYPO)).encode("cp1251")
        except UnicodeEncodeError as e:
            raise SystemExit(f"[pack_lang] {p}: key {k}: character {s[e.start:e.end]!r} is not in CP1251") from None
        if b"\0" in out[k]:
            raise SystemExit(f"[pack_lang] {p}: key {k}: zero byte")
    return out


_all = None


def translations(extracted):
    """{код мови: {ключ: bytes}} — мови, для яких є переклад"""
    global _all, ja, _ja_font
    if _all is None:
        _all = {}
        uk = uk_translation()
        if uk:
            _all["uk"] = uk
        if os.path.exists(os.path.join(extracted, "wad_lang.json")) and not os.environ.get("HM_LANG_PO"):
            from loc import extract
            rows, pairs = extract.collect(True)
            with open(os.path.join(extracted, "wad_lang.json"), encoding="utf-8") as f:
                have = json.load(f).keys()   # у виданні GOG немає японської
            for code, _, kind in LANGS:
                if kind in PORT_FONTS and code in have:
                    tr, miss = port.translate(extracted, code, rows, pairs)
                    left = [r["key"] for r in miss if not r["text"].startswith("LANGUAGE ")]
                    if left:
                        print(f"[pack_lang] {code}: not translated {len(left)}: {left[:8]}")
                    if kind == "ja":
                        ja, _ja_font = Ja(tr.values()), ja_chars(extracted, rows, tr)
                    _all[code] = {k: (ja.encode if kind == "ja" else encode_int)(v) for k, v in tr.items()}
        for code, tr in _all.items():   # «LANGUAGE FR» … — слово мови й підпис
            word = tr.pop(LANGUAGE_KEY, b"LANGUAGE EN").rsplit(b" ", 1)[0]
            for c, label, _ in LANGS:
                tr[po.key("LANGUAGE " + label)] = word + b" " + label.encode()
    return _all


def french(extracted, kind):
    """Репліки французькою (маска Пітера) лишаються як є, але їхні літери з діакритикою в exe — пропуски (у шрифті лише коди 32–127), а в шрифтах
    інших мов за тими ж кодами — чужі літери. Тож для них — записи: у європейських шрифтах порту ці літери є, в інших — пропуски."""
    p = os.path.join(extracted, "scripts", "scrGetMessageFrench.gml")
    out = {}
    if os.path.exists(p):
        with open(p, encoding="utf-8") as f:
            for s in re.findall(r'"([^"\n]*)"', f.read()):
                for seg in s.split("#"):
                    if any(ord(c) > 126 for c in seg):
                        b = seg.encode("cp1252", "replace").decode("latin-1")
                        try:
                            out[po.key(b)] = encode_int(seg) if kind == "int" else None
                        except ValueError:
                            out[po.key(b)] = None
                        out[po.key(b)] = out[po.key(b)] or re.sub(r"[^\x20-\x7e]", " ", b).encode("ascii")
    return out


def upper_table(kind):
    """великі літери для кодів 128–255"""
    out = []
    for c in range(128, 256):
        u = c
        if kind == "uk":
            ch = bytes([c]).decode("cp1251", "ignore").upper()
            u = ch.encode("cp1251", "ignore")[0] if ch and len(ch) == 1 and ch.encode("cp1251", "ignore") else c
        elif kind == "int" and len(INT_CHARS[c - 128].upper()) == 1:
            u = 128 + INT_CHARS.index(INT_CHARS[c - 128].upper())
        out.append(u)
    return out


_fonts = None


def fonts(extracted):
    """[(індекс шрифту гри, новий індекс, опис, атлас, гліфи, набір)]; порожньо без перекладів"""
    global _fonts
    if _fonts is None:
        _fonts = []
        tr = translations(extracted)
        kinds = {k for c, _, k in LANGS if c in tr}
        if kinds:
            from PIL import Image
            with open(os.path.join(extracted, "fonts.json"), encoding="utf-8") as f:
                metas = json.load(f)
            with open(os.path.join(extracted, "ids.json"), encoding="utf-8") as f:
                names = json.load(f)["fonts"]
            # спершу — порожні номери гри: висоту рядка рушій пам'ятає для 64 шрифтів (draw.c: font_line_height)
            free = iter([n for n, x in enumerate(names) if not x and n not in {m["index"] for m in metas}] + list(range(len(names), 64)))
            same = {}   # однакові шрифти (у грі їх кілька пар: fntCredit і fntQuestion) — один атлас і один номер

            def add(m, atlas, glyphs, kind):
                k = kind, atlas.size, atlas.tobytes(), json.dumps(glyphs)
                if k not in same:
                    same[k] = next(free)
                _fonts.append((m["index"], same[k], m, atlas, glyphs, kind))

            for m in metas if "uk" in kinds else ():
                if m["name"] in cyrillic.SKIP:
                    continue
                p = os.path.join(extracted, "fonts", re.sub(r"[^A-Za-z0-9_.-]", "_", m["name"]) + ".png")
                add(m, *cyrillic.extend(cyrillic.Font(m, Image.open(p).convert("L"))), "uk")
            for kind in ("int", "ja"):
                if kind not in kinds:
                    continue
                with open(os.path.join(extracted, "wad_fonts", "fonts.json"), encoding="utf-8") as f:
                    meta = json.load(f)
                name = {m["name"]: INSTEAD.get(m["name"], m["name"]) + PORT_FONTS[kind] for m in metas}
                page = {n: Image.open(os.path.join(extracted, "wad_fonts", n + ".png")).convert("L") for n in set(name.values()) if n in meta}
                # той самий шрифт порту під двома іменами (fntCheckpoint і fntGrading) — один
                first = {n: min(x for x in page if meta[x] == meta[n] and page[x].tobytes() == page[n].tobytes()) for n in page}
                chars = {}
                for m in metas if kind == "ja" else ():
                    if name[m["name"]] in page:
                        chars.setdefault(first[name[m["name"]]], set()).update(_ja_font.get(m["name"], ()))
                made = {}
                for m in metas:
                    n = first.get(name[m["name"]])
                    if n is None:
                        continue
                    if n not in made:
                        if kind == "int":
                            cs = [chr(c) if c < 127 else INT_CHARS[c - 128] if c > 127 else "" for c in range(256)]
                        else:
                            cs = [c if ord(c) < 127 or c in chars[n] else "" for c in ja.chars]
                            lack = [c for c in cs if c and ord(c) > 126 and str(ord(c)) not in meta[n]["glyphs"]]
                            if lack:
                                raise SystemExit(f"[pack_lang] {n} lacks the characters {''.join(lack)}: use another word in lang/ja.po")
                        made[n] = port_font(meta[n], page[n], cs)
                    add(m, *made[n], kind)
    return _fonts


def port_font(meta, page, chars):
    """Шрифт порту (BMFont) → атлас і гліфи як у exe: [x, y, w, h, крок, зсув x], клітинка — на всю висоту рядка. Хвости літер fntScore_INT
    виступають під рядок на піксель — рядок на стільки ж вищий (висота рядка в рушії — найвищий гліф); піксель над рядком обрізається"""
    from PIL import Image
    src = {int(k): v for k, v in meta["glyphs"].items()}
    line = max([meta["line"]] + [src[ord(ch)][5] + src[ord(ch)][3] for ch in chars if ch and ord(ch) in src])
    space = src.get(32, [0] * 7)[6] or line // 4
    glyphs, items = [[0, 0, 0, line, space, 0] for _ in chars], []
    for c, ch in enumerate(chars):
        g = src.get(ord(ch)) if ch else None
        if not g:
            continue
        x, y, w, h, xo, yo, adv = g
        glyphs[c][4] = adv
        if w and h and ch != " ":
            items.append((c, x, y, w, h, xo, yo, adv))
    area = sum((i[3] + 1) * (line + 1) for i in items)
    W = 128
    while W < 512 and W * W < area * 1.05:
        W *= 2
    x = y = 0
    im = Image.new("L", (W, 2048), 0)
    for c, gx, gy, w, h, xo, yo, adv in items:
        if x + w + 1 > W:
            x, y = 0, y + line + 1
        cut = max(0, -yo)
        im.paste(page.crop((gx, gy + cut, gx + w, gy + h)), (x, y + yo + cut))
        glyphs[c] = [x, y, w, line, adv, xo]
        x += w + 1
    return im.crop((0, 0, W, y + line)), glyphs


def ja_fonts(extracted):
    """[(номер шрифту, гліфи)] японських шрифтів — у порядку таблиць gm_ja_glyphs"""
    return sorted({new: g for _, new, _, _, g, kind in fonts(extracted) if kind == "ja"}.items())


def write(extracted, path, n_fonts):
    """gm_lang.inc; повертає {мова: записів}"""
    tr = {c: dict(t) for c, t in translations(extracted).items()}
    for code, t in tr.items():
        for k, v in french(extracted, dict((c, k) for c, _, k in LANGS)[code]).items():
            t.setdefault(k, v)
    keys = sorted({k for t in tr.values() for k in t}, key=lambda k: int(k, 16))
    kinds = [k for k in KINDS if any(k == x[2] and x[0] in tr for x in LANGS)]
    maps = {k: [0] * max(1, n_fonts) for k in kinds}
    for old, new, *_, kind in fonts(extracted):
        maps[kind][old] = new

    def arr(v):
        return ",".join(map(str, v))
    L = ["/* АВТОГЕН tools/gmlc/pack_lang.py. НЕ РЕДАГУВАТИ. */", f"#define LANG_KEYS {len(keys)}", f"#define LANG_FONTS {max(1, n_fonts)}",
         "static const unsigned s_key[LANG_KEYS + 1] = {" + ",".join("0x%su" % k for k in keys) + ("," if keys else "") + "0};"]
    for k in kinds:
        L.append(f"static const unsigned char s_fonts_{k}[LANG_FONTS] = {{{arr(maps[k])}}};")
        L.append(f"static const unsigned char s_upper_{k}[128] = {{{arr(upper_table(k))}}};")
    jf = ja_fonts(extracted)
    L.append(f"#define LANG_JA_FONTS {len(jf)}")
    if jf:
        L += [f"#define LANG_JA_CHARS {len(ja.chars)}", f"extern short gm_ja_glyphs[LANG_JA_FONTS][256][6];   /* gm_data.c */",
              f"static const short s_ja_line[LANG_JA_FONTS] = {{{arr(g[0][3] for _, g in jf)}}};"]
    defs = []
    for code, label, kind in LANGS:
        t = tr.get(code)
        if not t:
            defs.append(f'    {{ "{code}", "{label}", 0, 0, 0, -1, 0, 0, 0 }},')
            continue
        txt, at, off = bytearray(), {}, []
        for k in keys:
            if k not in t:
                off.append(0xFFFF)
                continue
            if t[k] not in at:
                at[t[k]] = len(txt)
                txt += t[k] + b"\0"
            off.append(at[t[k]])
        if len(txt) >= 0xFFFF:
            raise SystemExit(f"[pack_lang] {code}: the translation is too large")
        raw = b"".join(o.to_bytes(2, "little") for o in off) + bytes(txt)
        glyphs = len(raw) if kind == "ja" else 0
        for _, g in jf if kind == "ja" else ():
            have = [(n, x) for n, x in enumerate(g) if x[2] or n < 95]
            raw += struct.pack("<H", len(have)) + b"".join(struct.pack("<3H2Bbx", n, x[0], x[1], x[2], x[4], x[5]) for n, x in have)
        z = zlib.compress(raw, 9)
        L.append(f"static const unsigned char s_z_{code}[{len(z)}] = {{{arr(z)}}};")
        defs.append(f'    {{ "{code}", "{label}", {len(raw)}, {len(z)}, {glyphs}, {KINDS.index(kind)}, s_z_{code}, s_fonts_{kind}, s_upper_{kind} }},')
    order = [n for c in MENU for n, x in enumerate(LANGS) if x[0] == c and (c == "en" or c in tr)]
    L += [f"#define LANG_COUNT {len(LANGS)}", "static const LangDef s_lang[LANG_COUNT] = {", *defs, "};",
          f"#define LANG_MENU {len(order)}", f"static const unsigned char s_menu[LANG_MENU] = {{{arr(order)}}};"]
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(L) + "\n")
    return {c: len(t) for c, t in tr.items()}
