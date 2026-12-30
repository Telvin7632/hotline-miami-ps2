"""Рівень EXPOSED у виборі рівнів (D-95): vfs.c: gm_exposed — file_exists("\\exposed.lvl") = 1; у грі він 22-й пункт після SHOWDOWN."""
import os
import re
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(os.path.dirname(HERE))
ROOT = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)
EX = os.path.join(ROOT, "build", "extracted")
EXE = os.path.join(ROOT, "build", "pc", "hm_headless")


def save_text(levels):
    """saves.dat (scrSaveUnlocked): маски, рівні, зброя, літери, рахунок, 20 оцінок, 20 рекордів, puzzledone"""
    return "\r\n".join(["1" * 26, levels, "1" * 16, "0" * 16, "0"] + ["0"] * 40 + ["0"])


@unittest.skipUnless(os.path.isdir(EX), "немає build/extracted")
class TestData(unittest.TestCase):
    def test_game_condition(self):
        with open(os.path.join(EX, "objects", "objLevelSelect.gml"), encoding="utf-8") as f:
            s = f.read()
        self.assertIn('if global.levels[15]=1 {if file_exists(working_directory+"\\exposed.lvl") levels=21 else levels=20} else levels=15', s)
        self.assertIn('title[21]="EXPOSED"', s)


@unittest.skipUnless(os.path.isfile(EXE), "немає build/pc/hm_headless (make -f Makefile.pc)")
class TestLevelSelect(unittest.TestCase):
    def rooms(self, levels, press, *extra, layout="ps"):
        with tempfile.TemporaryDirectory() as t:
            p = os.path.join(t, "s.dat")
            with open(p, "w", newline="") as f:
                f.write(save_text(levels))
            # через головне меню, як гравець (вниз — LEVEL SELECT): стрибок --goto лишає без combo, drawscore тощо
            press = press and "LY=-32767@400-403,A@500-503," + press
            out = subprocess.run([EXE, "1300", "--quiet", "--layout", layout, "--save", p, "--press", press, *extra],
                                 cwd=ROOT, capture_output=True, text=True, timeout=60).stdout
        self.assertIn("runtime errors 0", out)
        names = re.findall(r"frame \d+: room \d+ (\w+)", out)
        return names[names.index("rmLevelSelect") + 1:]

    def test_last_entry_is_exposed(self):
        # усі рівні відкрито — вибір стоїть на THE METRO, «ліворуч» — останній пункт
        for layout, a in (("ps", ",A@760-763"), ("exe", "")):   # порт і для бонусних спершу показує подробиці (0x603a30), exe починає одразу
            self.assertEqual(self.rooms("1" * 20, "LX=-32767@640-645,A@700-703" + a, layout=layout), ["rmChapter", "rmEurogamer"], layout)
        self.assertEqual(self.rooms("1" * 20, "LX=-32767@640-645,LX=-32767@660-665,A@700-703,A@760-763"), ["rmChapter", "rmHighballer"])
        self.assertEqual(self.rooms("1" * 20, "LX=-32767@640-645,A@700-703"), [])

    def test_hospital_with_intro_starts_with_the_title(self):
        """0x603a30: select=12 — rmHospitalTitle і зі вступом (праворуч у подробицях — перемкнути вступ)"""
        right = "".join(f",LX=32767@{640 + 20 * k}-{645 + 20 * k}" for k in range(12))[1:]
        go = right + ",A@900-903,LX=32767@930-935,A@960-963"
        self.assertEqual(self.rooms("1" * 20, go)[:1], ["rmHospitalTitle"])
        self.assertEqual(self.rooms("1" * 20, go, layout="exe")[:1], ["rmHospitalCutscene"])

    def test_locked_before_showdown(self):
        # SHOWDOWN не пройдено: вибір — на 14-му (VENGEANCE), «праворуч» — 15-й (LOCKED), ще раз — перший, без бонусних
        self.assertEqual(self.rooms("1" * 15 + "0" * 5, "LX=32767@640-645,LX=32767@660-665,A@700-703,A@760-763"),
                         ["rmChapter", "rmTrainstationEntrance"])

    def test_bonus_levels_have_a_score(self):
        """0x805aa0, 0x814240, 0x81c0a0: після HIGHBALL і EXPOSED — екран очок і меню; оцінка й рекорд — двома парами рядків у кінці saves.dat"""
        a = ",".join(f"A@{k}-{k + 3}" for k in range(1300, 1420, 40))
        left = "LX=-32767@640-645"
        with tempfile.TemporaryDirectory() as t:
            p = os.path.join(t, "s.dat")
            with open(p, "w", newline="") as f:
                f.write(save_text("1" * 20))                 # збереження попередніх збірок: зайвих рядків немає
            got = []
            for go in (left + ",LX=-32767@660-665", left):   # HIGHBALL, потім EXPOSED з тим самим збереженням
                out = subprocess.run([EXE, "1425", "--quiet", "--layout", "ps", "--save", p, "--press",
                                      f"LY=-32767@400-403,A@500-503,{go},A@700-703,A@760-763,{a}", "--goto", "1150:rmScore"],
                                     cwd=ROOT, capture_output=True, text=True, timeout=60).stdout
                self.assertIn("runtime errors 0", out)
                self.assertEqual(re.findall(r"frame \d+: room \d+ (\w+)", out)[-3:], ["rmScore", "rmScoreDetails", "rmMenu"])
                with open(p) as f:
                    got.append([int(float(x)) for x in f.read().split("\n")])
        for g in got:
            self.assertEqual(len(g), 5 + 40 + 1 + 4)
        self.assertEqual([bool(x) for x in got[0][-4:]], [True, True, False, False])
        self.assertEqual(got[1][-4:-2], got[0][-4:-2])       # прочитано й збережено знову
        self.assertEqual([bool(x) for x in got[1][-4:]], [True] * 4)

    def test_old_recording_has_no_exposed(self):
        with tempfile.TemporaryDirectory() as t:
            rec = os.path.join(t, "a.rec")
            self.rooms("1" * 20, "LX=-32767@640-645,A@700-703,A@760-763", "--record", rec)
            with open(rec) as f:
                text = f.read()
            for ver, want in ((13, "rmEurogamer"), (12, "rmHighballer")):
                with open(rec, "w") as f:
                    f.write(text.replace("HMREC 22", f"HMREC {ver}", 1))
                self.assertEqual(self.rooms("1" * 20, "", "--replay", rec), ["rmChapter", want], ver)


if __name__ == "__main__":
    unittest.main()
