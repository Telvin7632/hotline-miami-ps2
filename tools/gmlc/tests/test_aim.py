"""Огляд і захоплена ціль, як в Updated (D-87): камера на L2, перемикання цілі правим стіком, стрілка на краю екрана.

Числа й правила — реверс HotlineGL.exe (docs/UPDATED_PORT.md, «Огляд і захоплення цілі»). Запуск — справжній код гри.
    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_aim.py" -v
"""

import glob
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

from gmlc import updated  # noqa: E402
from gmlc.parser import parse  # noqa: E402

EX = os.path.join(ROOT, "build", "extracted")
EXE = os.path.join(ROOT, "build", "pc", "hm_headless")
ROOM = "340:rmTrainstationDownstairs"   # три вороги: (248, 116), (300, 116), (273, 334); гравець (280, 188)


@unittest.skipUnless(os.path.isdir(EX), "build/extracted відсутній")
class TestAimOverlay(unittest.TestCase):
    def load(self):
        with open(os.path.join(EX, "objects.json"), encoding="utf-8") as f:
            objects = json.load(f)
        src = {}
        for n in updated.AIM_SCRIPTS:
            with open(os.path.join(EX, "scripts", n + ".gml"), encoding="utf-8") as f:
                src[n] = f.read()
        return src, objects

    def test_structure(self):
        src, objects = self.load()
        self.assertEqual(updated.apply_aim(src, objects), ["scrUpdatedLockSwitch", "scrUpdatedNearest"])
        for s in src.values():
            parse(s)
        code = {(o["name"], e["name"]): e["actions"][0]["args"][0] for o in objects for e in o["events"]
                if (o.get("name"), e["name"]) in updated.AIM_EVENTS}
        self.assertEqual(len(code), 9)
        for (obj, ev), c in code.items():
            parse(c)
            if obj.startswith("objPlayer"):   # камера exe лишається другою гілкою
                self.assertEqual([c.count(x) for x in ("hm_look_x(rightthumb_x(0)*0.006,", "hm_look_y(rightthumb_y(0)*0.004,", "*0.0045", "*0.003\n")], [1, 1, 1, 1], obj)
            elif ev == "Step":                # гра сама знімає ціль — той самий звук, що й кнопка
                self.assertEqual(c.count("sound_play(sndRelease)"), 1, obj)
        # стрілка — поверх інтерфейсу (D-87), далі — проєкція, яку лишив scrScoreDrawStory: від неї малюється решта екрана
        d = [x for x in code["objEffector", "Draw"].replace("\r\n", "\n").split("\n") if x.strip()]
        k = d.index("scrScoreDrawStory()")
        self.assertRegex(d[k + 1], r"hm_lock_arrow\(.*\) d3d_set_projection_ortho\(0,0,view_wview\[0\],view_hview\[0\],0\)\}\}$")
        with open(os.path.join(EX, "scripts", "scrScoreDrawStory.gml"), encoding="utf-8") as f:
            self.assertEqual(f.readline().strip(), "d3d_set_projection_ortho(0,0,view_wview[0],view_hview[0],0)")

    def test_anchor_mismatch_fails(self):
        src, objects = self.load()
        src["scrXboxPlayerLockOn"] = src["scrXboxPlayerLockOn"].replace("objPanther,objMiscEnemy)", "objPanther)", 1)
        with self.assertRaises(updated.UpdatedError):
            updated.apply_aim(src, objects)


@unittest.skipUnless(os.path.isdir(os.path.join(ROOT, "build", "game")), "build/game відсутній (make -f Makefile.pc gen)")
class TestAimRules(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        r = subprocess.run(["make", "-f", "Makefile.pc", f"-j{os.cpu_count() or 4}", "build/pc/hm_headless"], cwd=ROOT, capture_output=True, text=True)
        assert r.returncode == 0, r.stderr[-2000:]
        pc = os.path.join(ROOT, "build", "pc")
        src = [os.path.relpath(c, ROOT)[:-2] for d in ("build/game", "src/gm") for c in glob.glob(os.path.join(ROOT, d, "*.c"))]
        src += ["src/platform/pc/" + n for n in ("plat_null", "script_input", "input_record", "debug_carry", "debug_objlog")]
        cls.tmp = tempfile.TemporaryDirectory()
        cls.exe = os.path.join(cls.tmp.name, "aim_check")
        r = subprocess.run(["gcc", "-std=gnu99", "-O1", "-g", "-Wall", "-DGM_INST_INLINE", "-Wl,--wrap=plat_draw_quad"]
                           + ["-I" + os.path.join(ROOT, i) for i in ("src/gm", "build/game", "src/platform/pc")]
                           + ["-o", cls.exe, os.path.join(HERE, "aim_check.c")]
                           + [os.path.join(pc, s + ".o") for s in src] + ["-lz", "-lm"], capture_output=True, text=True)
        assert r.returncode == 0, r.stderr[-3000:]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def check(self, mode):
        r = subprocess.run([self.exe, mode], cwd=ROOT, capture_output=True, text=True, timeout=120)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout

    def test_next_target(self):
        r = {k: int(v) for k, v in re.findall(r"(\w+)=(-?\d+)", self.check("switch"))}
        self.assertEqual(r, {
            "right": 2,                # найближчий до променя, а не до поточної цілі
            "held": 2, "back": 0,      # засувка: наступне перемикання — після відпускання; від 2 ліворуч: 0 — 10 убік, 1 — 20
            "left": 3, "up": 4,        # 3 — objCEO: у порту такі об'єкти теж цілі
            "weak": 0,                 # рівно 22500 — ще ні
            "diag": 1,                 # (20000, 22600): до променя 95 проти 306 (ціль 2) і 663 (ціль 4)
            "nobody": 4, "unlocked": -1, "errors": 0})

    def test_arrow_touches_visible_edge(self):
        out = [ln.split() for ln in self.check("arrow").splitlines() if re.match(r"(center|edge|up|down|left|right) ", ln)]
        full, crop, crop240 = out[:6], out[6:12], out[12:]   # у 240p згори й знизу — ті самі межі, що в «цілому 2×» (не під рамкою ТВ)
        for rows, (x0, y0, x1, y1) in ((full, (100, 50, 499, 305)), (crop, (140, 66, 460, 290)), (crop240, (140, 66, 460, 290))):
            r = {a[0]: a[1:] for a in rows}
            self.assertEqual(r["center"], ["none"])
            box = {k: [int(v) / 10 for v in r[k]] for k in ("up", "down", "left", "right")}
            # вістря — на краю видимої частини, тіло (11 пікселів) — усередині; пів пікселя — угода малювання GM
            for k, lo, want in (("up", 1, y0), ("down", 1, y1 - 11), ("left", 0, x0), ("right", 0, x1 - 11)):
                self.assertAlmostEqual(box[k][lo], want, delta=0.51, msg=k)
                self.assertAlmostEqual(box[k][lo + 2], want + 11, delta=0.51, msg=k)
            for k in ("up", "down"):
                self.assertTrue(abs((box[k][0] + box[k][2]) / 2 - 299.5) <= 2, box[k])
        # (450, 280) видно у view цілком, але праворуч від вікна 2× (460) — ні: воно ще в межах
        self.assertEqual([a[1:] for a in out if a[0] == "edge"], [["none"]] * 3)


@unittest.skipUnless(os.path.isfile(EXE), "немає build/pc/hm_headless (make -f Makefile.pc)")
class TestAimInGame(unittest.TestCase):
    def dump(self, press, *extra, layout="ps", frame=595):
        out = subprocess.run([EXE, str(frame + 5), "--quiet", "--autoA", "20", "--layout", layout, "--goto", ROOM, "--press", press,
                              "--dump", str(frame), *extra], cwd=ROOT, capture_output=True, text=True, timeout=120).stdout
        g = dict(re.findall(r"global\.(\w+) = (\S+)", out))
        v = re.search(r"view \((-?\d+),(-?\d+)\) (\d+)x(\d+)", out)
        x, y, w, h = map(int, v.groups())
        return (round(float(g["mousex"])), round(float(g["mousey"]))), (x + w / 2, y + h / 2)

    def test_camera_range(self):
        # точка камери: 32767 · 0.006 = 196.6 і 32767 · 0.004 = 131.1 від гравця; камера йде до неї по 0.1 відстані за кадр,
        # а view_xview ціле, тож спиняється за кілька пікселів
        for axis, want in ((0, 196.6), (1, 131.1)):
            _, c = self.dump("L2@450-600," + ("RX" if axis == 0 else "RY") + "=-32767@450-600")
            d = (280 - c[0], c[1] - 188)[axis]
            self.assertTrue(want - 6 <= d <= want + 1, (axis, d))
        _, c = self.dump("LB@450-600,RX=-32767@450-600", layout="exe")   # розкладка exe — 0.0045
        self.assertTrue(147.5 - 6 <= 280 - c[0] <= 147.5 + 1, c)

    def record(self, rec, press, frames=605):
        subprocess.run([EXE, str(frames), "--quiet", "--autoA", "20", "--layout", "ps", "--goto", ROOM, "--press", press, "--record", rec],
                       cwd=ROOT, capture_output=True, timeout=120)
        with open(rec) as f:
            return f.read()

    def test_look_keeps_player_on_cropped_screen(self):
        # ціле 2× обрізає 40 + 39 пікселів з боків і 16 + 15 згори та знизу (рядок V запису). Вертикаль — частка видимого, як у порту:
        # 131.1 · 224 / 255 = 115.1; убік — 160 + 5 = 165; без третього числа (play10, play11) — теж частка: 196.6 · 320 / 399 = 157.7.
        # Рядок C (D-90) — ті самі числа з номером кадру. Повторний запис відтворення зберігає рядок
        with tempfile.TemporaryDirectory() as tmp:
            rec, rec2 = os.path.join(tmp, "a.rec"), os.path.join(tmp, "b.rec")
            for axis, sign, full, cut, old in ((0, -1, 196.6, 165, 157.7), (0, 1, 196.6, 165, 157.7), (1, -1, 131.1, 115.1, 115.1), (1, 1, 131.1, 115.1, 115.1)):
                text = self.record(rec, f"L2@450-600,{'RY' if axis else 'RX'}={sign * 32767}@450-600")
                self.assertNotIn("\nV ", text)   # на ПК екран не обрізає
                for v, want in (("", full), ("V 79 31 5\n", cut), ("V 79 31\n", old), ("C 0 79 31 5 0\n", cut)):
                    head, rest = text.split("\n", 1)
                    with open(rec, "w") as f:
                        f.write(head + "\n" + v + rest)
                    out = subprocess.run([EXE, "605", "--quiet", "--layout", "ps", "--goto", ROOM, "--replay", rec, "--record", rec2, "--dump", "595"],
                                         cwd=ROOT, capture_output=True, text=True, timeout=120).stdout
                    x, y, w, h = map(int, re.search(r"view \((-?\d+),(-?\d+)\) (\d+)x(\d+)", out).groups())
                    d = abs((280 - x - w / 2, 188 - y - h / 2)[axis])
                    self.assertTrue(want - 6 <= d <= want + 2, (axis, sign, v, d))   # view ціле, гравець — дробовий
                    with open(rec2) as f:
                        self.assertEqual(re.findall(r"^[VC] .*\n", f.read(), re.M), [v] if v else [])

    def sounds(self, press, frames="700", layout="ps"):
        out = subprocess.run([EXE, frames, "--quiet", "--snd-log", "--autoA", "20", "--layout", layout, "--goto", ROOM, "--press", press], cwd=ROOT,
                             capture_output=True, text=True, timeout=120).stdout
        return [(int(f), n) for f, n in re.findall(r"\[snd\] f=(\d+) play \d+ -?\d+ (sndLock|sndRelease)\b", out)]

    def test_lock_sounds(self):
        # захопили, перемкнули стіком (мовчки), зняли; у розкладці exe цих звуків немає
        got = self.sounds("R2@560,RX=-32767@580-584,R2@620,R2@660")
        self.assertEqual([n for _, n in got], ["sndLock", "sndRelease", "sndLock"])
        self.assertTrue(all(0 <= f - want <= 1 for (f, _), want in zip(got, (560, 620, 660))), got)
        self.assertEqual(self.sounds("RB@560,RB@620", layout="exe"), [])

    def test_switch_in_room(self):
        self.assertEqual(self.dump("R2@560")[0], (300, 116))
        self.assertEqual(self.dump("R2@560,RX=-32767@580-584")[0], (248, 116))
        self.assertEqual(self.dump("R2@560,RY=-32767@580-584")[0], (273, 334))

    def test_look_does_not_switch(self):
        """З затиснутим L2 стік лише рухає камеру; після відпускання L2 — перемикає лише новий нахил."""
        self.assertEqual(self.dump("R2@560,L2@564-578,RX=-32767@568-572")[0], (300, 116))
        self.assertEqual(self.dump("R2@560,L2@564-578,RX=-32767@568-594")[0], (300, 116))
        self.assertEqual(self.dump("R2@560,L2@564-578,RX=-32767@568-574,RX=-32767@584-588")[0], (248, 116))

    def test_old_recording_keeps_old_rules(self):
        with tempfile.TemporaryDirectory() as tmp:
            rec = os.path.join(tmp, "a.rec")
            p = "R2@560,RX=-32767@580-584,L2@600-700,RX=-32767@600-700"   # лівіше від (248, 116) нікого: ціль не зміниться вдруге
            base = ["705", "--quiet", "--autoA", "20", "--layout", "ps", "--goto", ROOM]
            subprocess.run([EXE, *base, "--press", p, "--record", rec], cwd=ROOT, capture_output=True, timeout=120)
            with open(rec) as f:
                text = f.read()
            self.assertTrue(text.startswith("HMREC 22"))
            got = {}
            for ver in (8, 7):
                with open(rec, "w") as f:
                    f.write(text.replace("HMREC 22", f"HMREC {ver}", 1))
                out = subprocess.run([EXE, "705", "--quiet", "--layout", "ps", "--goto", ROOM, "--replay", rec, "--dump", "700"], cwd=ROOT,
                                     capture_output=True, text=True, timeout=120).stdout
                got[ver] = (re.search(r"global\.mousex = (\S+)", out).group(1), int(re.search(r"view \((-?\d+),", out).group(1)))
            self.assertEqual((got[8][0], got[7][0]), ("248", "300"))      # перемкнулось / ні
            self.assertAlmostEqual(got[7][1] - got[8][1], 49, delta=2)    # камера далі на 196.6 − 147.5


if __name__ == "__main__":
    unittest.main()
