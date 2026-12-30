"""R1.9.6: запис вводу відтворюється в hm_gssim (той самий plat_gs.c, що на PS2) з тими самими покадровими хешами стану.

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_gssim_replay.py" -v

Запис робить hm_headless (--record, як PS2 DEBUG --record), відтворення — hm_gssim --replay. Обидва друкують
`shash f=… h=…` (--hash-every N); tools/shash_diff.py порівнює журнали. Ціль — щоб запис автора з консолі можна було
відтворити на ПК і знайти перший кадр розбіжності. Також перевіряється сам shash_diff на штучних журналах.
"""

import os
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
HEADLESS = os.path.join(ROOT, "build", "pc", "hm_headless")
GSSIM = os.path.join(ROOT, "build", "pc", "hm_gssim")
sys.path.insert(0, os.path.join(ROOT, "tools"))
import shash_diff  # noqa: E402


class TestShashDiff(unittest.TestCase):
    def test_compare_and_rooms(self):
        a = ["[ps2] room frame=0 id=0 name=rmA instances=1 tile_order=0", "[ps2] shash f=0 h=aa",
             "[ps2] shash f=10 h=bb", "[ps2] room frame=15 id=1 name=rmB instances=1 tile_order=0",
             "[ps2] shash f=20 h=cc"]
        b = ["[gssim] кадр 0: кімната rmA tile_order=0", "[gssim] shash f=0 h=aa", "[gssim] shash f=10 h=bb",
             "[gssim] shash f=20 h=cd", "[gssim] shash f=30 h=ee"]
        ha, ra = shash_diff.parse(a)
        hb, rb = shash_diff.parse(b)
        self.assertEqual(shash_diff.compare(ha, hb), (3, 20))
        self.assertEqual(shash_diff.room_at(ra, 20), "rmB")
        self.assertEqual(shash_diff.room_at(rb, 20), "rmA")
        hb[20] = "cc"
        self.assertEqual(shash_diff.compare(ha, hb), (3, None))
        _, rh = shash_diff.parse(["[pc] frame 312: room 3 rmMenu, instances 9"])
        self.assertEqual(rh, [(312, "rmMenu")])


@unittest.skipUnless(shutil.which("make") and os.path.isfile(os.path.join(ROOT, "build", "game", "textures_ps2.bin")),
                     "build/game missing")
class TestGssimReplay(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        r = subprocess.run(["make", "-f", "Makefile.pc", f"-j{os.cpu_count() or 4}", "build/pc/hm_headless",
                            "build/pc/hm_gssim"], cwd=ROOT, capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(r.stdout[-3000:] + r.stderr[-3000:])

    def test_headless_record_replays_in_gssim(self):
        # метро: меню (autoA), хода й удар — запис з розкладкою PS (як на PS2), відтворення з тією самою --layout і --goto
        tmp = tempfile.mkdtemp(prefix="hm_gsrep_")
        try:
            rec = os.path.join(tmp, "m.rec")
            goto = ["--goto", "340:rmTrainstationEntrance", "--layout", "ps"]
            h = subprocess.run([HEADLESS, "900", "--quiet", "--autoA", "20", *goto,
                                "--press", "LY=32767@400-470,LX=-32767@470-520,R2@500-540",
                                "--record", rec, "--hash-every", "10"],
                               cwd=ROOT, capture_output=True, text=True, timeout=300).stdout
            g = subprocess.run([GSSIM, "900", "--quiet", *goto, "--replay", rec, "--hash-every", "10"],
                               cwd=ROOT, capture_output=True, text=True, timeout=600).stdout
            ha, _ = shash_diff.parse(h.splitlines())
            hg, _ = shash_diff.parse(g.splitlines())
            self.assertGreaterEqual(len(ha), 90, h[-500:])
            self.assertEqual(shash_diff.compare(ha, hg), (len(ha), None))
            with open(rec) as f:
                lines = f.read().splitlines()
            self.assertEqual(lines[-1], "E 899")   # ввід записано повністю до останнього кадру (ir_close)
            # без відтворення (лише autoA зі сценарію запису немає) гра інша — запис справді керує hm_gssim
            g0 = subprocess.run([GSSIM, "900", "--quiet", *goto, "--hash-every", "10"],
                                cwd=ROOT, capture_output=True, text=True, timeout=600).stdout
            h0, _ = shash_diff.parse(g0.splitlines())
            self.assertIsNotNone(shash_diff.compare(ha, h0)[1])
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    unittest.main()
