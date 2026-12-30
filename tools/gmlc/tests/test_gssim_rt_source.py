"""Рендер-ціль GS як джерело програмної поверхні (PS2 / hm_gssim, 2026-12-11).

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_gssim_rt_source.py" -v

scrSurfaceTiles запікає підлогу: surf1 розміром з кімнату → draw_surface_ext(surf1, 0, 0, 3, 3) у global.surf3.
У rmPizzaHut1 (400×360) surf1 — RT у VRAM, surf3 — програмна; раніше виклик відкидався, і підлоги не було (консоль,
запис автора r196_author1.rec, кадр 14 118+). Еталон — той самий прогін з --soft-surf (усі поверхні програмні, RT
не беруть участі): запечені програмні поверхні (--dump-surf) мають бути побайтно однакові.
"""

import glob
import os
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
GSSIM = os.path.join(ROOT, "build", "pc", "hm_gssim")


@unittest.skipUnless(shutil.which("make") and os.path.isfile(os.path.join(ROOT, "build", "game", "textures_ps2.bin")),
                     "build/game missing")
class TestGssimRtSource(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        r = subprocess.run(["make", "-f", "Makefile.pc", f"-j{os.cpu_count() or 4}", "build/pc/hm_gssim"],
                           cwd=ROOT, capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(r.stdout[-3000:] + r.stderr[-3000:])

    def dump(self, tmp, tag, extra):
        r = subprocess.run([GSSIM, "--rtz", "--quiet", "--goto", "340:rmPizzaHut1", *extra,
                            "--dump-surf", f"400:{os.path.join(tmp, tag)}", "402"],
                           cwd=ROOT, capture_output=True, text=True, timeout=600)
        self.assertEqual(r.returncode, 0, r.stderr[-2000:])
        def read(p):
            with open(p, "rb") as f:   # без ResourceWarning (аудит 2026-12-16, P3.2)
                return f.read()
        return r.stdout, {os.path.basename(p)[len(tag) + 1:]: read(p)
                          for p in glob.glob(os.path.join(tmp, tag + "_*.ppm"))}

    def test_pizza_floor_baked_like_all_soft(self):
        tmp = tempfile.mkdtemp(prefix="hm_rtsrc_")
        try:
            out, a = self.dump(tmp, "a", [])
            _, b = self.dump(tmp, "b", ["--soft-surf"])
            big = [k for k in a if k.endswith("_1200x1080.ppm")]
            self.assertEqual(len(big), 2, sorted(a))
            diff = [k for k in big if a[k] != b.get(k)]
            self.assertEqual(diff, [], f"запечені поверхні відрізняються від еталона --soft-surf: {diff}")
            self.assertIn("GS render target read into RAM", out)   # шлях RT справді пройдено (не --soft-surf)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    unittest.main()
