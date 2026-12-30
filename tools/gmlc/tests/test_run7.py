"""Семантика раннера GM 7.0 там, де рантайм ішов за OpenGMK (GM8): GM_RUN7, docs/GM7_RUNNER.md, розділ 13.

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_run7.py" -v

Сцени (run7_check.c) — у справжньому коді гри, двічі: жива гра і запис вводу версії 18 (колишня семантика: старі записи мають
відтворюватись). Очікування — з дизасемблера раннера (адреси в коментарях), а не з виводу рантайму.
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
class TestRun7(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        r = subprocess.run(["make", "-f", "Makefile.pc", f"-j{os.cpu_count() or 4}", "build/pc/hm_headless"], cwd=ROOT, capture_output=True, text=True)
        assert r.returncode == 0, r.stderr[-2000:]
        pc = os.path.join(ROOT, "build", "pc")
        src = [os.path.relpath(c, ROOT)[:-2] for d in ("build/game", "src/gm") for c in glob.glob(os.path.join(ROOT, d, "*.c"))]
        src += ["src/platform/pc/" + n for n in ("plat_null", "script_input", "input_record", "debug_carry", "debug_objlog")]
        cls.tmp = tempfile.TemporaryDirectory()
        cls.exe = os.path.join(cls.tmp.name, "run7_check")
        r = subprocess.run(["gcc", "-std=gnu99", "-O1", "-g", "-Wall", "-DGM_INST_INLINE"]
                           + ["-I" + os.path.join(ROOT, i) for i in ("src/gm", "build/game", "src/platform/pc")]
                           + ["-o", cls.exe, os.path.join(HERE, "run7_check.c")]
                           + [os.path.join(pc, s + ".o") for s in src] + ["-lz", "-lm"], capture_output=True, text=True)
        assert r.returncode == 0, r.stderr[-3000:]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def scene(self, name, *args):
        """→ (жива гра, запис версії 18): числа, які надрукувала сцена"""
        out = []
        for ver in ("1000", "18"):
            r = subprocess.run([self.exe, name, ver, *args], cwd=ROOT, capture_output=True, text=True, timeout=120)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            d = {k: int(v) for k, v in re.findall(r"(\w+)=(-?\d+)", r.stdout)}
            self.assertEqual(d.pop("errors"), 0, r.stdout + r.stderr)
            out.append(d)
        return out

    def test_fudge_and_setters(self):
        new, old = self.scene("numbers")
        self.assertEqual(new, {
            "axis_bad": 0,              # 0x5536eb: |v − Round(v)| < 0.0001 → ціле
            "near": 5000000, "far": 5000300,
            "speed": 5000000,           # 0x4ac7a9: те саме для speed
            "dir_minus0": 0,            # 0x4ac62d: hspeed = 0 (і −0) — без atan2
            "dir_zero": 0,              # 0x4ad780: motion_add перераховує завжди
            "same_speed": 1250000, "same_dir": 1250000,   # 0x4acac5, 0x4aca5b: те саме значення — вихід
            "pdir": 1})                 # 0x5535f1
        self.assertGreater(old["axis_bad"], 0)
        self.assertEqual((old["dir_minus0"], old["dir_zero"]), (180000000, 77000000))

    def test_checkpoint_without_memory(self):
        """Знімок не вмістився — друга спроба без старого; і вона ні — рестарт тієї самої кімнати, а не попередньої глави (play24)"""
        for d in self.scene("save"):
            self.assertEqual(d, {"used": 1, "retry": 1, "lost": 1, "gone": 1, "stay": 1})

    def test_object_lists_follow_depth_after_a_deletion(self):
        # 0x4b0534 сортує головний список за глибиною (більша — раніше), 0x4b05c0 після знищення перебудовує з нього списки
        new, old = self.scene("order", "objSpecificWeapon", "objWeapon")
        self.assertEqual((new["hi"], new["lo"]), (1, 2))
        self.assertEqual((old["lo"], old["hi"]), (1, 2))

    def test_activated_instances_go_last(self):
        new, old = self.scene("activate")   # 0x4b061c
        self.assertEqual(new["pos"], 1)
        self.assertGreater(old["pos"], 1)
        for d in (new, old):
            self.assertEqual((d["alone"], d["all"], d["rest_in_order"]), (1, 1, 1))

    def test_persistent_player_comes_after_the_rooms_own(self):
        new, old = self.scene("persist")    # 0x5401a5…0x5401c6
        self.assertGreater(new["before"], 0)
        self.assertEqual(new["after"], 0)
        self.assertEqual(old, {"before": 0, "after": new["before"]})

    def test_imprecise_masks_collide_by_bbox(self):
        new, old = self.scene("mask")       # 0x4ae843…0x4ae84f
        self.assertEqual(new, {"precise": 0, "corner": 1, "apart": 0})
        self.assertEqual(old, {"precise": 0, "corner": 0, "apart": 0})

    def test_bbox_on_a_tie(self):
        # 0x4ac32f: (25 − 26 + 1) · 0.06 + 6.5 − 1 = 5.5 → 6 (до парного); верх (1 − 26) · 0.06 + 6.5 = 5
        new, old = self.scene("bbox")
        self.assertEqual(new, {"left": 146, "top": 5, "right": 253, "bottom": 6})
        self.assertEqual(old["left"], 146)

    def test_destroyed_instance_touches_nothing(self):
        new, old = self.scene("dead")       # 0x4ae7f0
        self.assertEqual(new, {"alive": 1, "self_dead": 0, "target_dead": 0})
        self.assertEqual(old, {"alive": 1, "self_dead": 1, "target_dead": 0})

    def test_instance_created_in_draw_is_drawn_at_once(self):
        new, old = self.scene("born")       # 0x4c08c3: кількість інстансів читається на кожному кроці циклу малювання
        self.assertEqual(new, {"made": 1, "blackx": 1, "next": 2})
        self.assertEqual(old, {"made": 1, "blackx": 0, "next": 1})

    def test_shuffle_and_empty_text(self):
        new, old = self.scene("lists")
        self.assertEqual(new, {"steps": 5 * 8 * 2, "sum": 62, "empty_w": 1, "empty_h": 1})   # 0x57663c, 0x54ba0c, 0x54bad4
        self.assertEqual(old, {"steps": 4 * 2, "sum": 62, "empty_w": 0, "empty_h": 0})

    def test_wall_takes_the_bullet_before_a_later_enemy(self):
        # 0x53bf80: пари за власником події: куля (8) — усі стіни, і лише потім objEnemyPatrol (28) — куля
        new, old = self.scene("bullet", "objWallBrickV")
        self.assertEqual(new, {"touch": 1, "hits": 0, "bullet": 0})
        self.assertNotEqual(old["hits"], 0)
        new, _ = self.scene("bullet", "objWallSoftV")   # м'яка стіна кулю пропускає — ворог гине
        self.assertNotEqual(new["hits"], 0)


class MemoryTest(unittest.TestCase):
    def test_activation_does_not_allocate(self):
        """У rmEurogamer тайли підлоги займають усю RAM консолі: malloc посеред кадру спиняв гру («out of memory: activated instances», 2026-12-29)"""
        with open(os.path.join(ROOT, "src", "gm", "runtime.c"), encoding="utf-8") as f:
            c = f.read()
        for fn in ("static HM_TAIL void order_set(", "static HM_TAIL void order_from_draw(", "static HM_TAIL void deactivate7(", "static HM_TAIL void activate7("):
            a = c.index(fn)
            self.assertNotRegex(c[a:c.index("\n}\n", a)], r"alloc\(", fn)


if __name__ == "__main__":
    unittest.main()
