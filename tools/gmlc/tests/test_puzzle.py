"""Puzzle (меню паузи): літери на рівнях, складання фрази геймпадом, розкладка комірок на обрізаному екрані (D-80).

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_puzzle.py" -v

Фразу складає справжній код гри зі сценарним вводом: курсор objPuzzle рухається на ±3 за кадр, × (у розкладці PS поза боєм —
тригер exe) бере й кладе літеру. Літера k (scrCreateLetters) іде в комірку k (objPuzzle Create): номери цілей однакові.
hm_headless — екран без обрізання (один рядок, як в exe), hm_gssim --mode 3 / 4 — 240p / 480i «ціле 2×» (два рядки).
"""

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

EX = os.path.join(ROOT, "build", "extracted")
EXE = os.path.join(ROOT, "build", "pc", "hm_headless")
SIM = os.path.join(ROOT, "build", "pc", "hm_gssim")
GAME = os.path.join(ROOT, "build", "game", "gm_data.c")
START = ",".join(f"A@{f}" for f in range(20, 381, 20))      # меню й маска (як metro_kill_ps.txt)
OPEN = START + ",START@600-603,DOWN@640-643,A@660-663"      # пауза → Puzzle
FIRST = 700                                                  # перший кадр складання
CURSOR = (200, 127)                                          # objPuzzle Create: mousex, mousey
VISIBLE = (40, 360)                                          # видимі стовпці світу 400 на обрізаному екрані


def save_text(done=0):
    """saves.dat (scrSaveUnlocked): усі маски, рівні й літери відкриті."""
    return "\r\n".join(["1" * 26, "1" * 20, "0" * 16, "1" * 16, "0"] + ["0"] * 40 + [str(done)]).encode()


def objects(out, name, first=660):
    return [(int(f), s, int(x), int(y)) for f, s, x, y in
            re.findall(r"\[obj\] f=(\d+) ([+-])" + name + r" id=\d+ x=(-?\d+) y=(-?\d+)", out) if int(f) >= first]


def solve(letters, sockets):
    """→ (сценарій вводу, кадр кінця). Під курсором гра бере останню з накладених літер, тож щоразу — перша, яку не закриває пізніша.
    Саме перші, а не остання: зі спільною для всіх літер check (globalvar, до 2026-12-21) лягала в комірку лише остання."""
    f, (cx, cy), press = FIRST, CURSOR, []

    def go(tx, ty):
        nonlocal f, cx, cy
        nx, ny = round((tx - cx) / 3), round((ty - cy) / 3)
        if nx:
            press.append(f"LX={32767 if nx > 0 else -32767}@{f}-{f + abs(nx)}")
        if ny:
            press.append(f"LY={-32767 if ny > 0 else 32767}@{f}-{f + abs(ny)}")
        cx, cy, f = cx + 3 * nx, cy + 3 * ny, f + max(abs(nx), abs(ny)) + 1

    left = list(range(len(letters)))
    while left:   # 18 = половина літери (11) + половина курсора (6) + крок
        k = next(k for k in left if not any(j > k and abs(letters[j][0] - letters[k][0]) < 18 and abs(letters[j][1] - letters[k][1]) < 18
                                            for j in left))
        left.remove(k)
        (lx, ly), (sx, sy) = letters[k], sockets[k]
        go(lx, ly)
        a = f
        f += 2
        go(sx, sy)
        press.append(f"A@{a}-{f}")
        f += 4
    return ",".join(press), f


@unittest.skipUnless(os.path.isdir(EX), "build/extracted відсутній")
class TestTokens(unittest.TestCase):
    def test_every_letter_lies_on_one_level(self):
        found = []
        for n in sorted(os.listdir(os.path.join(EX, "rooms"))):
            with open(os.path.join(EX, "rooms", n), encoding="utf-8") as f:
                for i in json.load(f).get("instances", []):
                    if (i.get("object_name") or i.get("object")) in ("objToken", 638):
                        found.append(int(re.search(r"letter=(\d+)", i["creation_code"]).group(1)))
        self.assertEqual(sorted(found), list(range(16)))


@unittest.skipUnless(os.path.isfile(GAME) and os.path.isfile(EXE), "build/pc/hm_headless або build/game відсутні")
class TestPuzzle(unittest.TestCase):
    def play(self, frames, press, exe=EXE, *extra):
        with tempfile.TemporaryDirectory() as t:
            p = os.path.join(t, "s.dat")
            with open(p, "wb") as f:
                f.write(save_text())
            r = subprocess.run([exe, str(frames), "--quiet", "--layout", "ps", "--goto", "340:rmTrainstationEntrance", "--save", p,
                                "--press", press, "--obj-log", "objLetter,objLetterSocket,objLetterDone,objPuzzle", *extra],
                               cwd=ROOT, capture_output=True, text=True, timeout=240)
            self.assertEqual(r.returncode, 0, r.stderr[-500:])
            with open(p, "rb") as f:
                return r.stdout, f.read()

    def check(self, exe, rows, *extra):
        out, _ = self.play(FIRST - 5, OPEN, exe, *extra)
        letters = [(x, y) for _, s, x, y in objects(out, "objLetter") if s == "+"]
        sockets = [(x, y) for _, s, x, y in objects(out, "objLetterSocket") if s == "+"]
        self.assertEqual((len(letters), len(sockets)), (16, 16))
        self.assertEqual((sockets[0], sockets[15]), ((30, 118), (370, 118)))      # як в exe: зсув — після створення
        if rows == 2:                                                             # hud_anchor.py: _PUZZLE
            sockets = [(x + 91, 104) if x < 200 else (x - 91, 136) for x, _ in sockets]
            letters = [(min(max(x, 52), 348), y) for x, y in letters]
            for x, _ in sockets + letters:
                self.assertTrue(VISIBLE[0] <= x - 10 and x + 10 <= VISIBLE[1], x)   # sprLetters — 20 пікселів
        press, end = solve(letters, sockets)
        out, saved = self.play(end + 80, f"{OPEN},{press},B@{end + 10}-{end + 13}", exe, *extra)
        done = [(x, y) for _, s, x, y in objects(out, "objLetterDone") if s == "+"]
        self.assertEqual(sorted(done), sorted(sockets))                           # кожна комірка — своєю літерою
        self.assertEqual(saved.split(b"\r\n")[45], b"1")                          # puzzledone записано
        self.assertEqual([s for _, s, _, _ in objects(out, "objPuzzle")], ["+", "-"])   # ○ — назад у паузу
        if exe == EXE:
            self.assertIn("runtime errors 0", out)

    def test_full_screen_one_row(self):
        self.check(EXE, 1)

    @unittest.skipUnless(os.path.isfile(SIM), "build/pc/hm_gssim відсутній")
    def test_480i_two_rows(self):
        self.check(SIM, 2, "--mode", "4", "--no-raster")

    @unittest.skipUnless(os.path.isfile(SIM), "build/pc/hm_gssim відсутній")
    def test_240p_two_rows(self):
        self.check(SIM, 2, "--mode", "3", "--no-raster")

    @unittest.skipUnless(os.path.isfile(SIM), "build/pc/hm_gssim відсутній")
    def test_whole_picture_mode_keeps_one_row(self):
        self.check(SIM, 1, "--mode", "0", "--no-raster")


if __name__ == "__main__":
    unittest.main()
