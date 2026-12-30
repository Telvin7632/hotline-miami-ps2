"""R1.8.8: приймання першої кімнати (rmTrainstationEntrance) — механіки з транспільованого коду гри.

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_first_room.py" -v

Сценарії — tools/scenarios/metro_kill.txt і metro_death.txt (розкладка exe; для PS2 — metro_kill_ps.txt, там та сама
послідовність подій). Журнал hm_headless --obj-log (створення / знищення інстансів) і --trace. Що перевіряється:
* двері objDoorH від дотику гравця: image_angle += swingspeed, swingspeed = 7 (Collision objPlayer) і −0.25 щокадру
  (objDoorH.gml, Step);
* двері збивають ворога (objKnockedOut, ворог упускає зброю — objWeaponThrow → objWeapon), × — добивання
  (objEnemyBash), тіло (objDeadBody); L-тригер — підібрати (спрайт гравця sprPWalkBat), ще раз — кинути;
* ворог, якого не добили, підводиться (objEnemy → objEnemyMelee), підбирає зброю й убиває гравця (objPlayerDead);
  × після смерті — рестарт (game_load у objEffector): гравець на старті з тим самим id, ворог біля дверей відновлений.
Куль і вікон у цій кімнаті немає за даними гри: вікон серед інстансів немає, обидва вороги при тривозі стають
objEnemyMelee* (гілка room=rmTrainstationEntrance у їхньому GML), гравець починає без зброї.
"""

import json
import os
import re
import shutil
import subprocess
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
EXE = os.path.join(ROOT, "build", "pc", "hm_headless")
SCN = os.path.join(ROOT, "tools", "scenarios")
LOG = "objPlayer,objEnemy,objKnockedOut,objDeadBody,objWeapon,objWeaponThrow,objPlayerDead"


def run(frames, scenario, *extra):
    with open(os.path.join(SCN, scenario)) as f:
        press = f.read().strip()
    r = subprocess.run([EXE, str(frames), "--quiet", "--goto", "340:rmTrainstationEntrance", "--press", press] +
                       list(extra), cwd=ROOT, capture_output=True, text=True, timeout=120)
    return r.stdout


def events(out):
    return [(int(f), s + o, int(i), int(x), int(y))
            for f, s, o, i, x, y in re.findall(r"\[obj\] f=(\d+) ([+-])(\w+) id=(\d+) x=(-?\d+) y=(-?\d+)", out)]


@unittest.skipUnless(shutil.which("make") and os.path.isfile(os.path.join(ROOT, "build", "game", "gm_data.c")),
                     "build/game missing")
class TestFirstRoom(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        r = subprocess.run(["make", "-f", "Makefile.pc", f"-j{os.cpu_count() or 4}", "build/pc/hm_headless"], cwd=ROOT,
                           capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(r.stdout[-3000:] + r.stderr[-3000:])

    def test_kill_pickup_throw(self):
        out = run(900, "metro_kill.txt", "--obj-log", LOG)
        self.assertIn("runtime errors 0", out)
        seq = [e[1] for e in events(out)]
        self.assertEqual(seq, ["+objKnockedOut", "+objWeaponThrow", "-objEnemyIdleSmoke",   # двері збили ворога
                               "+objEnemyBash", "-objKnockedOut", "-objPlayerMouse",        # × — добивання
                               "+objWeapon", "-objWeaponThrow",                             # зброя впала
                               "+objDeadBody", "+objPlayerMouse", "-objEnemyBash",          # тіло
                               "-objWeapon",                                                # L — підібрати
                               "+objWeaponThrow", "+objWeapon", "-objWeaponThrow"])         # L — кинути, впала
        pick = [e[0] for e in events(out) if e[1] == "-objWeapon"][0]
        tr = run(pick + 20, "metro_kill.txt", "--trace", "objPlayer", "--trace-frames", f"{pick + 19}-{pick + 19}")
        spr = int(re.search(r"\[trace\] f=\d+ objPlayer .* spr=(\d+)", tr).group(1))
        with open(os.path.join(ROOT, "build", "extracted", "ids.json")) as f:
            self.assertEqual(json.load(f)["sprites"][spr], "sprPWalkBat")

    def test_door_swing_follows_gml(self):
        out = run(520, "metro_kill.txt", "--trace", "objDoorH", "--trace-all", "--trace-frames", "400-519")
        ang = [(int(f), int(a)) for f, a in re.findall(r"\[trace\] f=(\d+) objDoorH .* id=101652 ang=(-?\d+)", out)]
        moving = [a for _, a in ang if a != 0]
        self.assertGreater(len(moving), 10, ang[:5])
        expect, a, s = [], 0.0, 7.0          # Collision objPlayer: swingspeed=7; Step: image_angle+=s, s-=0.25
        for _ in range(10):
            a += s
            s -= 0.25
            expect.append(int(a * 10))
        self.assertEqual(moving[:10], expect)

    def test_ps_layout_conversation_needs_new_press(self):
        # Запис автора 2026-11-20 (розкладка PS, до кадру 4200): у rmAlley × кладе валізу в смітник (взаємодія —
        # тригери), objHobo створює objPhoneConversation (одна репліка). Утримуваний × не має гортати нову
        # розмову (в exe відкриває тригер, гортає A — різні кнопки; padmap.c): розмова триває, «STAGE CLEAR»
        # (objCheckpoint — ворогів у провулку немає) з'являється лише після неї.
        r = subprocess.run([EXE, "4200", "--quiet", "--layout", "ps", "--goto", "900:rmTrainstationEntrance",
                            "--replay", os.path.join(SCN, "alley_hobo.rec"),
                            "--obj-log", "objPhoneConversation,objCheckpoint,objHobo"],
                           cwd=ROOT, capture_output=True, text=True, timeout=120)
        self.assertIn("runtime errors 0", r.stdout)
        ev = events(r.stdout)
        hobo = [e[0] for e in ev if e[1] == "+objHobo"]
        self.assertEqual(len(hobo), 1, ev)
        alley = [e[1] for e in ev if e[0] >= hobo[0]]                  # туторіал раніше має свої розмови
        self.assertEqual(alley.count("+objPhoneConversation"), 1, alley)
        self.assertNotIn("-objPhoneConversation", alley)              # до кадру 4200 × не натискали вдруге
        self.assertNotIn("+objCheckpoint", alley)

    def test_death_and_restart(self):
        out = run(900, "metro_death.txt", "--obj-log", LOG)
        self.assertIn("runtime errors 0", out)
        ev = events(out)
        seq = [e[1] for e in ev]
        k = seq.index("+objPlayerDead")
        self.assertIn("+objEnemyMelee", seq[:k])                 # ворог підвівся й напав
        self.assertEqual(seq[k + 1], "-objPlayerMouse")
        restart = [e for e in ev[k + 2:] if e[1] == "-objEnemyIdleSmoke"]
        self.assertEqual([e[2] for e in restart], [101659])     # після рестарту — той самий ворог (id з кімнати)
        tr = run(900, "metro_death.txt", "--trace", "objPlayer", "--trace-frames", f"{ev[k][0] + 1}-899")
        rows = [(int(f), float(x), float(y), int(i)) for f, x, y, i in
                re.findall(r"\[trace\] f=(\d+) objPlayer x=([\d.]+) y=([\d.]+) .* id=(\d+)", tr)]
        start = [r for r in rows if (r[1], r[2]) == (320.0, 472.0)]
        self.assertTrue(start, rows[:3])                          # гравець знову на старті (objPlayerMouse 320, 472)
        self.assertEqual(start[0][3], 101661)                     # той самий інстанс із кімнати
