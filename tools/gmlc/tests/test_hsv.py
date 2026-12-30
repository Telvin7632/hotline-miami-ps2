"""make_color_hsv (src/gm/hsv.c) — цілими числами рівно те, що раннер GM 7.0 рахує на x87 (0x49be98): усі 2^24 трійок."""

import os
import platform
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))


@unittest.skipUnless(shutil.which("gcc") and platform.machine() in ("x86_64", "i686"), "потрібні gcc і x87")
class TestHsv(unittest.TestCase):
    def test_every_input_matches_x87(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, "hsv_check")
            r = subprocess.run(["gcc", "-std=gnu99", "-O2", "-Wall", "-mfpmath=387", "-I", os.path.join(ROOT, "src", "gm"), "-o", exe,
                                os.path.join(HERE, "hsv_check.c"), os.path.join(ROOT, "src", "gm", "hsv.c")], capture_output=True, text=True)
            self.assertEqual((r.returncode, r.stderr), (0, ""))
            out = subprocess.run([exe], capture_output=True, text=True, timeout=120).stdout.split()
        self.assertEqual(out, ["bad=0", "gray30=1d1d1d", "wrap=1"])   # V = 30 → 29: V/255 у double трохи менше


if __name__ == "__main__":
    unittest.main()
