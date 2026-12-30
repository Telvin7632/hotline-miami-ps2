"""Знімок програмної поверхні (src/platform/ps2/soft_surf.c: ss_snap_create, стискач pxlz, ss_snap_expand; D-65,
R1.9.4) — хостова перевірка синтетичною поверхнею (soft_snap_check.c): кожен піксель розгорнутого знімка = оригінал
після колірного ключа, з новими шляхами (знімок без копії, якщо ключ нічого не змінює; стискач без кандидата за
хешем після довгого збігу) і з колишніми (--opt-off), з ключем і без. Збірка gcc з ASan/UBSan, якщо є.

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_soft_snap.py" -v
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
class TestSoftSnap(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.mkdtemp(prefix="hm_snap_")
        exe = os.path.join(cls.tmp, "soft_snap_check")
        gm = os.path.join(ROOT, "src", "gm")   # alloc_log.c — спільний журнал відмов (R1.9.3)
        src = [os.path.join(HERE, "soft_snap_check.c"), os.path.join(PS2, "soft_surf.c"), os.path.join(PS2, "ram_split.c"), os.path.join(PS2, "texstore.c"),
               os.path.join(gm, "alloc_log.c")]
        base = ["gcc", "-std=gnu99", "-O1", "-g", "-I" + PS2, "-I" + gm, "-o", exe] + src + ["-lz", "-lm"]
        san = ["-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-fno-sanitize-recover=undefined"]
        r = subprocess.run(base[:1] + san + base[1:], capture_output=True, text=True)
        if r.returncode != 0:   # без бібліотек санітайзерів — звичайна збірка
            r = subprocess.run(base, capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(r.stdout[-3000:] + r.stderr[-3000:])
        cls.run_ = subprocess.run([exe], capture_output=True, text=True, timeout=300)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def test_snapshot_equals_keyed_source(self):
        out = self.run_.stdout
        rows = re.findall(r"snap opt=(\d+) key=(\d) bad=(\d+) hit_tiles=(\d+) bytes=(\d+)", out)
        self.assertEqual(len(rows), 4, out + self.run_.stderr[-2000:])
        self.assertEqual(self.run_.returncode, 0, out + self.run_.stderr[-2000:])
        self.assertTrue(all(bad == "0" for _, _, bad, _, _ in rows), out)
        self.assertTrue(all(int(h) >= 3 for _, _, _, h, _ in rows), out)   # гілка «ключ змінює пікселі» є
        self.assertNotIn("runtime error", self.run_.stderr)


if __name__ == "__main__":
    unittest.main()
