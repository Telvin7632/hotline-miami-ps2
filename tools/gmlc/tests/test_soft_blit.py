"""Швидкі копії ss_draw_rect (soft_surf.c: rect_blit — плитки 1:1 і поверхня рівно 2×) = загальний шлях, піксель у піксель.

Та сама самоперевірка (src/platform/ps2/blit_selftest.c) іде на консолі на старті збірки DEBUG: там ядра — 128-бітні вставки EE.

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_soft_blit.py" -v
"""
import os
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
PS2 = os.path.join(ROOT, "src", "platform", "ps2")
GM = os.path.join(ROOT, "src", "gm")

PROG = r"""
#include <stdio.h>
unsigned plat_gs_opt_off;
unsigned blit_selftest(unsigned (*clock)(void), unsigned cyc[4]);
unsigned long ss_pixels_fast(void);
int main(void) { unsigned c[4], bad = blit_selftest(0, c); printf("bad=%u\n", bad); return bad != 0; }
"""


@unittest.skipUnless(shutil.which("gcc"), "gcc missing")
class TestSoftBlit(unittest.TestCase):
    def build(self, tmp, change=None):
        src, exe = os.path.join(tmp, "m.c"), os.path.join(tmp, "blit")
        with open(src, "w") as f:
            f.write(PROG)
        files = [src] + [os.path.join(PS2, n) for n in ("blit_selftest.c", "soft_surf.c", "ram_split.c", "texstore.c")]
        if change:
            with open(files[2], encoding="utf-8") as f:
                text = f.read()
            self.assertEqual(text.count(change[0]), 1, change[0])
            files[2] = os.path.join(tmp, "soft_surf.c")
            with open(files[2], "w", encoding="utf-8") as f:
                f.write(text.replace(*change))
        base = ["-std=gnu99", "-O1", "-g", "-Wall", "-I" + PS2, "-I" + GM, "-o", exe, *files,
                os.path.join(GM, "alloc_log.c"), "-lz", "-lm"]
        r = subprocess.run(["gcc", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"] + base, capture_output=True, text=True)
        if r.returncode:   # без бібліотек санітайзерів — звичайна збірка
            r = subprocess.run(["gcc"] + base, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr[-3000:])
        return subprocess.run([exe], capture_output=True, text=True, timeout=120)

    def test_same_pixels(self):
        with tempfile.TemporaryDirectory(prefix="hm_blit_") as tmp:
            run = self.build(tmp)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr[-2000:])

    def test_selftest_sees_a_wrong_pixel(self):
        # самоперевірка справді ходить швидким шляхом: зіпсоване ядро 2× і поріг альфи (у копії файла) вона помічає
        for bad in (("e[2 * i + 1] = p[i];", "e[2 * i + 1] = p[i] ^ (i == 3);"), ("if (wa >= 128u) {", "if (wa >= 127u) {")):
            with tempfile.TemporaryDirectory(prefix="hm_blit_") as tmp:
                run = self.build(tmp, bad)
                self.assertIn("bad=", run.stdout, run.stderr[-2000:])
                self.assertNotIn("bad=0\n", run.stdout, bad[0])


if __name__ == "__main__":
    unittest.main()
