"""Пул розпакованих текстур (src/platform/ps2/texstore.c, R1.9.6) — хостова перевірка texstore_check.c.

Консоль, Overdose після рестартів: тайлсет background0 (1.3 МБ) не розпаковувався з фрагментованої купи — графіка
рівня зникала. Тепер текстури живуть в окремому пулі розміром із бюджет. Тут: синтетичні текстури, 4000 кадрів
з закріпленням і фрагментацією купи — пікселі правильні, пул цілий, велика текстура завжди в пулі, у купу — лише
більша за пул, tex_evict_unpinned пул не чіпає. Збірка gcc з ASan/UBSan, якщо є.

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_texstore.py" -v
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


@unittest.skipUnless(shutil.which("gcc"), "gcc missing")
class TestTexPool(unittest.TestCase):
    def test_pool(self):
        tmp = tempfile.mkdtemp(prefix="hm_tex_")
        try:
            exe = os.path.join(tmp, "texstore_check")
            gm = os.path.join(ROOT, "src", "gm")   # alloc_log.c — спільний журнал відмов (R1.9.3)
            base = ["gcc", "-std=gnu99", "-O1", "-g", "-DTEX_TEST_ALLOC", "-I" + PS2, "-I" + gm, "-o", exe,
                    os.path.join(HERE, "texstore_check.c"), os.path.join(PS2, "texstore.c"),
                    os.path.join(gm, "alloc_log.c"), "-lz"]
            san = ["-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-fno-sanitize-recover=undefined"]
            r = subprocess.run(base[:1] + san + base[1:], capture_output=True, text=True)
            if r.returncode != 0:
                r = subprocess.run(base, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout[-3000:] + r.stderr[-3000:])
            run = subprocess.run([exe], capture_output=True, text=True, timeout=300)
            rows = re.findall(r"texpool heavy=(\d) frames=\d+ fails=(\d+) heap=(\d+) bad=(\d+) big_in_pool=(\d)",
                              run.stdout)
            self.assertEqual(len(rows), 2, run.stdout + run.stderr[-2000:])
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr[-2000:])
            for heavy, fails, heap, bad, big_in_pool in rows:
                self.assertEqual(fails, "0")       # жодного невдалого розпакування
                self.assertEqual(bad, "0")         # пікселі, цілісність пулу, tex_evict_unpinned
            self.assertEqual(rows[0][4], "1")      # помірне: велика текстура завжди в пулі
            self.assertGreaterEqual(int(rows[0][2]), 1)  # більший за пул — у купі
            self.assertGreater(int(rows[1][2]), 1)  # важке: запасний шлях через купу справді задіяно
            # купа відмовляє: чесний 0, пул і закріплені цілі, повтор вдається (аудит 2026-12-16, P1.1)
            oom = re.search(r"texoom ok=(\d) fails=(\d+) pinned_ok=(\d) pool_ok=(\d) retry_ok=(\d) afails=(\d+)", run.stdout)
            self.assertIsNotNone(oom, run.stdout)
            self.assertEqual(oom.groups(), ("0", "1", "1", "1", "1", "1"), run.stdout)   # afails: спільний журнал (R1.9.3)
            # пул поділено закріпленим, купа відмовляє: tex_oom_hook завершує DMA — велика текстура розпаковується (R1.9.3)
            self.assertIn("texsplit without=0 with=1 hooks=1 pool_ok=1", run.stdout)
            # CT24 (R1.9.6): непрозора велика — 3 байти на піксель, ті самі текселі; з альфою < 255 — CT32; вимикач
            self.assertIn("texct24 opaque=1 fallback=1 off=1 ram=1", run.stdout)
            self.assertNotIn("runtime error", run.stderr)
            self.assertIn("[mem] alloc fail #1: texture decode", run.stderr)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    unittest.main()
