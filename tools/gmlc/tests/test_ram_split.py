"""Поділ RAM між купою й тайлами поверхонь (ram_split.c) і стиснені збережені кімнати (blobz.c), R1.9.3.

Запис автора 2026-12-19 (консоль): після п'яти рівнів купу фрагментовано тайлами, game_save у rmHouse5Downstairs не
дістав 1 МБ поспіль, рестарт повернув на попередній рівень; далі без підлоги. Тут: тайли не перекриваються, місткість не
падає за 40 «кімнат», межі купи й тайлів не перетинаються, знімок кімнати відновлюється побайтно.

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_ram_split.py" -v
"""
import os
import re
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
PS2 = os.path.join(ROOT, "src", "platform", "ps2")
GM = os.path.join(ROOT, "src", "gm")


@unittest.skipUnless(shutil.which("gcc"), "gcc missing")
class TestRamSplit(unittest.TestCase):
    def test_split_and_blobs(self):
        with tempfile.TemporaryDirectory(prefix="hm_ram_") as tmp:
            exe = os.path.join(tmp, "ram_split_check")
            cmd = ["gcc", "-std=gnu99", "-O1", "-g", "-Wall", "-I" + PS2, "-I" + GM, "-o", exe,
                   os.path.join(HERE, "ram_split_check.c"), os.path.join(PS2, "ram_split.c"),
                   os.path.join(GM, "blobz.c"), os.path.join(GM, "alloc_log.c"), "-lz"]
            r = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[-3000:])
            run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr[-2000:])
            full = int(re.search(r"ramsplit full=(\d+) bad=0", run.stdout).group(1))
            # 20 МБ − 8 МБ купи − запас 512 КБ, крок 65600 байтів
            self.assertEqual(full, ((12 << 20) - (512 << 10)) // 65600, run.stdout)
            m = re.search(r"blobz ok=1 ratio=(\d+) noise_extra=4", run.stdout)
            self.assertIsNotNone(m, run.stdout)
            self.assertGreaterEqual(int(m.group(1)), 8)

    def test_heap_tiles_do_not_grow_the_heap(self):
        """play25 (2026-12-29): прапорець «не розтягувати» зникав під час оптимізації, і тайли розтягували купу."""
        with tempfile.TemporaryDirectory(prefix="hm_nogrow_") as tmp:
            for opt in ("-O1", "-O3"):   # -O3 — як у збірці PS2
                exe = os.path.join(tmp, "nogrow" + opt)
                cmd = ["gcc", "-std=gnu99", opt, "-g", "-Wall", "-I" + PS2, "-I" + GM, "-Wl,--wrap=malloc", "-o", exe,
                       os.path.join(HERE, "ram_nogrow_check.c"), os.path.join(PS2, "ram_split.c")]
                r = subprocess.run(cmd, capture_output=True, text=True)
                self.assertEqual(r.returncode, 0, r.stderr[-3000:])
                run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
                self.assertEqual(run.returncode, 0, opt + ": " + run.stdout + run.stderr[-2000:])

    def test_dma_tile_released_once(self):
        with tempfile.TemporaryDirectory(prefix="hm_defer_") as tmp:
            exe = os.path.join(tmp, "tile_defer_check")
            cmd = ["gcc", "-std=gnu99", "-O1", "-g", "-Wall", "-Drealloc=tdc_realloc", "-I" + PS2, "-I" + GM, "-o", exe,
                   os.path.join(HERE, "tile_defer_check.c"), os.path.join(PS2, "soft_surf.c"), os.path.join(PS2, "ram_split.c"),
                   os.path.join(PS2, "texstore.c"), os.path.join(GM, "alloc_log.c"), "-lz", "-lm"]
            r = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[-3000:])
            for way in ("0", "1", "2"):   # ss_clear; запис у тайл із черги DMA; 100 тайлів одразу
                run = subprocess.run([exe, way], capture_output=True, text=True, timeout=60)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr[-2000:])


if __name__ == "__main__":
    unittest.main()
