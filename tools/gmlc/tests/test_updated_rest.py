"""Решта змін логіки Updated (R6.x, D-73): tools/gmlc/updated_rest.py, src/gm/updrest.c — у справжньому коді гри.

Кожна сцена (updrest_check.c) іде двічі: з правилами Updated і з кодом exe (запис вводу до версії 15). Очікування для Updated — з коду порту
(docs/UPDATED_PORT.md, «Решта змін логіки»), для exe — з GML.
"""

import glob
import os
import re
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
EX = os.path.join(ROOT, "build", "extracted")


@unittest.skipUnless(os.path.isdir(EX), "немає build/extracted")
class TestAnchors(unittest.TestCase):
    def test_new_variables_only_from_the_list(self):
        """Кожна hm_-змінна накладки є у VARS: інакше вона дістала б номер у першому проході й зсунула хеші старих записів."""
        with open(os.path.join(ROOT, "tools", "gmlc", "updated_rest.py"), encoding="utf-8") as f:
            src = f.read()
        from gmlc import updated_rest
        calls = set(re.findall(r"\b(hm_\w+)\(", src))
        self.assertEqual(set(re.findall(r"\bhm_\w+\b", src)) - calls - {"hm_"}, set(updated_rest.VARS))
        with open(os.path.join(ROOT, "build", "game", "strings.c"), encoding="utf-8") as f:
            names = f.read()
        for v in updated_rest.VARS:
            self.assertIn(f'"{v}"', names)


@unittest.skipUnless(os.path.isdir(os.path.join(ROOT, "build", "game")), "build/game відсутній (make -f Makefile.pc gen)")
class TestScenes(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        r = subprocess.run(["make", "-f", "Makefile.pc", f"-j{os.cpu_count() or 4}", "build/pc/hm_headless"], cwd=ROOT, capture_output=True, text=True)
        assert r.returncode == 0, r.stderr[-2000:]
        pc = os.path.join(ROOT, "build", "pc")
        src = [os.path.relpath(c, ROOT)[:-2] for d in ("build/game", "src/gm") for c in glob.glob(os.path.join(ROOT, d, "*.c"))]
        src += ["src/platform/pc/" + n for n in ("plat_null", "script_input", "input_record", "debug_carry", "debug_objlog")]
        cls.tmp = tempfile.TemporaryDirectory()
        cls.exe = os.path.join(cls.tmp.name, "updrest_check")
        r = subprocess.run(["gcc", "-std=gnu99", "-O1", "-g", "-Wall", "-DGM_INST_INLINE"]
                           + ["-I" + os.path.join(ROOT, i) for i in ("src/gm", "build/game", "src/platform/pc")]
                           + ["-o", cls.exe, os.path.join(HERE, "updrest_check.c")]
                           + [os.path.join(pc, s + ".o") for s in src] + ["-Wl,--wrap=plat_draw_color_tris,--wrap=plat_set_view", "-lz", "-lm"], capture_output=True, text=True)
        assert r.returncode == 0, r.stderr[-3000:]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def scene(self, name, *args, rules=(1, 0)):
        """→ (Updated, exe) або за rules (updrest_check.c): словники чисел, які надрукувала сцена"""
        def one(rules):
            r = subprocess.run([self.exe, name, str(rules), *map(str, args)], cwd=ROOT, capture_output=True, text=True, timeout=120)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            d = {k: int(v) for k, v in re.findall(r"(\w+)=(-?\d+)", r.stdout)}
            self.assertEqual(d.pop("errors"), 0, r.stdout + r.stderr)
            return d
        with ThreadPoolExecutor(len(rules)) as ex:
            return tuple(ex.map(one, rules))

    def test_door_scores_an_enemy_once(self):
        for door in ("objDoorH", "objDoorH2", "objDoorV", "objDoorV2", "objCellDoor"):
            new, old = self.scene("door", door)
            self.assertEqual([new[f"hit{k}"] for k in range(3)] + [new["other"]], [1, 1, 1, 2], door)   # інший ворог — свої очки
            self.assertEqual([old[f"hit{k}"] for k in range(3)] + [old["other"]], [1, 2, 3, 4], door)
            for d in (new, old):   # зброя падає щоразу
                self.assertEqual([d[f"gun{k}"] for k in range(3)] + [d[f"body{k}"] for k in range(3)], [1] * 6, door)
            self.assertEqual((new["sit_up"], old["sit_up"]), (0, 1), door)   # той, хто сидів, підводиться звичайним ворогом

    def test_thrown_weapon_scores_once_and_door_still_counts(self):
        new, old = self.scene("thrown")
        self.assertEqual([new[f"hit{k}"] for k in range(4)], [1, 1, 1, 2])
        self.assertEqual([old[f"hit{k}"] for k in range(4)], [1, 2, 3, 4])

    def test_shot_at_a_wall(self):
        """Лінія 24 px до дула замість точки за 12 px: стіна трохи далі теж зупиняє постріл; патрон витрачено."""
        want = {0: (1, 1), 14: (0, 0), 22: (0, 0), 30: (0, 1)}
        for dist, (n, o) in want.items():
            new, old = self.scene("shoot", dist)
            self.assertEqual((new["bullets"], old["bullets"], new["ammo"], old["ammo"]), (n, o, 23, 23), dist)

    def test_cleaver_through_a_wall(self):
        for who in ("objWorker", "objCEO", "objEmployee"):
            self.assertEqual([d["hit"] for d in self.scene("cleaver", who)], [1, 1], who)
            self.assertEqual([d["hit"] for d in self.scene("cleaver_wall", who)], [0, 1], who)

    def test_mask_10_ammo_once_per_room(self):
        new, old = self.scene("ammo10")
        self.assertEqual((new["enemy"], new["weapon"], new["enemy2"], new["weapon2"]), (32, 8, 32, 8))   # ceil(24×1.33), ceil(6×1.33)
        self.assertEqual((old["enemy"], old["weapon"]), (24, 6))

    def test_weapon_in_hands(self):
        new, old = self.scene("weapon")
        for s, w in (("sprPKnifeKill", 5), ("sprPKillMachete", 18), ("sprPBatKill", 4), ("sprPNightStickKill", 16)):
            self.assertEqual((new[s], old[s]), (w, -123), s)
        for d in (new, old):
            self.assertEqual((d["sprEWalkM16"], d["sprEWalkShotgun"]), (0, 1))
        self.assertEqual((new["sit_lo"], new["sit_hi"], old["sit_lo"], old["sit_hi"]), (2, 5, 0, 6))   # вхід у метро — лише холодна
        self.assertEqual((new["walk"], old["walk"]), (1, 0))

    def test_no_weapon_through_barrier(self):
        self.assertEqual([d["find"] for d in self.scene("barrier")], [1, 1])
        for b in ("objHorBarrier", "objVertBarrier"):
            self.assertEqual([d["find"] for d in self.scene("barrier", b)], [0, 1], b)

    def test_glass_breaks_when_shooting_with_shield(self):
        self.assertEqual([d["broken"] for d in self.scene("shield", "sprPHumanShieldUzi")], [0, 0])
        for s in ("UziShoot", "MP5Shoot", "SilencerShoot", "MagnumShoot", "ScorpionShoot", "DoubleBarrelShoot1", "DoubleBarrelShoot2"):
            self.assertEqual([d["broken"] for d in self.scene("shield", "sprPHumanShield" + s)], [1, 0], s)

    def test_last_boss_shoots_himself(self):
        """Самогубство від першого кадру: у double (раннер) умова «> 12 і − 0.2 < 12» спрацьовує раз, на 61-му кроці по 0.2; у float її з'їдав
        допуск порівняння (D-45) — ні кулі, ні звуку (автор, play21). Тіло лежить: image_speed=0 з exe."""
        x, fires = 0.0, []
        for k in range(95):
            x += 0.2
            if x > 12 and x - 0.2 < 12:
                fires.append(k)
        self.assertEqual(fires, [60])
        new, exe, v16, v14 = self.scene("boss4", rules=(1, -1, 16, 0))
        for d in (new, exe):
            self.assertEqual((d["shot"], d["sounds"], d["complete"], d["bodies"], d["moved"]), (60, 1, 1, 1, 0))
        self.assertEqual((exe["done"], exe["bullets_at_done"]), (60, 1))   # exe — у кадр пострілу
        self.assertGreater(new["done"], new["shot"])                       # Updated — коли куля зникла
        self.assertEqual(new["bullets_at_done"], 0)
        self.assertEqual(new["body"], exe["body"] + 1)                     # стан 8 — ще крок
        for d in (v16, v14):                                               # старі записи відтворюються як були
            self.assertEqual((d["shot"], d["sounds"]), (-1, 0))

    def test_restart_plate_in_houses(self):
        """scrStoryDrawAmmo порту (0x829110): чорна плашка на місці одразу (ammoy=20) і кнопка геймпада замість «R»."""
        new, v16, exe = self.scene("house", rules=(1, 16, -1))
        self.assertEqual((new["plates"], new["showammo"], new["ammoy"], new["start"]), (1, 1, 20, 1))
        for d in (v16, exe):
            self.assertEqual((d["plates"], d["showammo"], d["start"]), (0, 1, 0))

    def test_ammo_of_the_human_shield(self):
        for s, n, n10 in (("Uzi", 30, 40), ("UziShoot", 30, 40), ("Scorpion", 20, 27), ("Magnum", 6, 8), ("DoubleBarrelShoot2", 2, 3),
                          ("Silencer", 13, 18), ("MP5", 32, 43)):   # маска 10: ceil(n × 1.33)
            new, v16 = self.scene("shield_ammo", "sprPHumanShield" + s, rules=(1, 16))
            self.assertEqual((new["showammo"], new["maxammo"], new["max10"], v16["showammo"]), (1, n, n10, 0), s)

    def test_tutorial_hints_go_away_when_done(self):
        """Порт (масив 630, 0x8238d0): підказку видно, доки гравець цього не зробив."""
        new, v16, exe = self.scene("hints", rules=(1, 16, -1))
        self.assertEqual([new[k] for k in ("aim", "aimed", "take", "taken", "ground")], [1, 0, 1, 0, 1])
        for d in (v16, exe):
            self.assertEqual([d[k] for k in ("aim", "aimed", "take", "taken", "ground")], [1] * 5)

    def test_bullets_hit_while_killing(self):
        """Порт 0x8a8490: куля влучає в гравця й під час добивання; в exe цю подію вимкнено або її немає."""
        for who, sprite, police, weapon, mask, mc in (
                ("objEnemyBash", "sprPAttackBash", 0, 0, 1, 0), ("objEnemyBash", "sprPAttackBashPolice", 1, 0, 1, 0),
                ("objPAttackThroat", "", 0, 1, 1, 0), ("objPBluntKill", "sprPNightStickKill", 1, 1, 1, 0),
                ("objPKnifeKill", "", 0, 1, 1, 0), ("objMCStompKill", "sprMCKillStomp", 0, 0, 0, 1)):
            args = (who, sprite) if sprite else (who,)
            new, v16, exe = self.scene("kill_shot", *args, rules=(1, 16, -1))
            self.assertEqual([new[k] for k in ("alive", "dead", "body", "police", "weapon", "mask", "mc", "bullet_left")],
                             [0, 1, 1, police, weapon, mask, mc, 0], (who, sprite))
            for d in (v16, exe):
                self.assertEqual((d["alive"], d["dead"], d["bullet_left"]), (1, 0, 1), (who, sprite))

    def test_bullet_flies_into_every_killer(self):
        """Справжній політ кулі: зіткнення рушія для кожного об'єкта добивання."""
        from gmlc import updated_rest
        for who in updated_rest.KILLERS_OFF[1:] + updated_rest.KILLERS_NEW:   # objEnemyBash витримує до чотирьох влучань
            self.assertEqual([d["dead"] for d in self.scene("kill_fly", who, rules=(1, 16))], [1, 0], who)

    def test_melee_death_while_killing(self):
        """Порт 0x744b40: ворог під гравцем лишається — над поліцейським і з дрилем exe його губить."""
        for who, sprite, new_, old_ in (("objEnemyBash", "sprPAttackBash", (1, 0), (1, 0)), ("objEnemyBash", "sprPAttackBashPolice", (1, 1), (0, 0)),
                                        ("objPDrillKill", "sprPKillDrill", (1, 0), (0, 0))):
            new, v16 = self.scene("kill_melee", who, sprite, rules=(1, 16))
            self.assertEqual(((new["body"], new["police"]), (v16["body"], v16["police"])), (new_, old_), sprite)

    def test_small_port_changes(self):
        """Палиця маски 6 у поліції (0x801820), замкнені двері й той, хто повзе (0x538010), ніж Байкера (0x8318a0)."""
        new, v16 = self.scene("small", rules=(1, 16))
        self.assertEqual((new["stick"], new["knife"], new["door"], new["throws"], new["knife_at"]), (1, 1, 1, 1, 0))
        self.assertEqual((v16["stick"], v16["knife"], v16["door"], v16["throws"], v16["knife_at"]), (0, 1, 0, 1, 12))

    def test_throat_strike_drops_only_a_real_weapon(self):
        """Порт 0x725cc0: номер зброї від'ємний — її не було, тож і не падає."""
        for sprite, new_, old_ in (("sprEWalkM16", 1, 1), ("sprEGetUp", 0, 1)):
            new, v16 = self.scene("throat", sprite, rules=(1, 16))
            self.assertEqual((new["throat"], new["weapons"], v16["throat"], v16["weapons"]), (1, new_, 1, old_), sprite)

    def test_hospital_dizziness_starts_over(self):
        """Порт 0x5e5c20: після відновлення збереження (loaded = 1) запаморочення — з нуля."""
        new, v16 = self.scene("hospital", rules=(1, 16))
        self.assertEqual((new["before"], new["after"], new["loaded"]), (10, 0, 0))
        self.assertEqual((v16["before"], v16["after"], v16["loaded"]), (10, 10, 1))

    def test_dialogue_bars_never_stick(self):
        """D-100: діалог, закритий у перші 16 кадрів (два швидкі ×), лишав смуги на пів дорозі; закритий пізніше — той самий хід, кадр у кадр."""
        for who in ("objEffectorHouse", "objEffectorHospital"):   # у лікарні смуги малює objDizzy
            new, v17, exe = self.scene("bars", who, rules=(1, 17, -1))
            self.assertEqual((new["open"], new["pressed"], new["stuck"]), (0, 150, 0), who)
            for d in (v17, exe):
                self.assertEqual((d["open"], d["pressed"], d["stuck"], d["last"]), (0, 275, 16, 16), who)
                self.assertEqual(new["path"], d["path"], who)

    def test_picture_tilts_as_in_the_port(self):
        """D-104: порт (0x424490) крутить картинку на view_angle в інший бік, ніж раннер (0x4a066c); у лікарні рух розраховано на знак exe."""
        ps, exe = self.scene("tilt", "rmTrainstationEntrance", rules=(1, -1))
        self.assertEqual((ps["angle"], exe["angle"], ps["state"], exe["state"]), (-50, 50, 50, 50))
        self.assertEqual([d["angle"] for d in self.scene("tilt", "rmHospitalTopFloor", rules=(1, -1))], [50, 50])

    def test_final_dialogue_answers(self):
        """D-103: у відповіді на «Who are you working for?» exe пише message замість messages — після відповіді з 4 реплік є ще й чужа четверта;
        стік, досі нахилений угору від ходьби, вибору не перемикає."""
        size = [(3, 4), (3, 3), (3, 4), (3, 3), (4, 2)]   # реплік у scrDialogueGetAnswers: верхнє запитання, нижнє
        for choice in ("00000", "11111", "10101", "01010"):
            want = [size[k][int(c)] for k, c in enumerate(choice)]
            new, v19, exe = self.scene("finale", choice, rules=(1, 19, -1))
            self.assertEqual([new[f"n{k}"] for k in range(5)], want, choice)
            if choice[:2] == "10":
                want[1] = 4
            for d in (v19, exe):
                self.assertEqual([d[f"n{k}"] for k in range(5)], want, choice)
            self.assertEqual((new["first"], exe["first"]), (0, 0))
        new, v19, exe = self.scene("finale", "00000", "ahead", rules=(1, 19, -1))
        self.assertEqual((new["first"], v19["first"], exe["first"]), (0, 1, 1))

    def test_biker_fight_keeps_the_floor(self):
        new, old = self.scene("boss")
        self.assertEqual((new["keep"], new["live"], new["back"], new["loaded"], new["boss"], old["boss"]), (1, 0, 0, 0, 1, 1))
        self.assertGreater(new["waited"], 0)             # зі збереження прапорець — 1, підлогу повернуто після запікання

    def test_sewer(self):
        new, old = self.scene("sewer")
        self.assertEqual((new["x"], new["y"], old["x"], old["y"]), (590, 528, 580, 528))
        self.assertEqual((new["with_dead"], old["with_dead"]), (0, 1))
        self.assertEqual((new["thrown_empty"], new["thrown_crowbar"], old["thrown_empty"], old["thrown_crowbar"]), (0, 1, 1, 1))

    def test_no_pause_while_getting_on_the_bike(self):
        self.assertEqual([(d["on_bike"], d["no_bike"]) for d in self.scene("bike")], [(0, 1), (1, 1)])

    # --- порядкова звірка 2026-12-30: записи вводу до версії 22 — з тодішнім кодом
    def test_chase_over_furniture(self):
        """0x7844d0: гравця видно крізь меблі — exe що 20 кадрів прокладає шлях наново, порт добігає старим; немає шляху — кидає погоню.
        Собаки в погоні шляху не перевіряють в обох іграх (scrDogStep: checkreload=20 просто перед scrDogChaseSearch)."""
        for who, seen, again in (("objEnemyMelee", 1, 2), ("objDogPatrol", 0, 0)):
            new, v21 = self.scene("chase", who, rules=(1, 21))
            self.assertEqual((new["seen"], v21["seen"]), (seen, seen), who)
            self.assertEqual((new["again"], v21["again"]), (0, again), who)
            self.assertEqual((new["no_way"], v21["no_way"]), (0, 3), who)

    def test_new_collisions(self):
        """Події порту, яких в exe немає: лікар відчиняє двері (0x4dd1a0 …), пасажир метро (0x565230) і безхатько (0x554d70) — від кинутої зброї."""
        new, v21 = self.scene("touch", rules=(1, 21))
        self.assertEqual([abs(new[f"door{k}"]) for k in range(4)], [7, 8, 8, 8])
        self.assertEqual((new["passenger0"], new["passenger1"], new["hobo"], new["down"], new["bat"]), (0, 0, 0, 1, 1))
        self.assertEqual([v21[f"door{k}"] for k in range(4)], [0, 0, 0, 0])
        self.assertEqual((v21["passenger0"], v21["passenger1"], v21["hobo"], v21["down"], v21["bat"]), (1, 1, 1, 0, 0))

    def test_line_by_line_changes(self):
        new, v21 = self.scene("misc22", rules=(1, 21))
        self.assertEqual(new, {"mask20": 1, "mask20on": -1, "lift": 0, "calm": 0, "barrel": 1, "vomit": 0, "biker_at": 8, "after_death": 1, "calm_too": 0,
                               "lift_alone": 1})
        self.assertEqual(v21, {"mask20": -1, "mask20on": -1, "lift": 0, "calm": 1, "barrel": 0, "vomit": 1, "biker_at": 11, "after_death": 0, "calm_too": 0,
                               "lift_alone": 0})

    def test_bonus_levels_lead_to_the_score(self):
        for room, n in (("rmHighballer", 21), ("rmEurogamer", 22)):
            new, v21 = self.scene("bonus", room, rules=(1, 21))
            self.assertEqual((new["next"], new["restart"], new["level"]), (1, 0, n))
            self.assertEqual((v21["next"], v21["restart"]), (0, 1))


if __name__ == "__main__":
    unittest.main()
