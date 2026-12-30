"""R1.8.7: screen_refresh поза кадром на PS2-рендері (hm_gssim — той самий plat_gs.c, що на PS2).

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_screen_refresh.py" -v

scrShowDate (Create objEffectorHouse у rmSequence1): draw_clear один раз, далі 100 ітерацій — текст дати кольором
merge_color(c_black, c_white, i/60) (i = 0…60, далі 60), sleep, screen_refresh. Раннер GM 7.0 показує задній буфер
D3D8 із SwapEffect = COPY (docs/GM7_RUNNER.md, розділ 10): після показу вміст зберігається, текст накопичується
поверх. Перевіряється: показ N (gm_refresh_count) — найяскравіший піксель = 255 · (N − 1) / 60 (до 60) з точністю
до 1 (модуляція кольору вершини текстурою на GS); освітлених пікселів однаково на всіх показах після першого
(той самий текст, лише яскравіший — без копії буфера після показу половина показів малювалася б у неочищений буфер).
"""

import os
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
EXE = os.path.join(ROOT, "build", "pc", "hm_gssim")
SHOTS = (1, 15, 30, 45, 60, 61, 100)


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    parts = data.split(maxsplit=4)   # P6 w h 255 пікселі
    assert parts[0] == b"P6", path
    w, h = int(parts[1]), int(parts[2])
    return w, h, parts[4][:w * h * 3]


@unittest.skipUnless(shutil.which("make") and os.path.isfile(os.path.join(ROOT, "build", "game", "textures_ps2.bin")),
                     "build/game missing")
class TestScreenRefresh(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        r = subprocess.run(["make", "-f", "Makefile.pc", f"-j{os.cpu_count() or 4}", "build/pc/hm_gssim"], cwd=ROOT,
                           capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(r.stdout[-3000:] + r.stderr[-3000:])
        cls.tmp = tempfile.mkdtemp(prefix="hm_r187_")
        args = [EXE, "345", "--quiet", "--autoA", "20", "--goto", "340:rmSequence1"]
        for n in SHOTS:
            args += ["--shot-refresh", f"{n}:{cls.tmp}/r{n}.ppm"]
        cls.out = subprocess.run(args, cwd=ROOT, capture_output=True, text=True, timeout=600).stdout

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def test_fade_brightness_follows_merge_color(self):
        self.assertIn("помилок виконання гри 0", self.out)
        lit = []
        for n in SHOTS:
            w, h, px = read_ppm(os.path.join(self.tmp, f"r{n}.ppm"))
            self.assertEqual((w, h), (640, 448))
            i = min(n - 1, 60)
            self.assertLessEqual(abs(max(px) - 255 * i / 60), 1, (n, max(px)))
            if n > 1:
                lit.append(sum(1 for k in range(0, len(px), 3) if max(px[k:k + 3]) > 8))
        self.assertGreater(lit[0], 0)
        self.assertEqual(len(set(lit)), 1, lit)   # той самий текст, лише яскравіший: копія буфера після показу


@unittest.skipUnless(shutil.which("make") and os.path.isfile(os.path.join(ROOT, "build", "game", "textures_ps2.bin")),
                     "build/game missing")
class TestPortFonts(unittest.TestCase):
    """D-105: краї літер у шрифтах порту напівпрозорі — намальовані 100 разів поверх себе, вони ставали суцільними, і дата жирніла. Колір
    лінійний за i, тож без накопичення показ N — це показ 100, помножений на (N − 1) / 60."""

    def test_date_does_not_pile_up(self):
        subprocess.run(["make", "-f", "Makefile.pc", f"-j{os.cpu_count() or 4}", "build/pc/hm_gssim"], cwd=ROOT, capture_output=True, check=True)
        with tempfile.TemporaryDirectory(prefix="hm_date_") as tmp:
            for room in ("rmSequence1", "rmRewind"):   # rmRewind: ще й проєкція на все вікно після surface_reset_target (раннер, 0x4a2ba8)
                a, b = os.path.join(tmp, "a.ppm"), os.path.join(tmp, "b.ppm")
                r = subprocess.run([EXE, "342", "--quiet", "--layout", "ps", "--lang", "ru", "--autoA", "20", "--goto", f"340:{room}", "--shot-refresh", f"30:{a}",
                                    "--shot-refresh", f"100:{b}"], cwd=ROOT, capture_output=True, text=True, timeout=600)
                self.assertIn("помилок виконання гри 0", r.stdout, room)
                pa, pb = read_ppm(a)[2], read_ppm(b)[2]
                self.assertGreater(max(pb), 250, room)
                self.assertLessEqual(max(abs(x - y * 29 / 60) for x, y in zip(pa, pb)), 3, room)
