"""Відсікання спрайтів за прямокутником (plat_cull_rect, PS2 / hm_gssim) не змінює зображення.

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_gssim_cull.py" -v

Кадри hm_gssim зі звичайним відсіканням і з вимкненим (--opt-off 8: plat_cull_rect повертає 0) мають бути побайтно
однакові. Сценарій — меню масок у rmTrainstationEntrance з прокруткою лівим стіком (як у записі автора
r196_author1.rec, кадри 4455–4523, зсув на початок кімнати): scrDrawMaskMenu малює маски після
d3d_set_projection_ortho з objEffector. До виправлення draw.c не скидав кеш прямокутника відсікання після зміни
проєкції, і маски, що мали бути на екрані, зникали (консоль і hm_gssim; на ПК відсікання немає).
"""

import os
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
GSSIM = os.path.join(ROOT, "build", "pc", "hm_gssim")
FRAMES = (425, 431, 437, 443, 449, 455, 461)


@unittest.skipUnless(shutil.which("make") and os.path.isfile(os.path.join(ROOT, "build", "game", "textures_ps2.bin")),
                     "build/game missing")
class TestGssimCull(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        r = subprocess.run(["make", "-f", "Makefile.pc", f"-j{os.cpu_count() or 4}", "build/pc/hm_gssim"],
                           cwd=ROOT, capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(r.stdout[-3000:] + r.stderr[-3000:])

    def shots(self, tmp, tag, extra):
        args = [GSSIM, "--rtz", "--quiet", "--goto", "340:rmTrainstationEntrance",
                "--press", "LY=-20000@379-387,LY=-20000@396-402,LY=20000@428-430,LY=20000@440-447", *extra]
        for f in FRAMES:
            args += ["--shot", f"{f}:{os.path.join(tmp, f'{tag}{f}.ppm')}"]
        r = subprocess.run(args + [str(FRAMES[-1] + 2)], cwd=ROOT, capture_output=True, text=True, timeout=600)
        self.assertEqual(r.returncode, 0, r.stderr[-2000:])
        out = {}
        for f in FRAMES:
            with open(os.path.join(tmp, f"{tag}{f}.ppm"), "rb") as fh:
                out[f] = fh.read()
        return out

    def test_mask_menu_same_with_and_without_cull(self):
        tmp = tempfile.mkdtemp(prefix="hm_cull_")
        try:
            a = self.shots(tmp, "c", [])
            b = self.shots(tmp, "n", ["--opt-off", "8"])
            diff = [f for f in FRAMES if a[f] != b[f]]
            self.assertEqual(diff, [], f"кадри з відсіканням і без відрізняються: {diff}")
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    unittest.main()
