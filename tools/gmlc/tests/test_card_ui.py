"""Memory Card на екрані (D-96): src/gm/card.c і рівень 5 меню (updated_menu.py) з умовними картами hm_gssim (--card, card_demo.c).
Логіка самих карт — tools/tests/test_mc_save.py."""

import os
import re
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
GSSIM = os.path.join(ROOT, "build", "pc", "hm_gssim")
HEADLESS = os.path.join(ROOT, "build", "pc", "hm_headless")
ICON = os.path.join(ROOT, "build", "extracted", "wad_sprites", "savingAnimation")
OPTIONS15 = "DOWN@60-62,DOWN@75-77,A@90-92"          # записи до версії 16: ACHIEVEMENTS у головному меню немає
OPTIONS = "DOWN@45-47," + OPTIONS15
LANG = "D" if os.path.exists(os.path.join(ROOT, "lang", "uk.po")) else ""   # є переклад — під MEMORY CARD ще LANGUAGE (D-101)
CARDS = OPTIONS + ",UP@98-100" * len(LANG) + ",UP@107-109,A@120-122"          # вгору з CONTROLS — MEMORY CARD
CARDS14 = OPTIONS15 + ",UP@105-107,A@120-122"
USE, LOAD, OVERWRITE = range(3)
BUTTON = {"U": "UP", "D": "DOWN", "X": "A", "O": "B"}


def keys(text, start):   # U, D, X (×), O (○) — по 20 кадрів
    return "".join(f",{BUTTON[c]}@{start + 20 * k}-{start + 20 * k + 2}" for k, c in enumerate(text))


@unittest.skipUnless(os.path.isfile(GSSIM), "немає build/pc/hm_gssim (make -f Makefile.pc)")
class TestCardScreen(unittest.TestCase):
    def sim(self, frames, *args):
        r = subprocess.run([GSSIM, str(frames), "--quiet", "--layout", "ps", "--goto", "5:rmMenu", *args], cwd=ROOT, capture_output=True,
                           text=True, timeout=240)
        self.assertEqual(r.returncode, 0, r.stderr[-300:])
        self.assertIn("помилок симулятора 0;", r.stdout)
        self.assertIn("помилок виконання гри 0;", r.stdout)
        return r.stdout

    def menu(self, cards, text, first=CARDS, start=140):
        """натискання text після відкриття екрана → вибір [(слот, дія)], кімнати після кадру 100, чи екран закрито"""
        out = self.sim(start + 20 * len(text) + 90, "--no-raster", "--card", cards, "--press", first + keys(text, start))
        return ([tuple(map(int, m)) for m in re.findall(r"вибір: слот (-?\d+), дія (\d+)", out)],
                [r for f, r in re.findall(r"кадр (\d+): кімната (\w+)", out) if int(f) > 100],
                out.count("екран відкрито") == out.count("екран закрито") > 0)

    def test_options_row(self):
        menu, dx = ["rmControls"], LANG + "DX"   # після закриття стоїмо на MEMORY CARD: униз — CONTROLS, ×
        self.assertEqual(self.menu("ours:14,free:500", "DX" + dx), ([(1, USE)], menu, True))     # друга карта — нове збереження
        self.assertEqual(self.menu("ours:14,free:500", "UX" + dx), ([(-1, USE)], menu, True))    # грати без збереження
        self.assertEqual(self.menu("ours:14,none", "DXO" + dx), ([], menu, True))                # карти немає — вибрати не можна, ○ — назад
        self.assertEqual(self.menu("ours:14,save:3", "DXOO" + dx), ([], menu, True))             # з питання ○ — до слотів, ще раз — у меню
        self.assertEqual(self.menu("ours:14,save:3", "DXDX" + dx), ([(1, OVERWRITE)], menu, True))
        picks, rooms, closed = self.menu("ours:14,save:3", "DXX")
        self.assertEqual((picks, rooms, closed), ([(1, LOAD)], ["rmEnableSteam", "rmDevolver", "rmMenu"], True))   # знову меню — з іншим збереженням

    def test_question_on_entry(self):
        start = ["rmTutorial"]   # після відповіді — головне меню, START GAME
        for cards, text, want in (("free:7000,free:120,1", "DXX", (1, USE)), ("full:12,none,3", "XX", (-1, USE)), ("ours:14,save:3,2", "XX", (0, USE))):
            picks, rooms, closed = self.menu(cards, text, "A@1-2", 60)
            self.assertEqual((picks, rooms[:1], closed), ([want], start, True), cards)
        self.assertEqual(self.menu("ours:14,save:3,2", "DX", "A@1-2", 100)[:2], ([(1, LOAD)], ["rmEnableSteam", "rmDevolver", "rmMenu"]))
        self.assertEqual(self.menu("ours:14,save:3,2", "OO", "A@1-2", 60), ([], [], False))   # без відповіді не закрити
        # запис не вдався, а на карті — чуже збереження: спершу питання, а не одразу завантаження
        self.assertEqual(self.menu("save:14,none,4", "XDX", "A@1-2", 60)[0], [(0, OVERWRITE)])
        self.assertEqual(self.menu("save:14,none", "X", "A@1-2", 60)[0], [])                  # питати нічого

    def shot(self, f, *args):
        from PIL import Image
        with tempfile.TemporaryDirectory() as tmp:
            p = os.path.join(tmp, "a.ppm")
            self.sim(f + 1, "--raster-from", str(f - 3), "--shot", f"{f}:{p}", *args)
            return Image.open(p).convert("RGB").copy()

    @unittest.skipUnless(os.path.isdir(ICON), "немає значка (extract_all без --wad)")
    def test_icon_place_and_pace(self):
        """Правий нижній кут — 0.925 видимих 320×224 (296, 207), кадр анімації — кожні 6 кадрів гри, як в Updated."""
        from PIL import Image
        for f, k in ((60, 0), (65, 0), (66, 1), (60 + 6 * 7 + 3, 7), (60 + 66, 0)):
            # D3D8: спрайт — на півпікселя світу лівіше й вище, тобто на піксель кадру
            im = self.shot(f, "--mode", "4", "--card", "ours:14,none", "--card-busy", "60-200").crop((591 - 54, 413 - 42, 591, 413))
            icon = Image.open(os.path.join(ICON, f"{k}.png")).convert("RGBA").resize((54, 42), Image.NEAREST)
            bad = [(x, y) for y in range(42) for x in range(54)
                   if icon.getpixel((x, y))[3] == 255 and max(abs(a - b) for a, b in zip(icon.getpixel((x, y))[:3], im.getpixel((x, y)))) > 1]
            self.assertEqual(bad, [], (f, k))

    def added(self, mode, *args):
        """рамка пікселів, які змінили args"""
        from PIL import ImageChops
        box = ImageChops.difference(self.shot(60, "--mode", mode, "--card", "ours:14,none"), self.shot(60, "--mode", mode, *args)).getbbox()
        self.assertIsNotNone(box)
        return box

    def test_text_fits_the_screen(self):
        """Стани слотів, питання й повідомлення — у безпечній зоні ТВ (по 16 пікселів світу з боків) в обох режимах екрана."""
        for mode, low in (("4", 418), ("3", 223)):   # 418 — низ EXIT GAME: на еталоні під питанням видно головне меню
            for args in (["--card", "ours:14,save:20,4"], ["--card", "full:12,unread,3"], ["--card", "free:7999,free:7999,1"], ["--card", "bad,ours:20,2"],
                         ["--card", "ours:14,none", "--card-fail", "50-70:2:0"], ["--card", "ours:14,none", "--card-fail", "50-70:5:1"]):
                box = self.added(mode, *args)
                self.assertGreaterEqual(box[0], 32, (mode, args))
                self.assertLessEqual(box[2], 608, (mode, args))
                self.assertLessEqual(box[3], low, (mode, args))


@unittest.skipUnless(os.path.isfile(HEADLESS), "немає build/pc/hm_headless (make -f Makefile.pc)")
class TestRecordedAnswers(unittest.TestCase):
    """Відтворення без карт: відповіді екрана карт — рядки B запису; меню проходить ті самі кроки."""

    def replay(self, answers):
        hold = {"UP": 1, "DOWN": 2, "A": 0x1000}
        rows = []
        for p in (CARDS14 + keys("DX", 140) + keys("DX", 200)).split(","):
            b, f = p.split("@")
            f = int(f.split("-")[0])
            rows += [f"P {f} 1 {hold[b]:x} 0 0 0 0 0 0", f"P {f + 3} 1 0 0 0 0 0 0 0"]
        with tempfile.TemporaryDirectory() as tmp:
            rec, again = os.path.join(tmp, "a.rec"), os.path.join(tmp, "b.rec")
            with open(rec, "w") as f:
                f.write("\n".join(["HMREC 14 --layout ps", "S 0", "C 0 79 31 5 0", "P 0 1 0 0 0 0 0 0 0", *answers, *rows, "E 300"]) + "\n")
            out = subprocess.run([HEADLESS, "300", "--quiet", "--layout", "ps", "--goto", "5:rmMenu", "--replay", rec, "--record", again], cwd=ROOT,
                                 capture_output=True, text=True, timeout=120).stdout
            self.assertIn("runtime errors 0", out)
            with open(again) as f:
                return [n for f_, n in re.findall(r"frame (\d+): room \d+ (\w+)", out) if int(f_) > 100], re.findall(r"^B .*", f.read(), re.M)

    def test_answers_are_replayed(self):
        # × на MEMORY CARD відкрив екран на слоті 1, × на слоті 2 повернув в OPTIONS: далі вниз і × — CONTROLS
        lines = ["B 120 1", "B 160 4"]
        self.assertEqual(self.replay(lines), (["rmControls"], lines))
        # на слоті 2 завантажено інше збереження — меню з початку
        lines = ["B 120 1", "B 160 3"]
        rooms, again = self.replay(lines)
        self.assertEqual((rooms[:3], again), (["rmEnableSteam", "rmDevolver", "rmMenu"], lines))
        # карт під час запису не було: × на MEMORY CARD нічого не робив, перше ж «униз» — CONTROLS
        self.assertEqual(self.replay([]), (["rmControls"], []))
        # екран відкрито, а × на слоті без карти — без відповіді: лишаємось в екрані
        self.assertEqual(self.replay(["B 120 1"]), ([], ["B 120 1"]))


if __name__ == "__main__":
    unittest.main()
