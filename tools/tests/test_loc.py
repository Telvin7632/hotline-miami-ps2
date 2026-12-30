"""Локалізація (R8, D-101, D-105): ключі й файл перекладу (tools/loc/po.py), рядки порту Updated (tools/loc/port.py), пошук перекладу під час
малювання (src/gm/lang.c), кирилиця у шрифтах (tools/loc/cyrillic.py). Тексти в тестах — вигадані, не з гри."""
import ctypes
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from gmlc import pack_lang  # noqa: E402
from loc import cyrillic, po, port  # noqa: E402

CC = os.environ.get("CC", "cc")
EX = os.path.join(ROOT, "build/extracted")
TR = {   # рядок гри → переклад
    "RED DOOR": "Червоні двері", "Hello there": "Привіт, їжаче", "{}x Hit x{}": "{}-разовий удар x{}", "{}pts": "{} очок", "NAME: \"{}\"": "НАЗВА: \"{}\"",
    "TIME: {}s": "ЧАС: {} с", "PRESS {X} NOW": "ТИСНИ {X} ЗАРАЗ", "YES": "ТАК", "Room 12": "Кімната дванадцять", "two rows": "два#рядки",
}
PORT = {   # мова → рядки «порту»: пари реплік — сусідні номери, «місця» — ті самі числа, що в англійському рядку
    "en": {1: "RED DOOR", 2: "Are you", 3: "alone?", 4: "Are you", 5: "hungry?", 6: "April 3rd, 1989", 7: "DOUBLE KILL", 8: "YES", 9: "two#rows",
           10: "Hello", 11: "", 12: "x5 COMBO"},
    "fr": {1: "Porte été", 2: "Es-tu", 3: "seul ?", 4: "Tu as faim ?", 5: "", 6: "3 avril 1989", 7: "DOUBLE MEURTRE", 8: "OUI", 9: "deux#lignes", 10: "Salut",
           11: "", 12: "COMBO x5"},
    "ja": {1: "赤い扉", 2: "ひとり", 3: "なのか？", 4: "腹が", 5: "へったか？", 6: "1989年4月3日", 7: "二人殺し", 8: "はい", 9: "二#行", 10: "やあ", 11: "", 12: "5コンボ"},
}


class PoTest(unittest.TestCase):
    def test_round_trip(self):
        tr = {po.key(po.unshow(k)): v for k, v in TR.items()}
        tr[po.key("QUOTE")] = 'лапки "«» і \\ скісна'
        text = po.dump(tr, {k: "місце:1" for k in list(tr)[:3]})
        self.assertEqual(po.load(text), tr)
        self.assertEqual(po.load(po.dump(po.load(text))), tr)
        self.assertNotRegex(text, "RED DOOR|Hello")   # англійського тексту у файлі немає

    def test_errors(self):
        for bad in ('msgid "RED DOOR"\nmsgstr "x"', 'msgid "0123abcd"\nmsgstr "a"\nmsgid "0123abcd"\nmsgstr "b"', 'msgid "0123abcd"\nmsgstr a"'):
            with self.assertRaises(ValueError):
                po.load(bad)

    def test_key_ignores_case_and_edge_spaces(self):
        self.assertEqual(po.key(" Red Door  "), po.key("RED DOOR"))
        self.assertNotEqual(po.key("RED DOOR"), po.key("RED DOOR!"))


def port_rows(texts):
    return [{"key": po.key(po.unshow(t)), "text": t, "where": "t:1", "role": "line1", "at": [("t:1", "line1")]} for t in texts]


class PortTest(unittest.TestCase):
    """рядки порту → ключі рядків гри"""

    def port(self, d):
        with open(os.path.join(d, "wad_lang.json"), "w", encoding="utf-8") as f:
            json.dump(PORT, f)
        return port.Port(d)

    def test_segments_and_holes(self):
        with tempfile.TemporaryDirectory() as d:
            p = self.port(d)
            for lang, en, want in (("fr", "red door", "Porte été"), ("ja", "RED DOOR", "赤い扉"), ("fr", "two", "deux"), ("fr", "ROWS", "lignes"), ("fr", "NO SUCH ROW", None),
                                   ("fr", "DOUBLE KILL x{}", "DOUBLE MEURTRE x{}"), ("fr", "x{} COMBO", "COMBO x{}"), ("ja", "April {}rd, {}", "\5年4月\4日"), ("fr", "April {}rd, {}", "{} avril {}"),
                                   ("fr", "April {}th, {}", "{} avril {}")):
                with self.subTest(lang=lang, en=en):
                    got = p.one(lang, po.unshow(en))
                    self.assertEqual(got if got is None or "\4" in got else po.show(got), want)

    def test_pairs(self):
        """один англійський рядок у двох розмовах: переклад — за парою"""
        with tempfile.TemporaryDirectory() as d:
            p = self.port(d)
            self.assertEqual(p.pair("fr", "ARE YOU", "ALONE?"), ("Es-tu", "seul ?"))
            self.assertEqual(p.pair("fr", "ARE YOU", "HUNGRY?"), ("Tu as faim ?", ""))
            self.assertEqual(p.pair("fr", "HELLO", ""), ("Salut", ""))
            self.assertIsNone(p.pair("fr", "ARE YOU", "TIRED?"))
            tr, miss = port.translate(d, "fr", port_rows(["Are you", "alone?", "hungry?", "tired?"]), [("Are you", "alone?"), ("Are you", "hungry?"), ("alone?", "")])
            self.assertEqual([r["text"] for r in miss if r["text"] != "tired?"], [])
            self.assertEqual(tr[port.pair_key("Are you", "hungry?")], "Tu as faim ?" + port.PAIR)


def build_lang(d, langs, ja_fonts=()):
    """спільна бібліотека з lang.c і таблицею pack_lang; langs — {мова: {ключ: bytes}}"""
    old = pack_lang._all, pack_lang._fonts
    pack_lang._all, pack_lang._fonts = langs, list(ja_fonts)
    try:
        pack_lang.write(d, os.path.join(d, "gm_lang.inc"), 4)
    finally:
        pack_lang._all, pack_lang._fonts = old
    with open(os.path.join(ROOT, "src/gm/lang_fns.h"), encoding="utf-8") as f:
        fns = re.findall(r"^LANG_(?:FN|PAIR)\((\w+),", f.read(), re.M) + ["draw_set_font"]
    with open(os.path.join(d, "stub.c"), "w") as f:
        f.write('#include <stdlib.h>\n#include "rt.h"\n#include "gm_data.h"\nint gm_upd_menu, gm_pad_layout, gm_rec_ver = 21;\nconst GMFontDef gm_fonts[8];\nshort gm_ja_glyphs[8][256][6];\n'
                'GMState gm_state;\nstatic int crop(int m[4]) { m[0] = 40; m[2] = 39; m[1] = m[3] = 15; return 1; }\n'
                'int (*gm_hud_crop)(int m[4]);\nvoid set_crop(int on) { gm_state.views[0].wview = 399; gm_hud_crop = on ? crop : 0; }\nchar *gm_str_alloc(size_t n) { return calloc(1, n + 1); }\n'
                "gm_real gm_round(gm_real v) { return v; }\nconst char *last, *last2; int calls, fnt;\n")
        f.write("GMValue gmb_string_width(GMCtx *c, int n, const GMValue *a) { const char *s = a[0].s; int w = 0, m = 0; (void)c; (void)n;\n"
                "    for (; *s; s++) { w = *s == '#' ? 0 : w + 10; if (w > m) m = w; } return (GMValue){ (gm_real)m, 0 }; }\n"
                "GMValue gmb_draw_set_font(GMCtx *c, int n, const GMValue *a) { (void)c; (void)n; fnt = (int)a[0].r; return a[0]; }\n"
                "GMValue gmb_hm_line(GMCtx *c, int n, const GMValue *a) { (void)c; (void)n; last = a[1].s; last2 = a[2].s; return a[0]; }\n")
        for n in fns:
            if n in ("string_width", "hm_two", "hm_pick", "hm_line", "hm_wrap_to", "draw_set_font"):   # вище; решта — у самому lang.c
                continue
            f.write(f"GMValue gmb_{n}(GMCtx *c, int n, const GMValue *a) {{ int k; GMValue v = a[0]; (void)c; calls++; for (k = 0; k < n; k++) if (a[k].s) last = a[k].s; return v; }}\n")
        f.write("GMValue gmt_draw_text(GMCtx *, int, const GMValue *); GMValue gmt_hm_line(GMCtx *, int, const GMValue *); GMValue gmt_draw_set_font(GMCtx *, int, const GMValue *);\n"
                "GMValue gmb_hm_lang_next(GMCtx *, int, const GMValue *); GMValue gmb_hm_lang_name(GMCtx *, int, const GMValue *);\n"
                "const char *draw(const char *s) { GMValue a[3] = { { 1, 0 }, { 2, 0 }, { 0, 0 } }; a[2].s = s; gmt_draw_text(0, 3, a); return last; }\n"
                "const char *line(const char *s, const char *t, int k) { GMValue a[3] = { { 1, 0 }, { 0, 0 }, { 0, 0 } }; a[1].s = s; a[2].s = t; gmt_hm_line(0, 3, a); return k ? last2 : last; }\n"
                "int font_of(int f) { GMValue a = { (gm_real)f, 0 }; gmt_draw_set_font(0, 1, &a); return fnt; }\n"
                "GMValue gmb_hm_base_font(GMCtx *, int, const GMValue *);\n"
                "GMValue gmb_hm_over(GMCtx *, int, const GMValue *); GMValue gmb_hm_wrap_to(GMCtx *, int, const GMValue *); GMValue gmb_hm_text_pitch(GMCtx *, int, const GMValue *);\n"
                "int over(int w, int x) { GMValue a[2] = { { (gm_real)w, 0 }, { (gm_real)x, 0 } }; return (int)gmb_hm_over(0, 2, a).r; }\n"
                "const char *wrap(const char *s, int x) { GMValue a[2] = { { 0, s }, { (gm_real)x, 0 } }; return gmb_hm_wrap_to(0, 2, a).s; }\n"
                "int pitch(const char *s) { GMValue a[4] = { { 1, 0 }, { 100, 0 }, { 0, s }, { 12, 0 } }; calls = 0; return (int)gmb_hm_text_pitch(0, 4, a).r; }\n"
                "int own_font(int f) { GMValue a = { (gm_real)f, 0 }; gmb_hm_base_font(0, 1, &a); return fnt; }\n"
                "int next(int step, int ver) { GMValue a = { (gm_real)step, 0 }; int r; gm_rec_ver = ver; r = (int)gmb_hm_lang_next(0, 1, &a).r; gm_rec_ver = 21; return r; }\n"
                "const char *name(void) { return gmb_hm_lang_name(0, 0, 0).s; }\n"
                "int test_all_fonts(int k) { (void)k; return 1; }\n"
                "GMValue gmb_hm_two(GMCtx *, int, const GMValue *); GMValue gmb_hm_pick(GMCtx *, int, const GMValue *);\n"
                "const char *two(const char *s, float k, int pad, int hy) { GMValue a[4] = { { 0, s }, { k, 0 }, { (gm_real)pad, 0 }, { (gm_real)hy, 0 } }; return gmb_hm_two(0, 4, a).s; }\n"
                "const char *pick(const char *s, const char *t) { GMValue a[4] = { { 0, s }, { 0, t }, { 12, 0 }, { 170, 0 } }; return gmb_hm_pick(0, 4, a).s; }\n")
    so = os.path.join(d, "lang.so")
    subprocess.run([CC, "-std=gnu99", "-O1", "-Wall", "-Werror", "-shared", "-fPIC", "-fsanitize=undefined", "-fno-sanitize-recover=all", "-I" + d, "-I" + os.path.join(ROOT, "src/gm"), "-I" + os.path.join(ROOT, "build/game"),
                    "-o", so, os.path.join(ROOT, "src/gm/lang.c"), os.path.join(d, "stub.c"), "-lz"], check=True)
    lib = ctypes.CDLL(so)
    S = ctypes.c_char_p
    for n, args in (("gm_tr", [S]), ("draw", [S]), ("line", [S, S, ctypes.c_int]), ("two", [S, ctypes.c_float, ctypes.c_int, ctypes.c_int]), ("pick", [S, S]), ("name", []), ("wrap", [S, ctypes.c_int])):
        getattr(lib, n).restype, getattr(lib, n).argtypes = S, args
    lib.gm_lang_by_code.argtypes = lib.pitch.argtypes = [S]
    return lib


class LangTest(unittest.TestCase):
    """lang.c зі справжньою таблицею pack_lang"""

    @classmethod
    def setUpClass(cls):
        cls.dir = tempfile.TemporaryDirectory()
        with open(os.path.join(cls.dir.name, "t.po"), "w", encoding="utf-8") as f:
            f.write(po.dump({po.key(po.unshow(k)): v for k, v in TR.items()}))
        old, os.environ["HM_LANG_PO"] = os.environ.get("HM_LANG_PO"), os.path.join(cls.dir.name, "t.po")
        try:
            uk = pack_lang.uk_translation()
        finally:
            os.environ.pop("HM_LANG_PO") if old is None else os.environ.update(HM_LANG_PO=old)
        cls.lib = build_lang(cls.dir.name, {"uk": uk})

    def tr(self, s, fn="gm_tr"):
        return getattr(self.lib, fn)(po.unshow(s).encode("latin-1")).decode("cp1251")

    def test_english_is_untouched(self):
        self.lib.gm_lang_set(0)
        for s in ("RED DOOR", "5x Hit x2", ""):
            self.assertEqual(self.tr(s), s)
            self.assertEqual(self.tr("RED DOOR", "draw"), "RED DOOR")

    def test_two_rows(self):
        """Переклад, ширший за екран, — у два рядки; англійський і той, що вміщується, — як є (літера — 10 пікселів, видно 399 або 320)"""
        two = lambda s, k=1.0, pad=16, hy=0: self.lib.two(s.encode("cp1251"), k, pad, hy).decode("cp1251")
        long = "A" * 20 + " " + "B" * 25
        for crop, lang, s, args, want in (
                (1, 0, long, (), long), (0, 0, long, (), long),
                (1, 1, "ПОМСТА", (), "ПОМСТА"),
                (0, 1, "Ч" * 20 + " " + "У" * 17, (), "Ч" * 20 + " " + "У" * 17),            # 380 ≤ 383
                (0, 1, "Ч" * 20 + " " + "У" * 18, (), "Ч" * 20 + "#" + "У" * 18),
                (1, 1, "ГАРЯЧЕГАРЯЧЕГА Й ВАЖКОВАЖКОВАЖКО", (), "ГАРЯЧЕГАРЯЧЕГА#Й ВАЖКОВАЖКОВАЖКО"),   # не лишати «Й» наприкінці рядка
                (1, 1, "ІГРИ ТА " + "Р" * 29, (), "ІГРИ ТА#" + "Р" * 29),                       # інакше другий рядок не вміщується
                (1, 1, "Н" * 40, (), "Н" * 40),                                                  # ніде ділити
                (1, 1, "ПІСТОЛЕТ-КУЛЕМЕТ КАЛАШНИКОВА", (1.22, 0, 1), "ПІСТОЛЕТ-КУЛЕМЕТ#КАЛАШНИКОВА"),
                (1, 1, "ПІСТОЛЕТ-КУЛЕМЕТУ УЗІ УЗІ УЗІ", (1.22, 0, 1), "ПІСТОЛЕТ-КУЛЕМЕТУ#УЗІ УЗІ УЗІ"),
                (1, 1, "ПІСТОЛЕТИ-КУЛЕМЕТИ УЗІ 2000", (1.22, 0, 1), "ПІСТОЛЕТИ-#КУЛЕМЕТИ УЗІ 2000"),
                (1, 1, "ОДИН#" + "Д" * 40 + " ДВА", (), "ОДИН#" + "Д" * 40 + " ДВА")):          # автор уже поділив сам
            self.lib.gm_lang_set(lang)
            self.lib.set_crop(crop)
            with self.subTest(s=s, crop=crop, lang=lang):
                self.assertEqual(two(s, *args), want)
        # hm_pick: місця 170 − 12 − 40 (обрізане) = 118
        for lang, crop, n, want in ((1, 1, 11, 11), (1, 1, 12, 3), (1, 0, 15, 15), (1, 0, 16, 3), (0, 1, 30, 30)):
            self.lib.gm_lang_set(lang)
            self.lib.set_crop(crop)
            self.assertEqual(len(self.lib.pick(b"L" * n, b"SSS")), want, (lang, crop, n))
        self.lib.set_crop(0)

    def test_translation(self):
        self.lib.gm_lang_set(1)
        for s, want in (
                ("Hello there", "Привіт, їжаче"), ("HELLO THERE", "ПРИВІТ, ЇЖАЧЕ"),        # гра показує репліки великими
                ("  RED DOOR ", "  ЧЕРВОНІ ДВЕРІ "), ("RED DOOR#Hello there", "ЧЕРВОНІ ДВЕРІ#Привіт, їжаче"),
                ("5x Hit x2", "5-разовий удар x2"), ("+", "+"), ("1200pts", "1200 очок"), ("RED DOOR#1200pts", "ЧЕРВОНІ ДВЕРІ#1200 очок"),
                ('NAME: "RED DOOR"#TIME: 95s', 'НАЗВА: "ЧЕРВОНІ ДВЕРІ"#ЧАС: 95 с'), ('"Hello there"', '"Привіт, їжаче"'), ('NAME: "unknown"', 'НАЗВА: "unknown"'),
                ("PRESS {X} NOW", po.unshow("ТИСНИ {X} ЗАРАЗ")), ("YES/", "ТАК/"), ("Room 12", "Кімната дванадцять"), ("Room 13", "Room 13"),
                ("two rows", "два#рядки"), ("not in the table", "not in the table"), ("A", "A"), ("12345", "12345"), ("a\\#b", "a\\#b")):
            with self.subTest(s=s):
                self.assertEqual(self.tr(s), want)
                self.assertEqual(self.tr(s, "draw"), want)
        self.assertEqual(self.tr("ЧЕРВОНІ".encode("cp1251").decode("latin-1")), "ЧЕРВОНІ")   # вже перекладене — як є


class PortLangTest(unittest.TestCase):
    """кілька мов в одній збірці: французька (спільне кодування шести мов) і японська (знаки займають коди 128–255 на вимогу)"""

    @classmethod
    def setUpClass(cls):
        cls.dir = tempfile.TemporaryDirectory()
        d = cls.dir.name
        with open(os.path.join(d, "wad_lang.json"), "w", encoding="utf-8") as f:
            json.dump(PORT, f)
        rows = port_rows(["RED DOOR", "Are you", "alone?", "hungry?", "April {}rd, {}", "YES", "Hello"] + ["K" + chr(65 + k // 26) + chr(65 + k % 26) for k in range(300)])
        pairs = [("Are you", "alone?"), ("Are you", "hungry?")]
        tr = {c: port.translate(d, c, rows, pairs)[0] for c in ("fr", "ja")}
        cls.many = [chr(0x4E00 + k) for k in range(300)]   # 300 різних ієрогліфів: удвічі більше за 128 комірок
        for k, r in enumerate(rows[7:]):
            tr["ja"][r["key"]] = cls.many[k]
        cls.old = pack_lang.ja
        pack_lang.ja = cls.ja = pack_lang.Ja(tr["ja"].values())
        meta = {"index": 0, "name": "f0"}, {"index": 2, "name": "f2"}
        cls.glyphs = [[[n, 7 * n % 251, 1 + n % 20, 14, 3 + n % 20, n % 5 - 2] if n < 95 or n % 2 or not odd else [0, 0, 0, 14, 14, 0] for n in range(len(cls.ja.chars))] for odd in (0, 1)]
        cls.lib = build_lang(d, {"fr": {k: pack_lang.encode_int(v) for k, v in tr["fr"].items()}, "ja": {k: cls.ja.encode(v) for k, v in tr["ja"].items()}},
                             [(m["index"], 5 + k, m, None, g, "ja") for k, (m, g) in enumerate(zip(meta, cls.glyphs))])
        cls.table = (ctypes.c_short * 6 * 256 * 8).in_dll(cls.lib, "gm_ja_glyphs")
        cls.fr, cls.jp = cls.lib.gm_lang_by_code(b"fr"), cls.lib.gm_lang_by_code(b"ja")

    @classmethod
    def tearDownClass(cls):
        pack_lang.ja = cls.old

    def look(self, b, font=0):
        """байти для показу → знаки за гліфами комірок"""
        return "".join(chr(c) if c < 128 else next(ch for n, ch in enumerate(self.ja.chars) if self.glyphs[font][n] == list(self.table[font][c])) for c in b)

    def test_french(self):
        self.assertEqual(self.lib.gm_lang_set(self.fr), self.fr)
        fr = lambda s, fn="gm_tr": "".join(chr(c) if c < 128 else pack_lang.INT_CHARS[c - 128] for c in getattr(self.lib, fn)(s.encode()))
        self.assertEqual(fr("Red Door"), "Porte été")
        self.assertEqual(fr("RED DOOR"), "PORTE ÉTÉ")
        self.assertEqual(fr("April 21st, 1989"), "April 21st, 1989")       # такого ключа немає
        self.assertEqual(fr("April 3rd, 1989"), "3 avril 1989")

    def test_pair(self):
        for lang, want in ((self.fr, (("ES-TU", "SEUL ?"), ("TU AS FAIM ?", ""))), (self.jp, (("ひとり", "なのか？"), ("腹が", "へったか？")))):
            self.lib.gm_lang_set(lang)
            for b, w in zip((b"ALONE?", b"HUNGRY?"), want):
                got = [self.lib.line(b"ARE YOU", b, k) for k in (0, 1)]
                self.assertEqual(tuple(self.look(x) if lang == self.jp else x.decode("ascii") for x in got), w)

    def test_japanese_one_byte_per_letter(self):
        self.lib.gm_lang_set(self.jp)
        b = self.lib.gm_tr(b"RED DOOR")
        self.assertEqual((len(b), self.look(b)), (3, "赤い扉"))
        b = self.lib.gm_tr(b"April 3rd, 1989")
        self.assertEqual((len(b), self.look(b)), (9, "1989年4月3日"))
        self.assertEqual([list(x) for x in self.table[1][33:127]], self.glyphs[1][1:95])      # ASCII — на своїх місцях
        self.assertEqual(set(self.table[0][c][3] for c in range(256)), {14})                  # висота рядка — та сама в усіх кодів
        self.assertEqual((self.lib.font_of(0), self.lib.font_of(1), self.lib.font_of(2)), (5, 1, 6))

    def test_column_to_the_edge(self):
        """стовпчик від x: видимий правий край — 360 (обрізаний екран) або 399, поле — 4; знак — 10 пікселів"""
        lib = self.lib
        lib.set_crop(1)
        self.assertEqual((lib.over(123, 233), lib.over(124, 233), lib.over(200, 144)), (0, 1, 0))
        self.assertEqual(lib.wrap(b"SHORT ROW:", 233), b"SHORT ROW:")
        self.assertEqual(lib.wrap(b"START THE GAME WITH IT:", 233), b"START THE#GAME WITH#IT:")
        self.assertEqual(lib.wrap(b"UNBREAKABLEWORD NEXT", 233), b"UNBREAKABLEWORD#NEXT")
        lib.set_crop(0)
        self.assertEqual((lib.over(162, 233), lib.over(163, 233)), (0, 1))
        self.assertEqual((lib.pitch(b"one"), ctypes.c_int.in_dll(lib, "calls").value), (112, 1))
        self.assertEqual((lib.pitch(b"one#two#three"), ctypes.c_int.in_dll(lib, "calls").value), (136, 3))

    def test_own_font(self):
        """hm_base_font: мовам порту — шрифт самої гри, а в ньому лише ASCII: перекладене іншими знаками лишається англійським"""
        for lang in (self.fr, self.jp):
            self.lib.gm_lang_set(lang)
            self.assertEqual(self.lib.own_font(0), 0)
            self.assertEqual(self.lib.gm_tr(b"RED DOOR"), b"RED DOOR")
            self.assertEqual(self.lib.gm_tr(b"Hello"), b"Salut" if lang == self.fr else b"Hello")
            self.lib.set_crop(1)
            long = b"A LONG NAME THAT IS WIDER THAN THE SCREEN"
            self.assertEqual(self.lib.two(long, 1, 16, 0), long)            # назва, що лишилась англійською, — як в англійській грі: в один рядок
            self.lib.font_of(1)                                              # у мови немає заміни цьому шрифту — теж шрифт гри
            self.assertEqual((self.lib.two(long, 1, 16, 0), self.lib.gm_tr(b"RED DOOR")), (long, b"RED DOOR"))
            if lang == self.jp:
                self.lib.font_of(0)
                self.assertNotEqual(self.lib.gm_tr(b"RED DOOR"), b"RED DOOR")
                self.assertIn(b"#", self.lib.two(long, 1, 16, 0))
            self.lib.set_crop(0)
        self.lib.gm_lang_set(0)
        self.assertEqual(self.lib.own_font(2), 2)

    def test_japanese_slots_are_reused(self):
        self.lib.gm_lang_set(self.jp)
        keep = self.lib.gm_tr(b"RED DOOR")
        for k, ch in enumerate(self.many):
            b = self.lib.gm_tr(("K" + chr(65 + k // 26) + chr(65 + k % 26)).encode())
            self.assertEqual((len(b), self.look(b)), (1, ch))
            self.assertEqual(self.lib.gm_tr(b"RED DOOR"), keep)       # уживане щокадру свого місця не втрачає
        self.assertEqual(self.look(keep), "赤い扉")
        b = self.lib.gm_tr(b"RED DOOR")
        n = self.ja.id["赤"]                                           # у другому шрифті половини знаків немає — пропуск на ширину рядка
        self.assertEqual(list(self.table[1][b[0]]), self.glyphs[1][n] if n % 2 else [0, 0, 0, 14, 14, 0])

    def test_switching(self):
        lib = self.lib
        for lang in (self.jp, 0, self.fr, self.jp, self.fr, 0):
            self.assertEqual(lib.gm_lang_set(lang), lang)
            self.assertEqual(lib.gm_tr(b"YES").isascii(), lang != self.jp)
        got, room = [], [1]                              # платформа: шрифти лише вибраної мови
        fn = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_int)(lambda kind: got.append(kind) or room[0])
        lib.gm_lang_set(self.jp)
        lib.gm_lang_on_fonts(fn)
        for lang in (self.fr, 0):
            lib.gm_lang_set(lang)
        self.assertEqual(got, [pack_lang.KINDS.index("ja"), pack_lang.KINDS.index("int"), -1])
        room[0] = 0                                      # бракує пам'яті — мова та сама
        self.assertEqual((lib.gm_lang_set(self.jp), lib.gm_tr(b"YES")), (0, b"YES"))
        lib.gm_lang_on_fonts(ctypes.cast(lib.test_all_fonts, ctypes.c_void_p))
        self.assertEqual(lib.gm_lang_set(1), 0)          # української в цій збірці немає
        self.assertEqual(lib.gm_lang_set(99), 0)
        self.assertEqual(lib.gm_lang_by_code(b"uk"), 0)
        seen = []
        for _ in range(3):
            lib.gm_lang_set(lib.next(1, 21))
            seen.append(lib.name())
        self.assertEqual(seen, [b"FR", b"JP", b"EN"])
        self.assertEqual(lib.next(-1, 21), self.jp)
        self.assertEqual(lib.next(1, 20), 1)             # записи до версії 21: мов було дві
        self.assertEqual(lib.gm_lang_set(0), 0)


@unittest.skipUnless(os.path.exists(os.path.join(EX, "fonts.json")), "немає build/extracted")
class CyrillicTest(unittest.TestCase):
    def test_every_font_has_all_letters(self):
        from PIL import Image
        with open(os.path.join(EX, "fonts.json"), encoding="utf-8") as f:
            metas = [m for m in json.load(f) if m["name"] not in cyrillic.SKIP]
        self.assertGreater(len(metas), 15)
        for m in metas:
            src = Image.open(os.path.join(EX, "fonts", re.sub(r"[^A-Za-z0-9_.-]", "_", m["name"]) + ".png")).convert("L")
            atlas, g = cyrillic.extend(cyrillic.Font(m, src))
            with self.subTest(font=m["name"], index=m["index"]):
                self.assertEqual(atlas.crop((0, 0) + src.size).tobytes(), src.tobytes())   # літери гри — без змін
                self.assertEqual([list(x) for x in g[:128]], [list(x) for x in m["glyphs"][:128]])
                look = {}
                for ch in cyrillic.UPPER + cyrillic.LOWER:
                    x, y, w, h, adv, _ = g[cyrillic.code(ch)]
                    self.assertTrue(0 <= x and 0 <= y and x + w <= atlas.width and y + h <= atlas.height)
                    self.assertGreater(adv, 1)
                    im = atlas.crop((x, y, x + w, y + h))
                    self.assertIsNotNone(im.getbbox(), ch)
                    look.setdefault((im.size, im.tobytes()), set()).add(ch.upper())
                self.assertEqual([v for v in look.values() if len(v) > 1], [])   # різні літери — різний вигляд


if __name__ == "__main__":
    unittest.main()
