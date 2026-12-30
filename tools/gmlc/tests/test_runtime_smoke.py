"""Димовий тест рантайму на PC: транспільований код гри + src/gm, без вікна.

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_runtime_smoke.py" -v

Перевіряє запуск гри через меню до туторіалу та ходьбу за scrXboxPlayerMove.gml
(розгін ±0.5 за кадр до myspeed=3). Потрібні build/extracted і build/game (make -f Makefile.pc gen).
"""

import os
import re
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
EXE = os.path.join(ROOT, "build", "pc", "hm_headless")


@unittest.skipUnless(shutil.which("gcc") and shutil.which("make")
                     and os.path.isfile(os.path.join(ROOT, "build", "game", "gm_data.c")),
                     "gcc/make or build/game missing")
class TestRuntimeSmoke(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        r = subprocess.run(["make", "-f", "Makefile.pc", f"-j{os.cpu_count() or 4}"], cwd=ROOT,
                           capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(r.stdout[-3000:] + r.stderr[-3000:])
        presses = ",".join(f"A@{f}" for f in range(340, 880, 20))
        r = subprocess.run([EXE, "1000", "--quiet", "--press", presses + ",LX=32767@900-930",
                            "--trace", "objPlayerMouse", "--trace-frames", "899-913"],
                           cwd=ROOT, capture_output=True, text=True, timeout=120)
        cls.out = r.stdout
        cls.err = r.stderr

    def test_boot_sequence(self):
        rooms = re.findall(r"\[pc\] frame (\d+): room \d+ (\w+)", self.out)
        self.assertEqual(rooms[:5], [("0", "rmEnableSteam"), ("1", "rmDevolver"), ("129", "rmDennatonSplash"),
                                     ("312", "rmMenu"), ("377", "rmTutorial")])  # A@340 + фейд меню;
        # Dennaton закінчується на кадрі 312 (до «кадру 0» в load_room було 313: Draw виконувався на раз менше)
        self.assertIn("music play #1 \\HorseSteppin.ogg", self.out)

    # Помилок рантайму на шляху меню → туторіал бути не повинно. Колишній виняток «objTitle … unknown variable
    # color» був помилкою рантайму, а не гри: OpenGMK (game.rs load_room) після Room Start малює «кадр 0», і Draw
    # objTitle задає `color` до першого Step; раннер GM 7.0 на незадану змінну дає помилку (docs/GM7_RUNNER.md).
    KNOWN_GAME_ERRORS = set()

    def test_no_runtime_errors(self):
        errs = [ln.split(", ", 2)[-1] for ln in self.err.splitlines() if ln.startswith("[gm] ERROR")]
        unexpected = [e for e in errs if e not in self.KNOWN_GAME_ERRORS]
        self.assertEqual(unexpected, [])

    def test_walk_acceleration(self):
        xs = [int(a) + int(b) / 1000 for a, b in re.findall(r"\[trace\] f=\d+ objPlayerMouse x=(\d+)\.(\d+)", self.out)]
        deltas = [round(b - a, 3) for a, b in zip(xs, xs[1:])]
        # scrXboxPlayerMove.gml: leftthumb_x>15000 → myxspeed += 0.5 до myspeed (3)
        self.assertEqual(deltas[:9], [0.0, 0.5, 1.0, 1.5, 2.0, 2.5, 3.0, 3.0, 3.0])

    def test_alarm_assignment_rounds(self):
        # OpenGMK gml/runtime.rs (InstanceVariable::Alarm): value.into() → i32 = r.round().to_i32()
        # (gml/value.rs), round — банківське (math.rs). Не floor: 2.5→2, 3.5→4, 7.4→7, 7.5→8, 7.6→8, 0.5→0, 1.5→2.
        r = subprocess.run([EXE, "1", "--quiet", "--selftest"], cwd=ROOT, capture_output=True, text=True, timeout=60)
        line = [ln for ln in r.stdout.splitlines() if ln.startswith("selftest alarm:")]
        self.assertEqual(line, ["selftest alarm: 2 4 7 8 8 0 2 -1 60"], r.stdout + r.stderr)

    def test_sprite_index_resets_image_index(self):
        # OpenGMK instance.rs set_sprite_index: frame_count <= floor(image_index) → image_index = 0.
        # Значення ×10: 2.5 лишається (кадрів ≥ 4), 1 кадр → 0, 0.5 лишається (1 > 0), неіснуючий спрайт → 0.
        r = subprocess.run([EXE, "1", "--quiet", "--selftest"], cwd=ROOT, capture_output=True, text=True, timeout=60)
        line = [ln for ln in r.stdout.splitlines() if ln.startswith("selftest sprite_index:")]
        self.assertEqual(line, ["selftest sprite_index: 25 0 5 0"], r.stdout + r.stderr)

    def test_ds_list_shuffle_algorithm(self):
        # Раннер GM 7.0 (0x57663c, docs/GM7_RUNNER.md, 13): 8 · len разів id1 = Random(len), id2 = Random(len), обмін.
        # OpenGMK (GM8) — len − 1 обмінів; так лишилось тільки для записів до HMREC 19.
        # Генератор — LCG GM8 (gml/rand.rs): seed = seed·0x08088405 + 1; next_int(b) = (seed·(b + 1)) >> 32.
        seed, lst = 12345, list(range(6))

        def next_int(b):
            nonlocal seed
            seed = (seed * 0x08088405 + 1) & 0xFFFFFFFF
            return (seed * (b + 1)) >> 32

        for _ in range(8 * len(lst)):
            a = next_int(len(lst) - 1)
            b = next_int(len(lst) - 1)
            lst[a], lst[b] = lst[b], lst[a]
        r = subprocess.run([EXE, "1", "--quiet", "--selftest"], cwd=ROOT, capture_output=True, text=True, timeout=60)
        line = [ln for ln in r.stdout.splitlines() if ln.startswith("selftest shuffle:")]
        self.assertEqual(line, ["selftest shuffle: " + " ".join(map(str, lst)) + f" seed={seed}"], r.stdout + r.stderr)

    def test_ds_list_sort_order(self):
        # OpenGMK kernel.rs ds_list_sort + gml/ds.rs cmp: дійсні за значенням, дійсне < рядок; спадання — навпаки.
        r = subprocess.run([EXE, "1", "--quiet", "--selftest"], cwd=ROOT, capture_output=True, text=True, timeout=60)
        lines = [ln for ln in r.stdout.splitlines() if ln.startswith("selftest sort")]
        self.assertEqual(lines, ["selftest sort asc: -200 0 325 500 500 950 S",
                                 "selftest sort desc: S 950 500 500 325 0 -200"], r.stdout + r.stderr)

    def test_record_replay(self):
        # R1.8.4: --record пише зміни вводу по кадрах, --replay відновлює їх замість живого вводу — хеш повного стану
        # гри однаковий (бій у туторіалі зі сценарієм; потім метро з ходою)
        import tempfile
        with open(os.path.join(ROOT, "tools", "scenarios", "tutorial_combat.txt")) as f:
            combat = f.read().strip()
        cases = [["2500", "--quiet", "--layout", "ps", "--autoA", "20", "--press", combat],
                 ["1200", "--quiet", "--autoA", "20", "--goto", "340:rmTrainstationEntrance",
                  "--press", "LY=32767@400-470,LX=-32767@470-520,MR@500-540"]]
        tmp = tempfile.mkdtemp(prefix="hm_rec_")
        try:
            for k, args in enumerate(cases):
                rec = os.path.join(tmp, f"{k}.rec")
                n = args[0]
                h1 = subprocess.run([EXE, *args, "--record", rec, "--hash", f"0-{int(n) - 1}"], cwd=ROOT,
                                    capture_output=True, text=True, timeout=120).stdout
                rep = [EXE, n, "--quiet", "--replay", rec, "--hash", f"0-{int(n) - 1}"]
                if "--layout" in args:
                    rep += ["--layout", "ps"]
                if "--goto" in args:
                    rep += ["--goto", args[args.index("--goto") + 1]]
                h2 = subprocess.run(rep, cwd=ROOT, capture_output=True, text=True, timeout=120).stdout
                m1 = re.search(r"state-hash frames \S+: (\w+)", h1)
                m2 = re.search(r"state-hash frames \S+: (\w+)", h2)
                self.assertTrue(m1 and m2, h1[-300:] + h2[-300:])
                self.assertEqual(m1.group(1), m2.group(1), f"case {k}")
                with open(rec) as f:
                    self.assertTrue(f.readline().startswith("HMREC 22 "))   # версія формату, input_record.h
        finally:
            shutil.rmtree(tmp, ignore_errors=True)

    def test_long_recording_is_streamed(self):
        """Запис понад 1 МБ читається вікном (input_record.c: STREAM_MIN) — гра та сама, а в пам'яті 64 КБ, а не весь файл"""
        with tempfile.TemporaryDirectory(prefix="hm_long_") as tmp:
            a, b = os.path.join(tmp, "a.rec"), os.path.join(tmp, "b.rec")
            args = [EXE, "900", "--quiet", "--layout", "ps", "--goto", "340:rmTrainstationEntrance", "--hash", "0-899"]
            subprocess.run([*args, "--autoA", "20", "--press", "LX=32767@400-520,LY=-32767@450-600,RX=20000@420-800", "--record", a],
                           cwd=ROOT, capture_output=True, timeout=120)
            with open(a) as f, open(b, "w") as g:   # той самий стан геймпада на кожному кадрі багато разів
                last, at = "", 0
                for line in f:
                    frame = int(line.split()[1]) if line[:2] in ("P ", "E ") else at
                    while last and at < frame:
                        g.write(f"P {at} {last}" * 80)
                        at += 1
                    g.write(line)
                    if line[:2] == "P ":
                        last, at = line.split(" ", 2)[2], frame
            self.assertGreater(os.path.getsize(b), 1 << 20)
            h = [re.search(r"state-hash frames \S+: (\w+)", subprocess.run([*args, "--replay", p], cwd=ROOT, capture_output=True, text=True, timeout=120).stdout).group(1)
                 for p in (a, b)]
            self.assertEqual(*h)

    def test_room_restart_grid_accumulates(self):
        # R1.9.3: scrInitPathFinding (RoomStart objEffector) створює mp_grid щоразу, а гра не викликає
        # mp_grid_destroy — раннер GM 7.0 сітки не звільняє, тож кожен room_restart додає одну (як і кожен вхід у
        # кімнату рівня). Звільнення (D-79) зроблено й відкочено рішенням автора 2026-12-16 — поведінка раннера.
        def grids(extra, frames):
            out = subprocess.run([EXE, str(frames), "--quiet", "--autoA", "20", "--goto", "340:rmTrainstationEntrance"]
                                 + extra, cwd=ROOT, capture_output=True, text=True, timeout=120).stdout
            m = re.search(r"\[pc\] mp_grid: (\d+) live, (\d+) KB", out)
            self.assertIsNotNone(m, out[-300:])
            self.assertIn("runtime errors 0", out)
            return int(m.group(1))
        base = grids([], 500)
        self.assertEqual(grids(["--room-restart-every", "60:500"], 500 + 5 * 60), base + 5)

    def test_checkpoint_load_no_growth(self):
        # R1.9.3: рестарт після смерті — game_load чекпойнта (scrCheckpoint → \tempsave.sav на старті кімнати).
        # RoomStart і Create при цьому не виконуються, тож path_add / mp_grid_create нових об'єктів не дають.
        # Кімната з ворогами, що мають шляхи (Create: path_add).
        def counts(extra, frames):
            out = subprocess.run([EXE, str(frames), "--quiet", "--autoA", "20", "--goto", "340:#59", "--carry", "400:#57"]
                                 + extra, cwd=ROOT, capture_output=True, text=True, timeout=120).stdout
            g = re.search(r"\[pc\] mp_grid: (\d+) live", out)
            p = re.search(r"\[pc\] paths: (\d+) live", out)
            self.assertTrue(g and p, out[-300:])
            self.assertIn("runtime errors 0", out)   # game_load без файлу дав би помилку рантайму
            return int(g.group(1)), int(p.group(1))
        base = counts([], 700)
        self.assertGreater(base[1], 0)
        self.assertEqual(counts(["--load-every", "60:700"], 700 + 5 * 60), base)

    def test_restart_reseed(self):
        # Раннер GM 7.0: game_restart → старт гри 0x5405dc → System.Randomize (docs/GM7_RUNNER.md). Рантайм бере
        # зерно з gm_restart_seed_fn (інструмент — фіксоване, як на старті), запис пише рядок R, відтворення його
        # застосовує; запис версії < 3 відтворюється без перезасівання (як його записано).
        import tempfile
        tmp = tempfile.mkdtemp(prefix="hm_rst_")
        try:
            rec = os.path.join(tmp, "r.rec")
            n = "701"
            base = [EXE, n, "--quiet", "--autoA", "20", "--seed", "7", "--restart-at", "400", "--hash", "0-700"]
            def h(args):
                out = subprocess.run(args, cwd=ROOT, capture_output=True, text=True, timeout=120).stdout
                m = re.search(r"state-hash frames \S+: (\w+)", out)
                self.assertIsNotNone(m, out[-300:])
                return m.group(1)
            h_rec = h(base + ["--record", rec])
            with open(rec) as f:
                lines = f.read().splitlines()
            self.assertTrue(lines[0].startswith("HMREC 22 "))
            rlines = [ln for ln in lines if ln.startswith("R ")]
            self.assertEqual(len(rlines), 1, rlines)
            self.assertEqual(rlines[0].split()[2], "7")   # інструмент: те саме фіксоване зерно
            rep = [EXE, n, "--quiet", "--restart-at", "400", "--replay", rec, "--hash", "0-700"]
            self.assertEqual(h(rep), h_rec)               # відтворення застосовує записане зерно
            def variant(name, fix):
                path = os.path.join(tmp, name)
                with open(path, "w") as f:
                    f.write("\n".join(fix(ln) for ln in lines) + "\n")
                return h([EXE, n, "--quiet", "--restart-at", "400", "--replay", path, "--hash", "0-700"])
            h_other = variant("o.rec", lambda ln: "R %s 12345" % ln.split()[1] if ln.startswith("R ") else ln)
            self.assertNotEqual(h_other, h_rec)           # інше зерно в R — інший стан після рестарту
            h_v2 = variant("v2.rec", lambda ln: ln.replace("HMREC 22", "HMREC 2", 1))
            self.assertNotEqual(h_v2, h_rec)              # версія 2: без перезасівання
            self.assertNotEqual(h_v2, h_other)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)

    def test_collision_line_matches_runner_reference(self):
        # collision_line — раннер GM 7.0 (docs/GM7_RUNNER.md, розділ 8): 0x4ae540 (відмова за bbox, обрізання відрізка
        # по bbox у дробових, Round кінців) і 0x4a6f80 (x1 = x2 або y1 = y2 — як прямокутник; інакше обхід по довшій осі
        # лише в межах bbox інстансу, друга координата — дробова точка на відрізку). Еталон нижче — незалежна
        # реалізація цього опису з емуляцією float32 (PC-збірка рахує у float) і маскою з альфа-каналу кадру.
        import json
        import struct
        from PIL import Image

        def f32(x):
            return struct.unpack("f", struct.pack("f", x))[0]

        r = subprocess.run([EXE, "1", "--quiet", "--selftest"], cwd=ROOT, capture_output=True, text=True, timeout=60)
        with open(os.path.join(ROOT, "build", "extracted", "sprites.json")) as f:
            sprites = {s["name"]: s for s in json.load(f)}
        insts = {int(m[0]): m for m in re.findall(r"selftest line_inst (\d) (\w+) (-?\d+) (-?\d+) (-?\d+) (-?\d+) "
                                                    r"(-?\d+) (-?\d+) (-?\d+) (-?\d+)", r.stdout)}
        lines = re.findall(r"selftest line (\d) (-?\d+) (-?\d+) (-?\d+) (-?\d+) (\d) (\d)", r.stdout)
        self.assertEqual((len(insts), len(lines)), (2, 600), r.stdout[-500:])
        masks = {}

        def check(q, v):
            _, name, ix, iy, bl, bt, br, bb, idx10, xs100 = insts[q]
            ix, iy, bl, bt, br, bb = map(int, (ix, iy, bl, bt, br, bb))
            sp = sprites[name]
            frame = (int(idx10) // 10) % len(sp["frames"])
            xs, ys = f32(int(xs100) / 100), 1.0
            if (name, frame) not in masks:
                masks[(name, frame)] = Image.open(os.path.join(ROOT, "build", "extracted", "sprites", sp["dir"],
                                                               f"{frame}.png")).convert("RGBA").getchannel("A").load()
            alpha = masks[(name, frame)]

            def mask(px, py):   # кут 0: sin = 0, cos = 1 точно
                mx = math.floor(f32(f32(f32(px - ix) / xs) + sp["xorig"]))
                my = math.floor(f32(f32(f32(py - iy) / ys) + sp["yorig"]))
                return (sp["bbox_left"] <= mx <= sp["bbox_right"] and sp["bbox_top"] <= my <= sp["bbox_bottom"]
                        and alpha[mx, my] > 0)

            x1, y1, x2, y2 = (f32(a / 4) for a in v)
            L, T, R1, B1 = float(bl), float(bt), float(br + 1), float(bb + 1)
            if R1 <= min(x1, x2) or L > max(x1, x2) or B1 <= min(y1, y2) or T > max(y1, y2):
                return 0, 0
            if x2 < x1:
                x1, y1, x2, y2 = x2, y2, x1, y1
            if L > x1:
                y1 = f32(f32(f32(f32(L - x1) * f32(y2 - y1)) / f32(x2 - x1)) + y1)
                x1 = L
            if R1 < x2:
                y2 = f32(f32(f32(f32(R1 - x2) * f32(y2 - y1)) / f32(x2 - x1)) + y2)
                x2 = R1
            if (T > y1 and T > y2) or (y1 >= B1 and y2 >= B1):
                return 0, 0
            X1, Y1, X2, Y2 = (int(round(a)) for a in (x1, y1, x2, y2))   # round — до парного, як gm_round
            if X1 == X2 or Y1 == Y2:
                lx, rx, ty, by = max(min(X1, X2), bl), min(max(X1, X2), br), max(min(Y1, Y2), bt), min(max(Y1, Y2), bb)
                return int(any(mask(px, py) for py in range(ty, by + 1) for px in range(lx, rx + 1))), 1
            if abs(X2 - X1) >= abs(Y2 - Y1):
                if X2 < X1:
                    X1, Y1, X2, Y2 = X2, Y2, X1, Y1
                slope = f32(float(Y2 - Y1) / float(X2 - X1))
                pts = ((p, f32(f32((p - X1) * slope) + Y1)) for p in range(max(X1, bl), min(X2, br) + 1))
            else:
                if Y2 < Y1:
                    X1, Y1, X2, Y2 = X2, Y2, X1, Y1
                slope = f32(float(X2 - X1) / float(Y2 - Y1))
                pts = ((f32(f32((p - Y1) * slope) + X1), p) for p in range(max(Y1, bt), min(Y2, bb) + 1))
            return int(any(mask(px, py) for px, py in pts)), 1

        import math
        bad = []
        for q, a, b, c, d, hp, hb in lines:
            want = check(int(q), (int(a), int(b), int(c), int(d)))
            if want != (int(hp), int(hb)):
                bad.append((q, a, b, c, d, hp, hb, want))
        self.assertEqual(bad, [])
        hits = sum(int(m[5]) for m in lines)
        self.assertTrue(50 < hits < 550, hits)   # вибірка змішана: є і влучання, і промахи
        self.assertIn("selftest line_misc: -4 notme=-4 self=1", r.stdout)

    def test_move_bounce_matches_runner_reference(self):
        # move_bounce_solid — раннер 0x4d8288 (docs/GM7_RUNNER.md, розділ 8): у зайнятій позиції — назад у
        # (xprevious, yprevious); далі xb = зайнято(x+h, y), yb = зайнято(x, y+v), d = зайнято(x+h, y+v);
        # xb і yb або (ні xb, ні yb, але d) — обернути обидві швидкості; інакше лише h (xb) або лише v (yb).
        # Обидва інстанси — objWallHeavyV (маска — непрозорий прямокутник), тож «зайнято» = перетин bbox.
        r = subprocess.run([EXE, "1", "--quiet", "--selftest"], cwd=ROOT, capture_output=True, text=True, timeout=60)
        wall = tuple(map(int, re.search(r"selftest bounce_wall (-?\d+) (-?\d+) (-?\d+) (-?\d+)", r.stdout).groups()))
        dl, dt, dr, db = map(int, re.search(r"selftest bounce_mask (-?\d+) (-?\d+) (-?\d+) (-?\d+)", r.stdout).groups())
        cases = re.findall(r"selftest bounce (\d) (-?\d+) (-?\d+) (-?\d+) (-?\d+) (-?\d+) (-?\d+) -> "
                           r"(-?\d+) (-?\d+) (-?\d+) (-?\d+)", r.stdout)
        self.assertEqual(len(cases), 6)

        def occupied(x, y):
            l, t, rr, b = x + dl, y + dt, x + dr, y + db
            return not (rr < wall[0] or wall[2] < l or b < wall[1] or wall[3] < t)

        kinds = []
        for k, x, y, px, py, h, v, ox, oy, oh, ov in cases:
            x, y, px, py, h, v = map(int, (x, y, px, py, h, v))
            if occupied(x, y):
                x, y = px, py
            xb, yb, d = occupied(x + h, y), occupied(x, y + v), occupied(x + h, y + v)
            if (xb and yb) or (not xb and not yb and d):
                h, v = -h, -v
            elif xb:
                h = -h
            elif yb:
                v = -v
            self.assertEqual((x, y, h, v), tuple(map(int, (ox, oy, oh, ov))), f"case {k}")
            kinds.append((xb, yb, d))
        # покрито: удар збоку, згори, у кут (лише діагональ), повз кут, зсередини, без зіткнення
        self.assertEqual(kinds, [(True, False, True), (False, True, True), (False, False, True),
                                 (False, False, False), (True, False, True), (False, False, False)])

    # R1.8.6: ворога в метро добивають правим курком (scrXboxBashKill: gettrigger_r() > 100, натискання — фронтом)
    METRO_KILL = "LY=32767@400-470," + ",".join(f"RT=255@{f}-{f + 6}" for f in range(480, 760, 14))

    def test_persistent_room_keeps_state(self):
        # persistent-кімната (OpenGMK load_room): при виході стан зберігається, при поверненні відновлюється без
        # створення інстансів, Create і коду кімнати. Метро: ворога вбито (objDeadBody), спуск і повернення —
        # тіло на місці з тим самим id, вбитий objEnemyIdleSmoke не створюється знову.
        def run(dump):
            return subprocess.run([EXE, "952", "--quiet", "--autoA", "20", "--goto", "340:rmTrainstationEntrance",
                                   "--press", self.METRO_KILL, "--carry", "600:rmTrainstationDownstairs",
                                   "--carry", "760:rmTrainstationEntrance", "--dump", str(dump)],
                                  cwd=ROOT, capture_output=True, text=True, timeout=120).stdout
        before, after = run(590), run(950)
        self.assertIn("runtime errors 0", after)
        rooms = re.findall(r"\[pc\] frame (\d+): room \d+ (\w+)", after)
        self.assertEqual([x[1] for x in rooms[-3:]], ["rmTrainstationEntrance", "rmTrainstationDownstairs",
                                                       "rmTrainstationEntrance"])
        body = [re.findall(r"objDeadBody\s+x1\s+first id=(\d+) at \((\d+),(\d+)\)", out) for out in (before, after)]
        self.assertEqual(len(body[0]), 1, before[-1500:])
        self.assertEqual(body[0], body[1])
        self.assertNotIn("objEnemyIdleSmoke", before.split("[dump]")[1])
        self.assertNotIn("objEnemyIdleSmoke", after.split("[dump]")[1])

    REALLOC_SHIM = r"""
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdlib.h>
void *realloc(void *p, size_t n) {   /* відмова HM_FAIL_NTH-го realloc(NULL, 4096): перший блок знімка (bput) */
    static void *(*real)(void *, size_t);
    static int k;
    const char *e = getenv("HM_FAIL_NTH");
    if (!real) real = (void *(*)(void *, size_t))dlsym(RTLD_NEXT, "realloc");
    if (!p && n == 4096 && e && ++k == atoi(e)) return 0;
    return real(p, n);
}
"""

    def test_persistent_room_saved_after_failed_alloc(self):
        # одна відмова пам'яті на виході з persistent-кімнати — одна помилка: наступний вихід кімнату вже зберігає
        # (stored_free не скидав bad, коли знімок не дістав і першого блоку)
        with tempfile.TemporaryDirectory(prefix="hm_shim_") as tmp:
            src, so = os.path.join(tmp, "shim.c"), os.path.join(tmp, "shim.so")
            with open(src, "w") as f:
                f.write(self.REALLOC_SHIM)
            r = subprocess.run(["gcc", "-shared", "-fPIC", "-o", so, src, "-ldl"], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            hits = 0
            for nth in range(3, 14):   # серед них і знімки кімнат, і game_save
                out = subprocess.run([EXE, "1100", "--quiet", "--autoA", "20", "--goto", "340:rmTrainstationEntrance",
                                      "--press", self.METRO_KILL, "--carry", "600:rmTrainstationDownstairs",
                                      "--carry", "760:rmTrainstationEntrance", "--carry", "900:rmTrainstationDownstairs",
                                      "--carry", "1000:rmTrainstationEntrance"], cwd=ROOT, capture_output=True, text=True,
                                     timeout=120, env={**os.environ, "HM_FAIL_NTH": str(nth), "LD_PRELOAD": so})
                text = out.stdout + out.stderr
                self.assertIn("alloc failures: 1 ", text)
                n = text.count("persistent room: out of memory")
                self.assertLessEqual(n, 1, f"відмова {nth}: {text[-800:]}")
                hits += n
            self.assertGreaterEqual(hits, 2)   # відмови справді влучали у знімки кімнат

    def test_game_save_load_restores_state(self):
        # game_save перед кадром 700 (нижній поверх, верхній — у збережених кімнатах), далі повернення нагору й
        # game_load на кадрі 900: хеш повного стану після завантаження = у момент збереження (зерно генератора —
        # на момент збереження: генератор GM 7.0 у знімок не входить, docs/GM7_RUNNER.md, розділ 9)
        r = subprocess.run([EXE, "1000", "--quiet", "--autoA", "20", "--goto", "340:rmTrainstationEntrance",
                            "--press", self.METRO_KILL, "--carry", "600:rmTrainstationDownstairs", "--save-at", "700",
                            "--carry", "760:rmTrainstationEntrance", "--load-at", "900"],
                           cwd=ROOT, capture_output=True, text=True, timeout=120)
        save = re.search(r"game_save frame 700 room (\w+): state-hash (\w+)", r.stdout)
        load = re.search(r"game_load frame 900 room (\w+): state-hash (\w+)", r.stdout)
        self.assertTrue(save and load, r.stdout[-800:])
        self.assertEqual(save.groups(), ("rmTrainstationDownstairs", load.group(2)))
        self.assertEqual(load.group(1), "rmTrainstationDownstairs")
        self.assertIn("runtime errors 0", r.stdout)

    def test_death_restart_uses_game_load(self):
        # Рестарт рівня — код гри: objMaskMenu на вході робить game_save(tempsave.sav), після смерті objEffector —
        # game_load. rmMansionEntrance з ходою вгору: гравець гине (objPlayerDead) і після рестарту знову на старті
        # (236, 520) і йде вгору; помилок рантайму немає.
        r = subprocess.run([EXE, "560", "--quiet", "--autoA", "20", "--goto", "340:rmMansionEntrance",
                            "--press", "LY=32767@400-700", "--trace", "objPlayer", "--trace-frames", "480-559"],
                           cwd=ROOT, capture_output=True, text=True, timeout=120)
        self.assertIn("runtime errors 0", r.stdout)
        rows = [(int(f), float(y), o) for f, y, o in
                re.findall(r"\[trace\] f=(\d+) objPlayer x=[\d.]+ y=([\d.]+) .* obj=(\w+)", r.stdout)]
        frames = [f for f, _, _ in rows]
        gap = [f for f in range(480, 560) if f not in frames]     # гравець мертвий (objPlayerDead — не objPlayer)
        self.assertTrue(gap, "player never died")
        after = [y for f, y, o in rows if f > max(gap)]
        self.assertTrue(after and after[0] > 500, rows[-5:])      # після game_load — біля старту (y = 520)
        self.assertLess(after[-1], after[0])                       # і знову йде вгору

    def test_screen_refresh_and_sleep(self):
        # R1.8.7 (docs/GM7_RUNNER.md, розділ 10): objEffectorHouse у Create rmSequence1 викликає scrShowDate — 100
        # ітерацій «малювання; sleep(1000/60); screen_refresh()» поза кадром: 100 показів через платформу, sleep —
        # round(1000/60 · 1000) = 16667 мкс кожен. У rmMCBar scrShowDate дату не показує (гілка nothing=1).
        def run(room):
            r = subprocess.run([EXE, "345", "--quiet", "--autoA", "20", "--goto", f"340:{room}"],
                               cwd=ROOT, capture_output=True, text=True, timeout=120)
            m = re.search(r"\[pc\] screen_refresh: (\d+) presents, sleep (\d+) us", r.stdout)
            self.assertTrue(m, r.stdout[-800:])
            self.assertIn("runtime errors 0", r.stdout)
            return int(m.group(1)), int(m.group(2))
        self.assertEqual(run("rmSequence1"), (100, 100 * 16667))
        self.assertEqual(run("rmMCBar"), (0, 0))

    def test_paths_selftest(self):
        # Раннер GM 7.0 (docs/GM7_RUNNER.md, розділи 4 і 7):
        # - 1 порожній слот ресурсу шляху → перший path_add дає 1 (лічильник до збільшення, 0x4abeec);
        # - path_position обмежується 0…1 при записі (0x4acb90);
        # - mp_grid_path: координати Round (2.5→2, 3.5→4, 40.5→40); сітка 4×4 по 16, старт (0,0), ціль (2,2), діагоналі
        #   вільні → центр (1,1) = (24,24); довжина √(22²+20²) + √(16²+16²) = 29.732 + 22.627 = 52.359;
        # - path_start абсолютний переносить у першу точку (2,4); крок 2: (2,4) + 2·(22,20)/29.732 = (3.480, 5.345);
        #   hspeed = dx, vspeed = dy (direction = 360 − atan(20/22) = 317.7°), потім speed = 0 → hspeed 0;
        # - кінець: 26·2 < 52.359 ≤ 27·2 → 27 кроків, endaction 0 → path_index −1, позиція 1, (40,40);
        # - відносний path_start: прив'язка до поточної позиції (40,40) + (1.480, 1.345);
        # - path_end змінює лише path_index (0x55cc00 → 0x4ad8ec з шляхом −1): позиція й path_speed лишаються;
        # - path_exists(0) = 0 (порожній слот), path_get_length неіснуючого = −1;
        # - mp_grid_path з неіснуючим шляхом — помилка «Trying to assign to a non-existing path.», результат 0.
        r = subprocess.run([EXE, "1", "--quiet", "--selftest"], cwd=ROOT, capture_output=True, text=True, timeout=60)
        lines = [ln for ln in r.stdout.splitlines() if ln.startswith(("selftest path", "selftest mp_grid"))]
        self.assertEqual(lines, ["selftest path_add: 1",
                                 "selftest path_position clamp: 1000 0",
                                 "selftest mp_grid_path: 1 n=3 2,4 24,24 40,40 len=52359",
                                 "selftest path_start: idx=1 x=2 y=4 pos=0 spd=2",
                                 "selftest path step1: x=3479 y=5345 dir=3177 speed=0 h=0 ev=0",
                                 "selftest path end: steps=27 idx=-1 pos=1000 x=40000 y=40000",
                                 "selftest path relative: idx=1 x=41479 y=41345",
                                 "selftest path_end: idx=-1 pos=38 spd=2",
                                 "selftest path_exists: 0 1 len99=-1",
                                 "selftest mp_grid_path nopath: 0 errors=1"], r.stdout + r.stderr)
        self.assertIn("Trying to assign to a non-existing path.", r.stderr)

    def test_enemy_follows_grid_path(self):
        # rmEurogamer: гравець іде вгору, objEnemyMelee помічає його й переслідує за mp_grid_path (scrChasePlayer:
        # path_start(path,2,0,1)). Знайдено ключем --path-stat. На шляху: крок за кадр ≤ 2 пікселі (на зламі ламаної —
        # менше), на прямих відрізках рівно 2, вузли — центри комірок 16×16 (x або y ≡ 8 mod 16 на осьових відрізках).
        r = subprocess.run([EXE, "1300", "--quiet", "--autoA", "20", "--goto", "340:rmEurogamer",
                            "--press", "LY=32767@400-700", "--path-stat", "--trace", "objEnemyMelee",
                            "--trace-frames", "430-760"], cwd=ROOT, capture_output=True, text=True, timeout=120)
        self.assertIn("runtime errors 0", r.stdout)
        m = re.search(r"path-stat: frames on path (\d+)", r.stdout)
        self.assertTrue(m and int(m.group(1)) > 100, r.stdout[-500:])
        rows = [(int(f), float(x), float(y), int(p), int(pp)) for f, x, y, p, pp in
                re.findall(r"\[trace\] f=(\d+) objEnemyMelee x=([\d.]+) y=([\d.]+) spr=\d+ img=\d+ path=(-?\d+) "
                           r"ppos=(-?\d+)", r.stdout)]
        steps, restarts = [], 0
        for a, b in zip(rows, rows[1:]):
            if a[3] < 0 or b[3] < 0:
                continue
            ax, ay = a[1], a[2]
            if b[4] < a[4]:
                # гра перебудувала шлях (path_end + mp_grid_path + path_start(...,1)): перша точка — Round(x), Round(y),
                # абсолютний path_start переносить туди, тож крок рахується від округленої позиції
                ax, ay = float(round(ax)), float(round(ay))
                restarts += 1
            steps.append(((b[1] - ax) ** 2 + (b[2] - ay) ** 2) ** 0.5)
        self.assertGreater(len(steps), 100)
        self.assertGreater(restarts, 0)
        self.assertTrue(all(s <= 2.002 for s in steps), max(steps))
        self.assertGreater(sum(abs(s - 2) < 0.002 for s in steps), 0.9 * len(steps))
        axis = [r_ for r_ in rows if r_[3] >= 0 and (abs(r_[1] % 16 - 8) < 0.002 or abs(r_[2] % 16 - 8) < 0.002)]
        self.assertGreater(len(axis), 50)


if __name__ == "__main__":
    unittest.main()


@unittest.skipUnless(os.path.isfile(EXE) and os.path.isfile(os.path.join(ROOT, "build", "game", "gm_data.c")),
                     "build/pc/hm_headless або build/game відсутні")
class TestUpdatedAnalogMove(unittest.TestCase):
    """Розкладка PS (Updated): швидкість від нахилу (реверс HotlineGL.exe): |v| = нахил · myspeed / 32768 за круглою
    мертвою зоною 12000; у мертвій зоні поза порогом гальмування (|Y| 10000) швидкість не змінюється; хрестовина —
    розгін 0.5. rmAlley, вниз по проходу від машини (myspeed 3)."""

    def steps(self, press):
        r = subprocess.run([EXE, "400", "--quiet", "--layout", "ps", "--goto", "340:rmAlley", "--press", press,
                            "--trace", "objPlayerMouse", "--trace-frames", "385-395"],
                           cwd=ROOT, capture_output=True, text=True, timeout=120)
        ys = [int(x.split(" y=")[1].split()[0].replace(".", "")) for x in r.stdout.splitlines() if x.startswith("[trace]")]
        return [b - a for a, b in zip(ys, ys[1:])]   # тисячні пікселя за кадр

    def test_tilt(self):
        self.assertEqual(set(self.steps("LY=-16384@380-400")), {1500})
        self.assertTrue(all(abs(d - 1190) <= 1 for d in self.steps("LY=-13000@380-400")))   # 13000/32768·3
        self.assertEqual(set(self.steps("LY=-11000@380-400")), {0})                          # мертва зона
        d = self.steps("DOWN@388-400")
        k = next(i for i, x in enumerate(d) if x)   # натискання діє з наступного кадру
        self.assertEqual(d[k:k + 4], [500, 1000, 1500, 2000])                                # розгін 0.5 за кадр

    def test_exe_layout_digital(self):
        r = subprocess.run([EXE, "400", "--quiet", "--goto", "340:rmAlley", "--press", "LY=-16384@380-400",
                            "--trace", "objPlayerMouse", "--trace-frames", "385-395"],
                           cwd=ROOT, capture_output=True, text=True, timeout=120)
        ys = [int(x.split(" y=")[1].split()[0].replace(".", "")) for x in r.stdout.splitlines() if x.startswith("[trace]")]
        self.assertEqual({b - a for a, b in zip(ys, ys[1:])}, {3000})   # exe: поріг 10000 → розгін до myspeed
