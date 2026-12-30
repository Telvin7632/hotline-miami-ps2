"""Злитий шлях спрайта (plat_gs.c: sprite_fast / fq_flush, R1.9.2) малює те саме, що й звичайний (plat_draw_quad).

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_gssim_sprite.py" -v

hm_gssim з будь-яким бітом --opt-off злитого шляху не вмикає (fq_begin), а біт 16384 сам картинки не міняє — тож хеші
кадрів обох прогонів мають збігатися. Сцена — підвал диско (rmHouse3Basement: плитки танцполу — три текстури й два
змішування на кожну). Що злитий шлях справді працював, видно з кількості трикутників: квад, видимий наполовину, він
віддає GS цілим, а звичайний відкидає невидимий трикутник."""

import os
import re
import shutil
import subprocess
import unittest
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
GSSIM = os.path.join(ROOT, "build", "pc", "hm_gssim")


class TestColourFormula(unittest.TestCase):
    def test_integer_colour_equals_float(self):
        """FQ_C(v) = (257·v + 256) >> 9 — те саме, що col_mod(v / 255.0f) = (int)(v / 255 · 128 + 0.5) для кожного байта;
        до межі цілого щонайменше 0.0019, тож похибка float (≈ 1e-5) результату не міняє."""
        for v in range(256):
            exact = v * 128 / 255 + 0.5
            self.assertEqual((v * 257 + 256) >> 9, int(exact))
            self.assertGreater(min(exact % 1, 1 - exact % 1), 0.0019)

    def test_source_uses_the_checked_formula(self):
        with open(os.path.join(ROOT, "src", "platform", "ps2", "plat_gs.c"), encoding="utf-8") as f:
            self.assertIn("#define FQ_C(v) (((v) * 257u + 256u) >> 9)", f.read())


@unittest.skipUnless(shutil.which("make") and os.path.isfile(os.path.join(ROOT, "build", "game", "textures_ps2.bin")),
                     "build/game missing")
class TestGssimSprite(unittest.TestCase):
    def test_fused_path_draws_the_same_frames(self):
        r = subprocess.run(["make", "-f", "Makefile.pc", f"-j{os.cpu_count() or 4}", "build/pc/hm_gssim"],
                           cwd=ROOT, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout[-2000:] + r.stderr[-2000:])

        def run(extra):
            p = subprocess.run([GSSIM, "447", "--quiet", "--seed", "0", "--mode", "3", "--press", "A@320",
                                "--goto", "340:rmHouse3Downstairs", "--carry", "400:rmHouse3Basement",
                                "--frame-hash", "425-446", *extra],
                               cwd=ROOT, capture_output=True, text=True, errors="replace", timeout=400)
            out = p.stdout + p.stderr
            self.assertIn("помилок симулятора 0", out)
            return re.findall(r"fhash f=(\d+) h=(\w+)", out), int(re.search(r"трикутн (\d+)", out).group(1))
        with ThreadPoolExecutor(2) as ex:
            fused, slow = ex.map(run, ([], ["--opt-off", "16384"]))
        self.assertEqual(len(fused[0]), 22)
        self.assertEqual(fused[0], slow[0])
        self.assertGreater(fused[1], slow[1], "злитий шлях не вмикався")


if __name__ == "__main__":
    unittest.main()
