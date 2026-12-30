"""Рушій проти еталона tools/gmlc/refgm.py (R3, R5): оригінальний GML, виконаний за правилами раннера GM 7.0 незалежно від
транспілятора й src/gm, дає той самий стан на кожному кадрі.

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_refgm.py" -v

Тут — короткі сцени (≈ 1 хв; бої з босами — теж); усі кімнати — tools/gmlc/refcmp.py. Перелік механік — docs/DEVIATIONS.md, розділ 4: які фрагменти коду
сцени справді виконали, перевіряє test_mechanics_were_played.
"""

import os
import sys
import unittest
from concurrent.futures import ProcessPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
SCN = os.path.join(ROOT, "tools", "scenarios")
# фрагменти GML, без яких сцена не перевіряє механіку: ходьба, двері (гравець 44, ворог 6), кулі (стіна 9, двері 31), зброя, смерть
MECHANICS = ("script scrXboxPlayerMove", "script scrXboxPlayerLook", "objDoorH Collision 44", "objDoorV Collision 44",
             "objDoorV Collision 6", "objBullet Collision 9", "objBullet Collision 31", "objEBullet Collision 9",
             "script scrPlayerShoot", "script scrEnemyShoot", "script scrPlayerPickUp", "script scrKillShield",
             "script scrPlayerDieMelee")
# бої з босами: удари трофеєм, добивання охоронця, ножі в боса, телефон, постріл у старого; байкер; бомж
BOSSES = ("objPanther Step 0", "objPKillBodyguard Step 0", "objBodyguardCrawl Step 0", "objBoss4 Collision 63", "script scrXboxBossPhone",
          "script scrXboxBossgun", "objOldman Collision 8", "objCleaver Step 0", "objBoss2Pry Step 0", "objBoss2Crawl Step 0",
          "objPClubBoss2 Step 0", "script scrXboxDumpster", "objHoboKnockedOut Step 0")


@unittest.skipUnless(os.path.isdir(os.path.join(ROOT, "build", "game")) and os.path.isdir(os.path.join(ROOT, "build", "extracted")),
                     "немає build/game чи build/extracted")
class TestReference(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from gmlc import refcmp
        cls.rc = refcmp
        cls.exe = refcmp.build()

    def scenario(self, name, frames, every=0, room=None):
        with open(os.path.join(SCN, name)) as f:
            spec = f.read()
        return self.rc.scenario(frames, spec, every, (340, self.rc.Engine().res[room][1]) if room else None)

    def same(self, rows, gset=None):
        bad, k, d = self.rc.compare(self.exe, rows, gset or self.rc.GLOBALS)
        self.assertEqual(bad, [], f"кадр {k}")
        self.assertEqual(k, len(rows))
        self.assertEqual(d.e.errors, [])
        return d

    def test_tutorial(self):
        d = self.same(self.scenario("tutorial_combat.txt", 2400, every=20))
        self.assertGreater(d.values, 6000000)

    def test_metro_kill_and_throw(self):
        self.same(self.scenario("metro_kill.txt", 1500, room="rmTrainstationEntrance"))

    def test_metro_death_and_restart(self):   # game_save / game_load
        self.same(self.scenario("metro_death.txt", 1500, room="rmTrainstationEntrance"))

    def test_mechanics_were_played(self):
        """бот у чотирьох кімнатах: стан той самий, і механіки з плану (5.4) справді виконувались"""
        ids = self.rc.Engine().res
        rooms = ("rmTrainstationEntrance", "rmPoliceHQFloor3", "rmHotelSuite", "rmOfficeFloor2")
        jobs = [(self.exe, ids[n][1], n, 1, 3000, None, True) for n in rooms]
        played = set()
        with ProcessPoolExecutor(4) as ex:
            for room, name, bot, bad, k, values, errors, unset, lines, total in ex.map(self.rc.job, jobs):
                self.assertEqual(bad, [], f"{name}, кадр {k}")
                played |= {n for n, _ in lines}
        self.assertEqual([m for m in MECHANICS if m not in played], [])

    def test_boss_fights(self):
        """бот з відмотуванням перемагає в маєтку, байкера й бомжа: рушій програє ті самі бої кадр у кадр"""
        ids = self.rc.Engine().res
        fights = (("rmMansionMainHall", 2, 4000, 20), ("rmPhoneHomUpstairs", 7, 3300, 40), ("rmAlley", 1, 1200, 20))
        jobs = [(self.exe, ids[n][1], n, bot, frames, None, True, rewind) for n, bot, frames, rewind in fights]
        played = set()
        with ProcessPoolExecutor(3) as ex:
            for room, name, bot, bad, k, values, errors, unset, lines, total in ex.map(self.rc.job, jobs):
                self.assertEqual(bad, [], f"{name}, кадр {k}")
                played |= {n for n, _ in lines}
        self.assertEqual([m for m in BOSSES if m not in played], [])

    def test_broken_reference_is_noticed(self):
        """звірка не порожня: одна змінена деталь правил — і стан розходиться"""
        rows = self.scenario("metro_kill.txt", 900, room="rmTrainstationEntrance")

        def order(e):   # Step об'єктів у зворотному порядку
            e.having[3, 0].reverse()

        def mask(e):    # маска гравця на піксель ширша
            e.sprites[e.res["sprMask"][1]]["bbox_right"] += 1
        for f in (order, mask):
            bad, k, _ = self.rc.compare(self.exe, rows, mutate=f)
            self.assertNotEqual(bad, [], f.__name__)
            self.assertGreater(k, 300, f.__name__)


if __name__ == "__main__":
    unittest.main()
