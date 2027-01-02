"""Уся гра від меню до титрів, фіналу Байкера й назад у меню (--story, src/platform/pc/debug_carry.c), розкладка ps, як на консолі.

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_story.py" -v

Ворогів прибрано, гравець стає у вихід, біля машини чи на місце сцени; що далі — вирішує лише гра. Потрібні build/extracted і build/game.
"""

import os
import re
import shutil
import subprocess
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

import all_rooms  # noqa: E402

# рівні за порядком глав; між ними — дім, крамниці, екрани очок
LEVELS = """rmTutorial rmDream1 rmTrainstationEntrance rmTrainstationDownstairs rmAlley rmApartment1Entrance rmApartment1Upstairs rmApartment2Entrance
rmApartment2Upstairs rmHouse1Downstairs rmHouse1Upstairs rmDream2 rmHouse5Downstairs rmHouse5Upstairs rmHouse2Downstairs rmHouse2Upstairs rmHotelEntrance
rmHotelSuite rmBuildingFloor1 rmBuildingFloor2 rmBuildingFloor3 rmBuildingFloor4 rmPhoneHomEntrance rmPhoneHomUpstairs rmDream3 rmHouse3Downstairs
rmHouse3Basement rmHouse3Upstairs rmSwatDownstairs rmSwatUpstairs rmHouse4Middle rmHouse4Left rmHouse4Right rmHouse4Upstairs rmOfficeEntrance rmOfficeFloor2
rmOfficeFloor3 rmHospitalCutscene rmHospitalTopFloor rmHospitalEntrance rmHospitalTransition rmPoliceHQFloor1 rmPoliceHQFloor2 rmPoliceHQFloor3
rmBossClubFloor1 rmBossClubFloor2 rmBossClubFloor3 rmMansionEntrance rmMansionMainHall rmMansionBalcony rmCredits rmRewind rmMCBar rmNoodleShop
rmArcadeDownstairs rmArcadeUpstairs rmPhoneHomEntranceBiker rmPhoneHomUpstairsBiker rmJanitors rmBikeEnding rmUnlock""".split()
HOME = [f"rmSequence{k}" for k in (*range(1, 13), "12b", "12c", 13, 14)] + [f"rmMCSequence{k}" for k in (2, 3, 4)]
SHOPS = [f"rm{n}{k}" for k in (1, 2, 3) for n in ("Store", "PizzaHut", "VideoStore", "Bar")]


@unittest.skipUnless(shutil.which("gcc") and shutil.which("make") and os.path.isfile(os.path.join(ROOT, "build", "game", "gm_data.c")),
                     "gcc/make or build/game missing")
class TestStory(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        r = subprocess.run(["make", "-f", "Makefile.pc", "-j4", "build/pc/hm_headless"], cwd=ROOT, capture_output=True, text=True)
        if r.returncode:
            raise RuntimeError(r.stdout[-3000:] + r.stderr[-3000:])

    def play(self, frames, *args):
        """→ (кімнати за порядком першої появи, помилки рантайму)"""
        p = subprocess.run([all_rooms.EXE, str(frames), "--quiet", "--layout", "ps", "--autoA", "20", "--story", *args], cwd=ROOT,
                           capture_output=True, text=True, timeout=600)
        self.assertEqual(p.returncode, 0, p.stderr[-500:])
        self.assertNotIn("story: stuck", p.stdout)
        # гравця посаджено на мотоцикл раніше, ніж прибиральник договорив: у грі так не буває
        err = [e for e in re.findall(r"ERROR \(frame \d+, (.*)", p.stderr) if not e.startswith("room rmJanitors, objJanitorNotice ")]
        return re.findall(r"\[pc\] frame \d+: room \d+ (\w+)", p.stdout), err

    def test_from_the_menu_to_the_credits(self):
        rooms, err = self.play(58000)
        self.assertEqual(err, [])
        once = list(dict.fromkeys(rooms))
        self.assertEqual([r for r in once if r in LEVELS], LEVELS)
        self.assertEqual([r for r in once if r in HOME], HOME)
        self.assertEqual([r for r in once if r in SHOPS], SHOPS)
        self.assertIn("rmMenu", rooms[rooms.index("rmUnlock"):])

    def test_the_janitors(self):
        """розмова в сховку, обидва прибиральники, драбина, мотоцикл, фінал"""
        for ending in (0, 1):
            with self.subTest(ending=ending):
                start = 1550 if ending else 1100   # друга розмова довша
                hit = ",".join(f"RB@{f}-{f + 4}" for f in range(start, start + 90, 30))
                rooms, err = self.play(4000, "--goto", "340:rmHideout", "--gset", f"ending={ending}", "--press",
                                       f"RY=32767@1000-1900,RX=-12000@1000-1900,{hit}")
                self.assertEqual(err, [])
                at = rooms.index("rmHideout")
                self.assertEqual(rooms[at:at + 4], ["rmHideout", "rmJanitors", "rmBikeEnding", "rmUnlock"])


if __name__ == "__main__":
    unittest.main()
