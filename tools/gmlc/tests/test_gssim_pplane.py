"""Площина альфи P рендер-цілі лише в потрібній області (plat_gs.c: p_batch_prep, d_grow, p_rebuild_rect, cb_draw).

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_gssim_pplane.py" -v

Коміт 91c3255 пропускає прохід P там, де джерело має лише альфу 0 / 1, і відновлює P (p_rebuild_rect), коли пізніше
туди лягає згладжене джерело. Жоден сценарій гри відновлення не виконує, тож перевірка — обв'язкою pplane_check.c на
справжніх текстурах гри: 400 послідовностей малювань, кадр мусить збігатися побайтно з колишнім шляхом.
"""
import glob
import os
import re
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
OBJ = os.path.join(ROOT, "build", "pc")


@unittest.skipUnless(shutil.which("make") and os.path.isfile(os.path.join(ROOT, "build", "game", "textures_ps2.bin")),
                     "build/game missing")
class TestPPlane(unittest.TestCase):
    def test_tracked_region_equals_full_plane(self):
        r = subprocess.run(["make", "-f", "Makefile.pc", f"-j{os.cpu_count() or 4}", "build/pc/hm_gssim"],
                           cwd=ROOT, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout[-2000:] + r.stderr[-2000:])
        objs = [o for d in ("build/game", "src/gm", "src/platform/gssim", "src/platform/ps2")
                for o in glob.glob(os.path.join(OBJ, d, "*.o"))]
        objs += [os.path.join(OBJ, "src/platform/pc", n) for n in ("script_input.o", "input_record.o", "debug_carry.o", "debug_objlog.o")]
        # лише об'єкти наявних файлів: у build/pc лишаються .o видалених джерел
        objs = [o for o in objs if os.path.basename(o) != "main_gssim.o" and
                os.path.isfile(os.path.join(ROOT, os.path.relpath(o, OBJ)[:-2] + ".c"))]
        with tempfile.TemporaryDirectory(prefix="hm_pplane_") as tmp:
            exe = os.path.join(tmp, "pplane_check")
            inc = ["-I" + os.path.join(ROOT, d) for d in ("src/gm", "build/game", "src/platform/gssim/include", "src/platform/gssim",
                                                          "src/platform/ps2", "src/platform/pc")]
            r = subprocess.run(["gcc", "-std=gnu99", "-O1", "-g", "-Wall", "-DGM_INST_INLINE", *inc, "-o", exe,
                                os.path.join(HERE, "pplane_check.c"), *objs, "-lz", "-lm"], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[-3000:])
            run = subprocess.run([exe, "400"], cwd=ROOT, capture_output=True, text=True, timeout=600)
        m = re.search(r"pplane n=400 bad=(\d+) skips=(\d+) rebuilds=(\d+) cb_draws=(\d+) gs_errors=(\d+)", run.stdout)
        self.assertIsNotNone(m, run.stdout[-2000:] + run.stderr[-2000:])
        bad, skips, rebuilds, cb, err = map(int, m.groups())
        self.assertEqual((bad, err), (0, 0), run.stdout[-2000:])
        self.assertGreater(min(skips, rebuilds, cb), 100)   # перевірені шляхи справді виконувались
        self.assertEqual(run.returncode, 0)


if __name__ == "__main__":
    unittest.main()
