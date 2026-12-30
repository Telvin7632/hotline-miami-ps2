"""Правила × у розкладці PS (D-71; padmap.c: gm_x_rules; updated.py: вікно) — на справжньому коді гри.

Вікно: в exe вікно rmHotelSuite (480, 256) відкриває RT усередині scrXboxPlayerShoot; у розкладці PS взаємодія — ×.
Добивання: в exe його починає A, а удари завдає RT — окреме натискання; objEnemyBash.Create: energie=1+floor(random(4)),
з маскою 2 (Тоні) energie=0, тобто один удар. Запис вводу до версії 4 відтворюється зі старими правилами.
    python3 -I -m unittest discover -s tools/gmlc/tests -v
"""

import glob
import os
import re
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))


@unittest.skipUnless(os.path.isdir(os.path.join(ROOT, "build", "game")), "build/game відсутній (make -f Makefile.pc gen)")
class XRulesTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        r = subprocess.run(["make", "-f", "Makefile.pc", f"-j{os.cpu_count() or 4}", "build/pc/hm_headless"],
                           cwd=ROOT, capture_output=True, text=True)
        assert r.returncode == 0, r.stderr[-2000:]
        pc = os.path.join(ROOT, "build", "pc")
        src = [os.path.relpath(c, ROOT)[:-2] for d in ("build/game", "src/gm") for c in glob.glob(os.path.join(ROOT, d, "*.c"))]
        src += ["src/platform/pc/" + n for n in ("plat_null", "script_input", "input_record", "debug_carry", "debug_objlog")]
        cls.tmp = tempfile.TemporaryDirectory()
        cls.exe = os.path.join(cls.tmp.name, "x_rules_check")
        r = subprocess.run(["gcc", "-std=gnu99", "-O1", "-g", "-Wall", "-DGM_INST_INLINE"]
                           + ["-I" + os.path.join(ROOT, i) for i in ("src/gm", "build/game", "src/platform/pc")]
                           + ["-o", cls.exe, os.path.join(HERE, "x_rules_check.c")]
                           + [os.path.join(pc, s + ".o") for s in src] + ["-lz", "-lm"], capture_output=True, text=True)
        assert r.returncode == 0, r.stderr[-3000:]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_check(self, *args):
        r = subprocess.run([self.exe, *map(str, args)], cwd=ROOT, capture_output=True, text=True, timeout=120)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return {k: int(v) for k, v in re.findall(r"(\w+)=(-?\d+)", r.stdout)}

    def test_hotel_window(self):
        new = self.run_check("window", 1)
        self.assertEqual((new["open"], new["ledge"], new["back"], new["errors"]), (1, 1, 1, 0))   # вікно → карниз → знову гравець
        self.assertEqual(self.run_check("window", 0)["open"], 0)   # запис до версії 4: × вікна не чіпав

    def test_finisher_needs_second_press(self):
        for mask in (2, 0):
            new, old = self.run_check("bash", 1, mask), self.run_check("bash", 0, mask)
            self.assertEqual((new["held"], new["dead"], new["player"], new["errors"]), (1, 1, 1, 0), mask)
            self.assertEqual(new["presses"], old["presses"] + 1, mask)   # те саме утримуване × більше не удар
            if mask == 2:
                self.assertEqual((old["bash_after_2"], new["bash_after_2"], new["presses"]), (0, 1, 2))

    def test_arrow_icon_only_where_button_acts(self):
        # значок × — над стрілками, де діє кнопка; ліфт і люки спрацьовують самі, зброя й ворог — інші кнопки
        button = ["objKeycard", "objBriefcase", "objDumpster", "objWindowV", "objLockedDoor", "objPhone"]
        walk = ["objElevator", "objManhole", "objSecretSewer", "objWeapon", "objEnemy"]
        r = self.run_check("arrow", 1, *button, *walk)
        for o in button + walk:
            self.assertEqual(r["arrow_" + o], 1, o)   # сама стрілка малюється завжди
            self.assertEqual(r[o], int(o in button), o)

    def test_pause_restart_level_song(self):
        # Restart у меню паузи (D-73): порт запам'ятовує пісню на назві глави (0x5b1430) і вмикає її, якщо грає інша (0x8c4ef0)
        r = self.run_check("song", 1)
        self.assertEqual(r["errors"], 0)
        for tag, plays in (("same", 0), ("other", 1), ("stopped", 1)):
            self.assertEqual((r[tag + "_room"], r[tag + "_menu"], r[tag + "_plays"], r[tag + "_static"]), (1, 1, plays, 1), (tag, r))


if __name__ == "__main__":
    unittest.main()
