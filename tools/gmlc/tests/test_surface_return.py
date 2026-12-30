"""D-65 (R1.8.6, рішення автора 7.8 (б)): поверхня з кров'ю при поверненні на поверх — знімок surf3 у
sprite_create_from_surface (стиснені тайли програмної поверхні, src/platform/ps2/soft_surf.c: ss_snap_*).

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_surface_return.py" -v

hm_gssim (той самий plat_gs.c і програмні поверхні, що на PS2), метро: ворога добито (кров), спуск (Room End
objSurfacer: калюжі запікаються в surf3, знімок), повернення (знімок малюється в нову surf3). Перевіряється:
знімки стиснені; поверхні після повернення побайтно як в еталоні (--dyn-ref: знімок розгорнуто в повну поверхню й
намальовано звичайною вибіркою); у surf3 після повернення є кров, якої не було в запеченій підлозі. Два прогони
паралельно, ≈ 50 с.
"""

import os
import re
import shutil
import subprocess
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
EXE = os.path.join(ROOT, "build", "pc", "hm_gssim")
KILL = "LY=32767@400-470," + ",".join(f"RT=255@{f}-{f + 6}" for f in range(480, 760, 14))


@unittest.skipUnless(shutil.which("make") and os.path.isfile(os.path.join(ROOT, "build", "game", "textures_ps2.bin")),
                     "build/game missing")
class TestSurfaceReturn(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        r = subprocess.run(["make", "-f", "Makefile.pc", f"-j{os.cpu_count() or 4}", "build/pc/hm_gssim"], cwd=ROOT,
                           capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(r.stdout[-3000:] + r.stderr[-3000:])
        cls.tmp = tempfile.mkdtemp(prefix="hm_d65_")
        base = [EXE, "800", "--quiet", "--autoA", "20", "--goto", "340:rmTrainstationEntrance", "--press", KILL,
                "--carry", "600:rmTrainstationDownstairs", "--carry", "700:rmTrainstationEntrance",
                "--surf-hash", "795-795"]
        runs = [base + ["--dump-surf", f"598:{cls.tmp}/before", "--dump-surf", f"795:{cls.tmp}/after"],
                base + ["--dyn-ref"]]
        with ThreadPoolExecutor(2) as ex:
            cls.out = list(ex.map(lambda a: subprocess.run(a, cwd=ROOT, capture_output=True, text=True,
                                                            timeout=900).stdout, runs))

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def test_snapshots_created_and_compressed(self):
        snaps = [int(kb) for kb in re.findall(r"\[gs\] dyn sprite \d+ from surface \d+ \d+x\d+: (\d+) KB", self.out[0])]
        self.assertEqual(len(snaps), 2, self.out[0][-1500:])       # виходи з верхнього й нижнього поверхів
        self.assertTrue(all(0 < kb < 512 for kb in snaps), snaps)  # сирі тайли surf3 — ≈ 5 МБ
        self.assertIn("помилок виконання гри 0", self.out[0])

    def test_tiled_draw_matches_reference(self):
        h = [re.findall(r"surfhash f=795 n=\d+ h=(\w+)", o) for o in self.out]
        self.assertTrue(h[0] and h[1], self.out[0][-800:])
        self.assertEqual(h[0], h[1])

    def test_blood_is_back_after_return(self):
        from PIL import Image
        files = os.listdir(self.tmp)
        # surf3 (підлога й кров) у цьому детермінованому сценарії — програмна поверхня №2 (файли «_s2_»): surf2
        # створюється раніше (№1); після повернення №1 — ще surf2 нижнього поверху (інший розмір)
        surf3 = lambda p: [f for f in files if f.startswith(p + "_s2_")]
        self.assertEqual((len(surf3("before")), len(surf3("after"))), (1, 1), files)
        a = Image.open(os.path.join(self.tmp, surf3("before")[0])).convert("RGB")
        b = Image.open(os.path.join(self.tmp, surf3("after")[0])).convert("RGB")
        self.assertEqual(a.size, b.size)
        pa, pb = a.load(), b.load()
        w, h = a.size
        red = lambda p: p[0] > 90 and p[1] < 40 and p[2] < 40
        ra = sum(red(pa[x, y]) for y in range(0, h, 2) for x in range(0, w, 2))
        rb = sum(red(pb[x, y]) for y in range(0, h, 2) for x in range(0, w, 2))
        diff = sum(pa[x, y] != pb[x, y] for y in range(0, h, 2) for x in range(0, w, 2))
        # калюжі крові запікаються в surf3 на Room End і повертаються зі знімком; решта підлоги — та сама
        self.assertGreater(rb, ra + 100, (ra, rb))
        self.assertLess(diff, (w // 2) * (h // 2) // 100, diff)   # < 1 % пікселів


if __name__ == "__main__":
    unittest.main()
