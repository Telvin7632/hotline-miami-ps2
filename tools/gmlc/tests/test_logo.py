"""Заставка Abstraction Games після Devolver (D-94): накладка updated.py: LOGO_EVENTS, draw.c: hm_logo_sprite / hm_logo_next, рядок L запису."""
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(os.path.dirname(HERE))
ROOT = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)
EX = os.path.join(ROOT, "build", "extracted")
EXE = os.path.join(ROOT, "build", "pc", "hm_headless")

from gmlc import overlay_assets, updated  # noqa: E402

# кадри входу в rmDevolver, rmDennatonSplash, rmMenu. Devolver: alarm[0]=110 + 180/10 кадрів згасання = 128; друга фаза — стільки ж
PLAIN, LOGO = [1, 129, 312], [1, 257, 440]


@unittest.skipUnless(os.path.isdir(EX), "немає build/extracted")
class TestOverlay(unittest.TestCase):
    def test_only_devolver_draw(self):
        with open(os.path.join(EX, "objects.json"), encoding="utf-8") as f:
            objects = json.load(f)

        def code():
            return {(o["name"], e["name"], k): a["args"][0].replace("\r\n", "\n") for o in objects for e in o["events"]
                    for k, a in enumerate(e["actions"]) if a["kind"] == 7 and a["args"]}
        a = code()
        updated.apply_logo(objects)
        b = code()
        self.assertEqual([k for k in a if a[k] != b[k]], [("objDevolver", "Draw", 0)])
        d = b["objDevolver", "Draw", 0]
        self.assertEqual(d.replace("hm_logo_sprite(sprDevolver)", "sprDevolver")
                         .replace("if hm_logo_next() {fade=0 amount=0 alarm[0]=110} else room_goto_next()", "room_goto_next()"),
                         a["objDevolver", "Draw", 0])
        # друга фаза починається тим самим, що й Create (порт: 0x654c70 — fade=0, amount=0, alarm[0]=110)
        for x in ("fade=0", "amount=0", "alarm[0]=110"):
            self.assertIn("\n" + x + "\n", a["objDevolver", "Create", 0])

    def test_sprite_is_like_devolver(self):
        with open(os.path.join(EX, "sprites.json"), encoding="utf-8") as f:
            dev = next(s for s in json.load(f) if s and s["name"] == "sprDevolver")
        spec = next(s for s in overlay_assets.SPRITES if s["name"] == "sprUpdAbstraction")
        self.assertEqual((spec["xorig"], spec["yorig"]), (dev["xorig"], dev["yorig"]))
        img = overlay_assets.image(EX, spec)
        if img is None:
            self.skipTest("немає спрайтів WAD порту")
        self.assertEqual(img.size, (1200, 768))
        self.assertLessEqual(len(img.getcolors(1 << 21)), 256)   # T8 на PS2: без втрат, 901 КБ


@unittest.skipUnless(os.path.isfile(EXE) and os.path.isfile(os.path.join(EX, "wad_sprites", "sprAbstraction.png")),
                     "немає build/pc/hm_headless або спрайтів WAD порту")
class TestTiming(unittest.TestCase):
    def rooms(self, *args, layout="ps"):
        out = subprocess.run([EXE, "445", "--quiet", "--layout", layout, *args], cwd=ROOT, capture_output=True, text=True, timeout=60).stdout
        self.assertIn("runtime errors 0", out)
        return [int(f) for f, r in re.findall(r"frame (\d+): room \d+ (\w+)", out) if r in ("rmDevolver", "rmDennatonSplash", "rmMenu")]

    def test_phase_lasts_as_long_as_devolver(self):
        self.assertEqual(self.rooms(), PLAIN)
        self.assertEqual(self.rooms("--logo"), LOGO)
        self.assertEqual(self.rooms("--logo", layout="exe"), PLAIN)   # Original — без неї

    def test_restart_skips_both_logos(self):
        # objDevolver Create: є файл skip — одразу rmMenu, на наступному кадрі
        got = self.rooms("--logo", "--restart-at", "441")
        self.assertEqual(got[:3], LOGO)
        self.assertEqual(got[4] - got[3], 1, got)

    def test_recording_remembers_the_logo(self):
        with tempfile.TemporaryDirectory() as t:
            rec = os.path.join(t, "a.rec")
            for args, want in ((["--logo"], LOGO), ([], PLAIN)):
                self.rooms(*args, "--record", rec)
                with open(rec) as f:
                    self.assertEqual("\nL 1\n" in f.read(), want == LOGO)
                self.assertEqual(self.rooms("--replay", rec), want)
                self.assertEqual(self.rooms("--logo", "--replay", rec), want)   # вирішує запис, а не ключ


if __name__ == "__main__":
    unittest.main()
