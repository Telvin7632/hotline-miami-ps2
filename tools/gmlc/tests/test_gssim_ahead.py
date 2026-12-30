"""Конвеєр кадрів (D-92, plat_gs.c: pace_next): показані кадри й стан гри — ті самі, що й без нього.

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_gssim_ahead.py" -v

Бій у метро (tools/scenarios/alley_hobo.rec) зі штампами крові в програмні поверхні: EE пише в тайли, поки DMA ще може читати
попередній кадр. hm_gssim: без конвеєра, з ним (--ahead 2), із найпізнішим DMA (--late) і з переходами між режимами (--ahead 3). Усі сцени — tools/perf/aheadcmp.py.
"""

import os
import shutil
import subprocess
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
sys.path.insert(0, os.path.join(ROOT, "tools", "perf"))
import aheadcmp  # noqa: E402


@unittest.skipUnless(shutil.which("make") and os.path.isfile(os.path.join(ROOT, "build", "game", "textures_ps2.bin")),
                     "build/game missing")
class TestAhead(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        r = subprocess.run(["make", "-f", "Makefile.pc", f"-j{os.cpu_count() or 4}", "build/pc/hm_gssim"], cwd=ROOT,
                           capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(r.stdout[-3000:] + r.stderr[-3000:])

    def test_fight_frames_are_the_same(self):
        args = aheadcmp.scenes()["alley"]
        with aheadcmp.ThreadPoolExecutor(4) as ex:
            base, *rest = ex.map(aheadcmp.run, [args + m for m in aheadcmp.MODES.values()])
        self.assertGreater(len(base[0]), 150)
        self.assertEqual((base[2], base[3]), (0, 0))
        self.assertGreater(len(set(base[0])), 100)   # картинка справді змінюється
        for r in rest:
            self.assertGreaterEqual(len(r[0]), len(base[0]) - 1)   # останній кадр із конвеєром ще не показано
            self.assertEqual(r[0], base[0][:len(r[0])])
            self.assertEqual(r[1:4], base[1:4])


if __name__ == "__main__":
    unittest.main()
