"""Регресійні тести декомпілятора gm7dec.

Запуск:  python3 -I -m unittest discover -s tools/gm7dec/tests -v
Шлях до exe: змінна середовища HM_EXE або raw_dump/HotlineMiami_Original.exe.
"""

import copy
import hashlib
import os
import subprocess
import sys
import tempfile
import unittest

TOOLS = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ROOT = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)

from gm7dec import editions  # noqa: E402
from gm7dec.crypto import swap_table, reverse_table  # noqa: E402
from gm7dec.exe import parse_exe  # noqa: E402
from gm7dec.sections import parse_stream  # noqa: E402

EXE = os.environ.get("HM_EXE", os.path.join(ROOT, "raw_dump", "HotlineMiami_Original.exe"))
# SHA-256 розшифрованого потоку → (seed, його початок): Steam — legacy-збірка, на якій встановлено формат, і GOG
STREAMS = {"958d2ec29234d8813bafebcec6963f5e007d1564d79818f4d60e27c09fba383a": (7907, 0x5028),
           "e391ce6931ff8fddd76c7cbd4cffdf380a7ef784392e1580157586de5606f284": (26154, 10180)}


def by_name(items, name):
    for it in items:
        if it and it["name"] == name:
            return it
    raise KeyError(name)


@unittest.skipUnless(os.path.isfile(EXE), f"exe not found: {EXE}")
class TestGM7Dec(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with open(EXE, "rb") as f:
            cls.info = parse_exe(f.read())
        cls.game = parse_stream(cls.info["stream"])
        editions.normalise(cls.game)

    # --- R0.1 -------------------------------------------------------------
    def test_outer_decryption(self):
        self.assertEqual(STREAMS.get(hashlib.sha256(self.info["stream"]).hexdigest()), (self.info["seed"], self.info["stream_start"]))

    def test_settings_land_on_dll(self):
        self.assertEqual(self.info["dll_name"], "D3DX8.dll")
        self.assertEqual(self.info["settings"]["interpolate"], 0)

    # --- R0.2 -------------------------------------------------------------
    def test_section_counts(self):
        g = self.game
        expect = {"sounds": (71, 67), "sprites": (1475, 1425), "backgrounds": (5, 4),
                  "paths": (1, 0), "scripts": (844, 405), "fonts": (32, 24),
                  "timelines": (2, 2), "objects": (869, 848), "rooms": (169, 152)}
        for k, (slots, used) in expect.items():
            self.assertEqual(len(g[k]), slots, k)
            self.assertEqual(sum(1 for x in g[k] if x), used, k)
        self.assertEqual(len(g["room_order"]), 152)
        self.assertEqual(g["rooms"][g["room_order"][0]]["name"], "rmEnableSteam")

    # --- R0.3 -------------------------------------------------------------
    def test_script_table_is_gm_generator(self):
        self.assertEqual(reverse_table(swap_table(12345)), swap_table(61647))

    def test_scripts_checksum(self):
        # Контрольна сума всіх 405 скриптів (ім'я + код). До видалення старого дампу (R0.11)
        # перевірено: 398 скриптів побайтово збігалися з raw_dump/scripts, у 5 старий декодер
        # спотворював не-ASCII (sxeasy_*, scrGetMessageFrench), scrRotate має дубль.
        h = hashlib.sha256()
        for s in self.game["scripts"]:
            if s:
                h.update(s["name"].encode() + b"\0" + s["code"].encode("utf-8") + b"\0")
        self.assertEqual(h.hexdigest(), "b752657efa877095229aa6183ba713e3e31fa9a160f4e34f555700a0af68052e")
        self.assertIn("Dépêche-toi!", by_name(self.game["scripts"], "scrGetMessageFrench")["code"])

    def test_scripts_are_text(self):
        for s in self.game["scripts"]:
            if s:
                self.assertNotIn("\x00", s["code"], s["name"])

    # --- R0.4 -------------------------------------------------------------
    def test_object_indices_and_parents(self):
        objs = self.game["objects"]
        idx = {o["name"]: o["index"] for o in objs if o}
        self.assertEqual(idx["objPlayerMouse"], 0)
        self.assertEqual(idx["objWeapon"], 7)
        self.assertEqual(idx["objBullet"], 8)
        self.assertEqual(idx["objSolid"], 9)
        self.assertEqual(idx["objDoorV"], 21)
        self.assertEqual(idx["objDoorH"], 31)
        self.assertEqual(idx["objPlayer"], 44)
        self.assertEqual(by_name(objs, "objDoorH")["parent"], 21)
        self.assertEqual(by_name(objs, "objPlayerMouse")["parent"], 44)

    def _events(self, name):
        return [(e["type"], e["number"]) for e in by_name(self.game["objects"], name)["events"]]

    def test_door_events(self):
        self.assertEqual(self._events("objDoorV"),
                         [(0, 0), (3, 0), (4, 747), (4, 649), (4, 44), (4, 6), (8, 0)])
        self.assertEqual(self._events("objDoorH"),
                         [(0, 0), (3, 0), (4, 649), (4, 44), (4, 6), (8, 0)])

    def test_bullet_events_and_door_signs(self):
        self.assertEqual(self._events("objBullet"),
                         [(0, 0), (3, 0), (4, 420), (4, 191), (4, 173), (4, 59),
                          (4, 31), (4, 21), (4, 9), (7, 0)])
        ev = {(e["type"], e["number"]): e for e in by_name(self.game["objects"], "objBullet")["events"]}
        self.assertIn("other.swingspeed+=-vspeed*0.2", ev[(4, 31)]["actions"][0]["args"][0])
        self.assertIn("other.swingspeed+=hspeed*0.2", ev[(4, 21)]["actions"][0]["args"][0])

    # --- R0.5 / R0.6 (метадані) -------------------------------------------
    def test_masks(self):
        sp = self.game["sprites"]
        m = by_name(sp, "sprMask")
        self.assertEqual((m["width"], m["height"], m["xorig"], m["yorig"], m["precise"]), (16, 16, 8, 8, 0))
        self.assertEqual((m["bbox_left"], m["bbox_right"], m["bbox_top"], m["bbox_bottom"]), (0, 15, 0, 15))
        b = by_name(sp, "sprBullet")
        self.assertEqual((b["width"], b["height"], b["xorig"], b["yorig"], len(b["frames"])), (16, 3, 2, 1, 4))
        d = by_name(sp, "sprDoorV")
        self.assertEqual((d["xorig"], d["yorig"], d["bbox_right"], d["bbox_bottom"], d["precise"]), (2, 0, 3, 31, 1))

    def test_room(self):
        rm = by_name(self.game["rooms"], "rmTrainstationEntrance")
        self.assertEqual((rm["width"], rm["height"]), (640, 512))
        v = rm["views"][0]
        self.assertEqual((v["wview"], v["hview"], v["wport"], v["hport"]), (399, 255, 1200, 768))
        self.assertEqual(len(rm["instances"]), 147)
        self.assertEqual(len(rm["tiles"]), 1248)


WAD_SRC = os.environ.get("HM_WAD", os.path.join(ROOT, "raw_dump", "wad_assets", "GL"))


@unittest.skipUnless(os.path.exists(WAD_SRC), "WAD порту не знайдено")
class TestWadAtlas(unittest.TestCase):
    """Атлас PhyreEngine player.ags.phyre (D-87): будова, орієнтація, стрілка sprOffscreenLock."""

    def test_lock_arrow(self):
        from gm7dec import wad
        src = wad.WadSource(WAD_SRC)
        data = wad.read_any(src, "player.ags.phyre")
        self.assertEqual((len(wad.parse_atlas(data)), sum(map(len, wad.parse_atlas(data)))), (281, 2319))
        meta = {s["name"]: s for s in wad.parse_sprites(src.read("hotline_sprites.bin"))}
        fr = wad.find_atlas_sprite(data, meta["sprOffscreenLock"])
        self.assertEqual([f.size for f in fr], [(11, 11)] * 2)
        self.assertEqual(list(fr[0].getdata()), list(fr[1].getdata()))
        # вістря вгору: у верхньому рядку один піксель (контур), далі ширше
        a = fr[0].getchannel("A")
        self.assertEqual([sum(1 for x in range(11) if a.getpixel((x, y))) for y in range(11)], [1, 3, 5, 7, 9, 11, 11, 0, 0, 0, 0])
        self.assertEqual(fr[0].getpixel((5, 3)), (255, 0, 0, 255))

    def test_abstraction_logo(self):
        """Splash.ags.phyre (D-94): 42 кадри на 41 підтекстурі; sprAbstraction має розмір і рамку sprDevolver — без пікселів exe вибору немає."""
        from PIL import Image
        from gm7dec import wad
        src = wad.WadSource(WAD_SRC)
        data = wad.read_any(src, "Splash.ags.phyre")
        anims = wad.parse_atlas(data)
        self.assertEqual((sorted(map(len, anims)), len({r for a in anims for r in a})), ([1, 1, 1, 39], 41))
        spr = {s["name"]: s for s in wad.parse_sprites(src.read("hotline_sprites.bin"))}["sprAbstraction"]
        with self.assertRaises(ValueError):
            wad.find_atlas_sprite(data, spr)
        path = os.path.join(ROOT, "build", "extracted", "sprites", "sprDevolver", "0.png")
        if os.path.exists(path):
            fr = wad.find_atlas_sprite(data, spr, other=[Image.open(path)])
            self.assertEqual([f.size for f in fr], [(1200, 768)])
            self.assertEqual(fr[0].getpixel((0, 0)), (234, 234, 222, 255))   # тло, яким порт заливає поля (0x653de0)

    def test_room_order_puts_logo_between_devolver_and_dennaton(self):
        import struct
        from gm7dec import wad
        d = wad.WadSource(WAD_SRC).read("hotline_rooms.bin")
        p = 4 + 4 * struct.unpack_from("<I", d, 0)[0]
        self.assertEqual(struct.unpack_from("<4i", d, p + 4), (97, 171, 93, 1))

    def test_lock_sounds(self):
        """hotline_sounds.bin: гучність спільних звуків — як в exe; sndLock / sndRelease — індекси 71 / 72, повна гучність."""
        import json
        from gm7dec import wad
        snd = {s["gm_id"]: s for s in wad.parse_sounds(wad.WadSource(WAD_SRC).read("hotline_sounds.bin"))}
        self.assertEqual([(snd[i]["name"], snd[i]["volume"]) for i in (71, 72)], [("sndLock", 1.0), ("sndRelease", 1.0)])
        path = os.path.join(ROOT, "build", "extracted", "sounds.json")
        if os.path.exists(path):
            with open(path, encoding="utf-8") as f:
                for s in json.load(f):
                    if s["index"] in snd:
                        self.assertEqual((snd[s["index"]]["name"], snd[s["index"]]["volume"]), (s["name"], round(s["volume"], 2)))

    def test_not_an_atlas(self):
        from gm7dec import wad
        with self.assertRaises(ValueError):
            wad.parse_atlas(b"RYHP" + bytes(64 * 64 * 4), 64)


@unittest.skipUnless(os.path.isfile(EXE) and os.path.exists(WAD_SRC), "exe or WAD tables not found")
class TestWadMap(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from gm7dec.wad import WadSource, compare
        with open(EXE, "rb") as f:
            game = parse_stream(parse_exe(f.read())["stream"])
        cls.cmp = compare(game, WadSource(WAD_SRC))
        cls.gog = not any(x["index"] == 875 for x in cls.cmp["objects"]["port_only"])   # старіший WAD: об'єкта 875 і двох спрайтів ще немає

    def test_objects_share_index_space(self):
        o = self.cmp["objects"]
        self.assertEqual(o["same"], 847)
        # єдина правка порту в метаданих об'єктів: depth objLetter -2 -> -4
        self.assertEqual(o["differ"], [{"index": 798, "name": "objLetter", "exe_vs_wad": {"depth": [-2, -4]}}])
        self.assertEqual(sorted(x["index"] for x in o["port_only"]), [870, 871, 872, 873, 874] + [875] * (not self.gog))

    def test_sprites(self):
        s = self.cmp["sprites"]
        self.assertEqual((s["same"], len(s["differ"]), len(s["port_only"])), (1370, 55, 28 if self.gog else 30))

    def test_rooms_port_changes(self):
        r = self.cmp["rooms"]
        self.assertEqual((r["same"], len(r["differ"]), r["port_only"]), (138 if self.gog else 137, 14 if self.gog else 15, [169, 171, 173, 174]))
        names = {d["name"] for d in r["differ"]}
        self.assertIn("rmOfficeEntrance", names)      # порт: висота 480 -> 528
        self.assertEqual("rmTrainstationEntrance" in names, not self.gog)  # порт: доданий об'єкт #875
        self.assertIn("rmArcadeDownstairs", names)      # порт: +1 тайл


class TestWadFontGlyphs(unittest.TestCase):
    """export_font_glyphs: сторінка .png.phyre ПК-порту — RGBA8 у кінці файла, рядки знизу вгору (синтетичні дані)."""

    def test_export(self):
        import tempfile
        import shutil
        from PIL import Image
        from gm7dec.wad import WadSource, export_font_glyphs
        tmp = tempfile.mkdtemp(prefix="wadglyph_")
        try:
            os.makedirs(os.path.join(tmp, "GL", "Fonts"))
            os.makedirs(os.path.join(tmp, "Fonts"))
            w, h = 8, 4
            page = Image.new("RGBA", (w, h), (0, 0, 0, 0))
            page.putpixel((1, 0), (255, 0, 0, 255))     # гліф 2: x=1,y=0, 2×2, червоний верхній лівий піксель
            page.putpixel((2, 1), (0, 255, 0, 255))
            raw = page.transpose(Image.FLIP_TOP_BOTTOM).tobytes()   # як у файлі: знизу вгору
            with open(os.path.join(tmp, "GL", "Fonts", "fntT_0.png.phyre"), "wb") as f:
                f.write(b"HEADER" * 7 + raw)
            with open(os.path.join(tmp, "Fonts", "fntT.fnt"), "w") as f:
                f.write('<common lineHeight="4" base="3" scaleW="8" scaleH="4" pages="1"/>\n'
                        '<char id="2" x="1" y="0" width="2" height="2" xoffset="0" yoffset="-1" xadvance="2" page="0" chnl="15" />\n'
                        '<char id="65" x="4" y="0" width="2" height="2" xoffset="0" yoffset="0" xadvance="2" page="0" chnl="15" />\n')
            out = os.path.join(tmp, "out")
            meta = export_font_glyphs(WadSource(os.path.join(tmp, "GL")), out, fonts=("fntT",), ids=(2,))
            self.assertEqual(meta, {"fntT": {2: {"w": 2, "h": 2, "xoffset": 0, "yoffset": -1, "xadvance": 2}}})
            g = Image.open(os.path.join(out, "fntT", "2.png")).convert("RGBA")
            self.assertEqual(g.size, (2, 2))
            self.assertEqual(g.getpixel((0, 0)), (255, 0, 0, 255))
            self.assertEqual(g.getpixel((1, 1)), (0, 255, 0, 255))
            self.assertFalse(os.path.exists(os.path.join(out, "fntT", "65.png")))   # не кнопка — не експортується
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


class TestWadLocalization(unittest.TestCase):
    """parse_localization: заголовок мов і блок (u32 довжина, UTF-16, u32 id) — синтетичні дані."""

    def test_parse(self):
        import struct
        from gm7dec.wad import parse_localization
        recs = [(0, ""), (5, "Ab"), (7, "%X% c")]
        block = b"".join(struct.pack("<I", len(t.encode("utf-16-le"))) + t.encode("utf-16-le") + struct.pack("<I", i)
                         for i, t in recs)
        name = "English".encode("utf-16-le")
        hdr_len = 8 + 4 + len(name) + 4
        data = struct.pack("<II", len(recs), 1) + struct.pack("<I", len(name)) + name + struct.pack("<I", hdr_len) + block
        self.assertEqual(parse_localization(data), {"English": {0: "", 5: "Ab", 7: "%X% c"}})


WAD_DIR = os.path.join(ROOT, "raw_dump", "wad_assets", "GL")


@unittest.skipUnless(os.path.exists(EXE) and os.path.isdir(WAD_DIR), "немає копії гри")
class TestExtractAll(unittest.TestCase):
    def test_whole_run_reproduces_the_data(self):
        """Повне видобування з нуля проходить і дає рівно те, що вже лежить у build/extracted (2026-12-22: забутий імпорт ламав лише цей шлях)."""
        with tempfile.TemporaryDirectory() as d:
            r = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "gm7dec", "extract_all.py"), EXE, "--wad", WAD_DIR, "--out", d],
                               capture_output=True, text=True, timeout=300)
            self.assertEqual(r.returncode, 0, r.stderr[-800:])
            ready = os.path.join(ROOT, "build", "extracted")
            if os.path.isdir(ready):
                diff = subprocess.run(["diff", "-rq", d, ready], capture_output=True, text=True).stdout
                self.assertEqual(diff, "")


GOG_DIR = os.environ.get("HM_GOG", os.path.join(ROOT, "raw_dump", "gog"))   # HotlineMiami_Original.exe і HotlineMiami_GL.wad видання GOG


class TestEditions(unittest.TestCase):
    """editions.py: дані видання GOG зводяться до Steam."""

    def game(self, order, line):
        ev = {"type": 0, "number": 0, "actions": [{"args": ["//x\r\n" + line + "\r\nglobal.xbox=0\r\n"]}]}
        return {"rooms": [None, {"name": "rmTitle", "index": 1}, {"name": "rmEnableSteam", "index": 2}, {"name": "rmA", "index": 3}],
                "objects": [None, {"name": "objTitle", "events": [ev]}], "room_order": list(order)}

    def test_synthetic(self):
        steam = self.game((2, 1, 3), "//global.steamon=0")
        g = copy.deepcopy(steam)
        self.assertEqual(editions.normalise(g), "Steam")
        self.assertEqual(g, steam)
        g = self.game((1, 2, 3), "global.steamon=0")
        self.assertEqual(editions.normalise(g), "GOG")
        self.assertEqual(g, steam)

    def test_unknown_edition_is_an_error(self):
        for order, line in (((1, 2, 3), "//global.steamon=0"), ((2, 1, 3), "global.steamon=0"), ((1, 3), "global.steamon=0")):
            with self.assertRaises(editions.EditionError):
                editions.normalise(self.game(order, line))

    def test_lines(self):
        loc = {"English": {1: "a", 1808: "Kill two with the same brick", 1832: "Kill three"}, "French": {1808: "x", 1832: "y"}}
        self.assertTrue(editions.normalise_lines(loc))
        self.assertEqual(loc["English"], {1: "a", **editions.LINES["English"]})
        self.assertEqual(loc["French"], editions.LINES["French"])
        self.assertEqual(set(loc), {"English", "French"})
        self.assertFalse(editions.normalise_lines(loc))

    def test_real_copies(self):
        """Кожна копія гри, яка є, — відоме видання; є обидві — після зведення дані однакові. Не skip: build_all.sh вважає його помилкою"""
        got = {}
        for p in (EXE, os.path.join(GOG_DIR, "HotlineMiami_Original.exe")):
            if os.path.isfile(p):
                with open(p, "rb") as f:
                    g = parse_stream(parse_exe(f.read())["stream"])
                edition = editions.normalise(g)
                self.assertEqual(editions.normalise(g), "Steam")   # зведені дані — вигляду Steam
                got[edition] = {k: v for k, v in g.items() if k not in ("unknown0", "game_id", "guid", "padding_bytes", "offsets")}
        if len(got) == 2:
            for k in got["Steam"]:
                self.assertTrue(got["Steam"][k] == got["GOG"][k], k)


if __name__ == "__main__":
    unittest.main()
