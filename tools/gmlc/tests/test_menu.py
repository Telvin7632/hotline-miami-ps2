"""Меню як в Updated (D-89): склад пунктів, «назад», екран CONTROLS, вихід. Числа й склад — docs/UPDATED_PORT.md, «Меню».

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_menu.py" -v
"""

import json
import os
import re
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

from gmlc import overlay_assets, updated, updated_menu  # noqa: E402
from gmlc.parser import parse  # noqa: E402

EX = os.path.join(ROOT, "build", "extracted")
EXE = os.path.join(ROOT, "build", "pc", "hm_headless")
GSSIM = os.path.join(ROOT, "build", "pc", "hm_gssim")


@unittest.skipUnless(os.path.isdir(EX), "build/extracted відсутній")
class TestMenuOverlay(unittest.TestCase):
    def load(self):
        with open(os.path.join(EX, "objects.json"), encoding="utf-8") as f:
            objects = json.load(f)
        src = {}
        for n in updated_menu.SCRIPTS:
            with open(os.path.join(EX, "scripts", n + ".gml"), encoding="utf-8") as f:
                src[n] = f.read()
        return src, objects

    def test_parses(self):
        src, objects = self.load()
        updated_menu.apply(src, objects)
        for s in src.values():
            parse(s)
        n = 0
        for o in objects:
            for e in o["events"]:
                if (o.get("name"), e["name"]) in updated_menu.EVENTS:
                    parse(e["actions"][0]["args"][0])
                    n += 1
        self.assertEqual(n, len(updated_menu.EVENTS))

    def test_anchor_mismatch_fails(self):
        src, objects = self.load()
        src["scrXboxMenuUp"] = src["scrXboxMenuUp"].replace("select=4", "select=5", 1)
        with self.assertRaises(updated.UpdatedError):
            updated_menu.apply(src, objects)

    def test_controls_table(self):
        self.assertEqual(len(updated_menu.CONTROLS), 17)
        with open(os.path.join(EX, "ids.json"), encoding="utf-8") as f:
            sprites = json.load(f)["sprites"]
        glyphs = {s["glyph"] for s in overlay_assets.SPRITES if s.get("text")}
        with open(os.path.join(EX, "wad_strings_en.json"), encoding="utf-8") as f:
            port = set(json.load(f).values())
        for move, control, condition, sprite in updated_menu.CONTROLS:
            self.assertIn(sprite, sprites)
            self.assertIn(move, port)                       # написи — рядки порту
            self.assertTrue(condition == "" or condition in port, condition)
            self.assertTrue({ord(c) for c in control if c != "/"} <= glyphs, (move, control))   # для кожної кнопки є значок


@unittest.skipUnless(os.path.isfile(EXE), "немає build/pc/hm_headless (make -f Makefile.pc)")
class TestMenuInGame(unittest.TestCase):
    OPTIONS = "DOWN@480,DOWN@500,DOWN@520,A@540"   # START, CONTINUE, ACHIEVEMENTS, OPTIONS, EXIT
    OPTIONS15 = "DOWN@500,DOWN@520,A@540"          # записи до версії 16: ACHIEVEMENTS у головному меню немає

    def rooms(self, press, *extra, layout="ps", frames="900"):
        out = subprocess.run([EXE, frames, "--quiet", "--layout", layout, *(("--press", press) if press else ()), *extra], cwd=ROOT,
                             capture_output=True, text=True, timeout=120).stdout
        self.assertIn("runtime errors 0", out)
        return [(int(f), n) for f, n in re.findall(r"frame (\d+): room \d+ (\w+)", out) if int(f) > 400]

    def names(self, *a, **k):
        return [n for _, n in self.rooms(*a, **k)]

    def test_options_has_controls_and_volume_only(self):
        self.assertEqual(self.names(self.OPTIONS + ",A@580"), ["rmControls"])                        # перший — CONTROLS
        more = ",DOWN@600" if os.path.exists(os.path.join(ROOT, "lang", "uk.po")) else ""             # LANGUAGE (D-101)
        self.assertEqual(self.names(self.OPTIONS + ",DOWN@570,DOWN@585" + more + ",A@630"), ["rmControls"])      # VOLUME — і знову він
        self.assertEqual(self.names(self.OPTIONS + ",DOWN@570,A@610"), [])                           # VOLUME — рівень того ж меню
        self.assertEqual(self.names(self.OPTIONS + ",B@570,A@610"), ["rmTutorial"])                  # ○ — назад, на START GAME

    def test_circle_leaves_volume_and_saves_it(self):
        with tempfile.TemporaryDirectory() as tmp:
            sav = os.path.join(tmp, "a.dat")
            # гучність змінено, ○: знову OPTIONS на CONTROLS (× відкриває його), volume.dat записано
            self.assertEqual(self.names(self.OPTIONS + ",DOWN@570,A@600,LX=-32767@640-660,B@700,A@730", "--save", sav), ["rmControls"])
            with open(sav + ".vol") as f:
                self.assertEqual(float(f.read().split()[0]), 90)   # 20 кадрів — 10 кроків

    def test_circle_on_main_menu_does_nothing(self):
        self.assertEqual(self.names("B@500"), [])
        self.assertEqual(self.names("BACK@500", layout="exe"), ["rmBandCredits"])   # exe: вихід

    def test_achievements_screen(self):
        """Третій пункт (місце LEADERBOARDS порту): кімната CONTROLS з іншим вмістом; униз — рядком сітки 9×4; ○ — назад; CONTROLS після неї — як був."""
        def select(press, frame):
            out = subprocess.run([EXE, str(frame + 10), "--quiet", "--layout", "ps", "--press", press, "--dump", str(frame)], cwd=ROOT,
                                 capture_output=True, text=True, timeout=120).stdout
            self.assertIn("runtime errors 0", out)
            m = re.search(r"objShowControls .*select=(\d+)", out)
            return m and int(m[1])
        go = "DOWN@500,DOWN@520,A@540"
        self.assertEqual(self.names(go + ",B@700"), ["rmControls", "rmMenu"])
        for keys, want in (("", 0), (",DOWN@700,DOWN@715,DOWN@730", 27), (",DOWN@700,DOWN@715,DOWN@730,DOWN@745", 0), (",LEFT@700", 34), (",LEFT@700,UP@715", 25),
                           (",LEFT@700,RIGHT@715", 0), (",UP@700,RIGHT@715", 28), (",RIGHT@700-760", 7)):   # утримання: 1 + (60 − 24) / 6
            self.assertEqual(select(go + keys, 790), want, keys)
        self.assertEqual(select(go + ",B@700,DOWN@860,DOWN@880,DOWN@900,A@920,A@950,RIGHT@1100,DOWN@1120", 1150), 1)   # CONTROLS: «вниз» нічого не робить

    def test_exit_game(self):
        self.assertEqual(self.names("UP@500,A@540"), ["rmBandCredits"])

    def test_old_recording_keeps_old_menu(self):
        with tempfile.TemporaryDirectory() as tmp:
            rec = os.path.join(tmp, "a.rec")
            self.rooms("B@500", "--record", rec)
            with open(rec) as f:
                text = f.read()
            self.assertTrue(text.startswith("HMREC 22 "))
            got = {}
            for ver in (10, 9):
                with open(rec, "w") as f:
                    f.write(text.replace("HMREC 22", f"HMREC {ver}", 1))
                got[ver] = self.names("", "--replay", rec)
            self.assertEqual(got, {10: [], 9: ["rmBandCredits"]})

    def test_controls_has_17_entries(self):
        # «ліво» з першого — на останню дію (Restart, 16), ще 16 разів «ліво» — знову Walk: 17 натискань по колу
        out = subprocess.run([EXE, "1500", "--quiet", "--layout", "ps", "--press", self.OPTIONS + ",A@580," + ",".join(f"LEFT@{700 + 20 * k}" for k in range(16)),
                              "--dump", "1100"], cwd=ROOT, capture_output=True, text=True, timeout=120).stdout
        self.assertIn("runtime errors 0", out)
        self.assertIn("objShowControls", out)


@unittest.skipUnless(os.path.isfile(EXE), "немає build/pc/hm_headless (make -f Makefile.pc)")
class TestResolutionItem(unittest.TestCase):
    """RESOLUTION 480I / 240P (D-90): пункт є лише там, де платформа вміє, або якщо він був під час запису (рядок C)"""
    BUTTON = {"UP": 1, "DOWN": 2, "A": 0x1000, "B": 0x2000}

    def replay(self, press, screen, ver=10):
        rows = []
        for p in press.split(","):
            b, f = p.split("@")
            rows += [f"P {f} 1 {self.BUTTON[b]:x} 0 0 0 0 0 0", f"P {int(f) + 4} 1 0 0 0 0 0 0 0"]
        with tempfile.TemporaryDirectory() as tmp:
            rec, again = os.path.join(tmp, "a.rec"), os.path.join(tmp, "b.rec")
            with open(rec, "w") as f:
                f.write("\n".join([f"HMREC {ver} --layout ps", "S 0", *screen, "P 0 1 0 0 0 0 0 0 0", *rows, "E 900"]) + "\n")
            out = subprocess.run([EXE, "900", "--quiet", "--layout", "ps", "--replay", rec, "--record", again], cwd=ROOT,
                                 capture_output=True, text=True, timeout=120).stdout
            self.assertIn("runtime errors 0", out)
            with open(again) as f:
                return [n for f_, n in re.findall(r"frame (\d+): room \d+ (\w+)", out) if int(f_) > 400], re.findall(r"^C .*", f.read(), re.M)

    def test_third_item(self):
        opt = TestMenuInGame.OPTIONS15
        one = ["C 0 79 31 5 0"]
        # CONTROLS → вгору — RESOLUTION: × лишає в меню; ще раз униз — CONTROLS. Без рядка C вгору — VOLUME, і далі інше меню
        self.assertEqual(self.replay(opt + ",UP@570,A@600,DOWN@630,A@660", one)[0], ["rmControls"])
        self.assertEqual(self.replay(opt + ",UP@570,A@600,DOWN@630,A@660", [])[0], [])
        # CONTROLS, VOLUME, RESOLUTION, знову CONTROLS
        self.assertEqual(self.replay(opt + ",DOWN@570,DOWN@590,DOWN@610,A@640", one)[0], ["rmControls"])
        self.assertEqual(self.replay(opt + ",DOWN@570,DOWN@590,A@640", one)[0], [])
        # ○ — назад у головне меню
        self.assertEqual(self.replay(opt + ",UP@570,B@600,A@640", one)[0], ["rmTutorial"])

    def test_achievements_in_options_of_version_15(self):
        # CONTROLS → вгору — ACHIEVEMENTS (список); ○ — назад на той самий рядок, униз — CONTROLS
        self.assertEqual(self.replay(TestMenuInGame.OPTIONS15 + ",UP@570,A@590,B@620,DOWN@640,A@660", [], 15)[0], ["rmControls"])

    def test_memory_card_item(self):
        # MEMORY CARD (D-96) — четвертий, з версії 14: вгору з CONTROLS; × без записаної відповіді нічого не робить
        opt, one = TestMenuInGame.OPTIONS15, ["C 0 79 31 5 0"]
        self.assertEqual(self.replay(TestMenuInGame.OPTIONS + ",DOWN@570,DOWN@590,DOWN@610,DOWN@630,A@660", one, 16)[0], ["rmControls"])
        for ver, rooms in ((14, ["rmControls"]), (13, [])):
            self.assertEqual(self.replay(opt + ",UP@570,A@600,DOWN@630,A@660", one, ver)[0], ["rmControls"])
            self.assertEqual(self.replay(opt + ",DOWN@570,DOWN@590,DOWN@610,DOWN@630,A@660", one, ver)[0], rooms)
        self.assertEqual(self.replay(opt + ",UP@570,A@600", one, 14)[1], one)            # не RESOLUTION
        self.assertEqual(len(self.replay(opt + ",UP@570,A@600", ["C 0 79 31 5 0", "C 601 79 15 5 1"], 13)[1]), 2)

    def test_recording_keeps_switches(self):
        # повторний запис відтворення: ті самі рядки C (зміна — з кадру після натискання); без C у записі — жодного
        lines = ["C 0 79 31 5 0", "C 601 79 15 5 1", "C 641 79 31 5 0"]
        self.assertEqual(self.replay(TestMenuInGame.OPTIONS15 + ",UP@570,A@600,A@640", lines)[1], lines)
        self.assertEqual(self.replay(TestMenuInGame.OPTIONS15 + ",UP@570,A@600,A@640", [])[1], [])


@unittest.skipUnless(os.path.isfile(GSSIM), "немає build/pc/hm_gssim (make -f Makefile.pc)")
class TestResolutionSwitch(unittest.TestCase):
    """Перемикання під час гри на рендері PS2 (plat_gs.c): картинка — точнісінько така, як від запуску одразу в цьому режимі. Симулятор під
    час перемикання псує всю відеопам'ять за буферами кадру, тож забуте на старому місці було б видно."""
    ITEM = "DOWN@45,DOWN@60,DOWN@75,A@90,DOWN@100,DOWN@110"   # CONTROLS → VOLUME → RESOLUTION

    def run_sim(self, mode, press, *extra):
        out = subprocess.run([GSSIM, "160", "--quiet", "--layout", "ps", *(("--mode", str(mode)) if mode else ()), "--goto", "5:rmMenu", "--press", press,
                              "--frame-hash", "100-160", *extra], cwd=ROOT, capture_output=True, text=True, timeout=300).stdout
        self.assertIn("помилок симулятора 0;", out)
        self.assertIn("помилок виконання гри 0;", out)
        return dict(re.findall(r"fhash f=(\d+) h=(\w+)", out)), re.findall(r"screen mode=\d (\d+x\d+)", out), out

    def test_same_picture_as_started_in_that_mode(self):
        p240, _, _ = self.run_sim(3, self.ITEM)
        i480, _, _ = self.run_sim(4, self.ITEM)
        got, modes, _ = self.run_sim(4, self.ITEM + ",A@120")
        self.assertEqual(modes, ["640x240"])
        self.assertEqual(got["119"], i480["119"])
        for f in range(121, 160):
            self.assertEqual(got[str(f)], p240[str(f)], f)
        got, modes, _ = self.run_sim(4, self.ITEM + ",A@120,RIGHT@130", "--late")   # GS виконує чергу якнайпізніше, як на консолі
        self.assertEqual(modes, ["640x240", "640x448"])
        for f in range(131, 160):
            self.assertEqual(got[str(f)], i480[str(f)], f)

    def test_choice_is_saved(self):
        with tempfile.TemporaryDirectory() as tmp:
            sav = os.path.join(tmp, "a.dat")
            _, modes, out = self.run_sim(None, self.ITEM + ",LEFT@120", "--save", sav)
            self.assertEqual(modes, ["640x240"])
            with open(sav + ".vol") as f:
                self.assertEqual([float(x) for x in f.read().split()][:4], [100, 100, 0, 1])   # п'яте — мова, якщо є переклад
            # наступний запуск — одразу 240p (буфери кадру — 0x140000), без перемикання; явний --mode головніший за збережене
            _, modes, out = self.run_sim(None, self.ITEM, "--save", sav)
            self.assertEqual((modes, "vram_pool=0x140000" in out), ([], True))
            _, modes, out = self.run_sim(4, self.ITEM, "--save", sav)
            self.assertEqual((modes, "vram_pool=0x230000" in out), ([], True))


if __name__ == "__main__":
    unittest.main()
