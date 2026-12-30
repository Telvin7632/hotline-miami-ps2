"""Меню паузи: Restart режиму Updated (D-73), SELECT (D-71), кадр під меню (D-82).

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_pause_menu.py" -v

Restart — реверс HotlineGL.exe (docs/UPDATED_PORT.md, «Restart у меню паузи»): пункт 2 між Puzzle і Quit, одразу веде в
кімнату, де було меню маски; рахунок, збережені кімнати рівня й маска скинуті. Запуск — справжній код гри.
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

from gmlc import updated  # noqa: E402
from gmlc.parser import parse  # noqa: E402

EX = os.path.join(ROOT, "build", "extracted")
EXE = os.path.join(ROOT, "build", "pc", "hm_headless")
with open(os.path.join(ROOT, "tools", "scenarios", "metro_kill_ps.txt"), encoding="utf-8") as _f:
    METRO = _f.read().strip()


def _load():
    with open(os.path.join(EX, "objects.json"), encoding="utf-8") as f:
        objects = json.load(f)
    src = {}
    for n in updated.PAUSE_SCRIPTS:
        with open(os.path.join(EX, "scripts", n + ".gml"), encoding="utf-8") as f:
            src[n] = f.read()
    rooms = [{"name": n, "creation_code": "global.done=0"} for n in updated.RESTART_ROOMS + ("rmAlley",)]
    return src, objects, rooms


@unittest.skipUnless(os.path.isdir(EX), "build/extracted відсутній")
class TestPauseOverlay(unittest.TestCase):
    def test_structure(self):
        src, objects, rooms = _load()
        updated.apply_pause(src, objects, rooms)
        for s in src.values():
            parse(s)
        code = {(o["name"], e["name"]): e["actions"][0]["args"][0] for o in objects for e in o["events"]
                if (o["name"], e["name"]) in updated.PAUSE_EVENTS}
        for c in code.values():
            parse(c)
        self.assertEqual(code["objPause", "Step"].count("hm_restart_go()"), 1)
        self.assertTrue(code["objMaskMenu", "Create"].rstrip().endswith("hm_restart_room(1)\nif hm_pause_items()=4 presstart=1"))
        self.assertEqual([r["name"] for r in rooms if "hm_restart_room(1)" in r["creation_code"]], list(updated.RESTART_ROOMS))

    def test_anchor_mismatch_fails(self):
        src, objects, rooms = _load()
        src["scrXboxPauseUp"] = src["scrXboxPauseUp"].replace("select=2", "select=3", 1)
        with self.assertRaises(updated.UpdatedError):
            updated.apply_pause(src, objects, rooms)
        src, objects, rooms = _load()
        with self.assertRaises(updated.UpdatedError):
            updated.apply_pause(src, objects, rooms[1:])


@unittest.skipUnless(os.path.isfile(EXE) and os.path.isfile(os.path.join(ROOT, "build", "game", "gm_data.c")),
                     "build/pc/hm_headless або build/game відсутні")
class TestPauseMenu(unittest.TestCase):
    def play(self, frames, press, *extra, layout="ps", room="rmTrainstationEntrance"):
        r = subprocess.run([EXE, str(frames), "--quiet", "--layout", layout, "--goto", "340:" + room, "--press", press, *extra],
                           cwd=ROOT, capture_output=True, text=True, timeout=120)
        rooms = [(int(f), n, int(c)) for f, n, c in re.findall(r"\[pc\] frame (\d+): room \d+ (\w+), instances (\d+)", r.stdout)]
        return r.stdout, [x for x in rooms if x[0] > 340]

    def test_restart_returns_to_mask_menu(self):
        press = METRO + ",START@800,DOWN@860,A@900"
        out, rooms = self.play(950, press, "--dump", "905")
        self.assertEqual([r[1] for r in rooms], ["rmTrainstationEntrance", "rmPause", "rmTrainstationEntrance"])
        self.assertEqual(rooms[0][2], rooms[2][2])   # кімната створена заново, а не відновлена збережена
        self.assertIn("runtime errors 0", out)
        self.assertRegex(out, r"objMaskMenu\s+x1")
        g = dict(re.findall(r"global\.(\w+) = (-?[\d.]+)", out))
        self.assertEqual([float(g[k]) for k in ("myscore", "kills", "maskon", "maskindex")], [0, 0, 0, 0])
        before, _ = self.play(800, press, "--dump", "799")   # до паузи рахунок був
        self.assertGreater(float(dict(re.findall(r"global\.(\w+) = (-?[\d.]+)", before))["myscore"]), 0)

    def test_held_button_does_not_pick_mask(self):   # × тримають 20 кадрів: меню маски чекає відпускання
        press = METRO + ",START@800,DOWN@860,A@900-920"
        self.assertIn("global.maskon = 0", self.play(950, press, "--dump", "945")[0])
        self.assertIn("global.maskon = 1", self.play(990, press + ",A@940-944", "--dump", "985")[0])   # нове натискання — вибір

    def test_restart_from_next_room_of_level(self):
        press = ",".join(METRO.split(",")[:30]) + ",START@800,DOWN@860,A@900"
        out, rooms = self.play(950, press, "--carry", "560:rmTrainstationDownstairs")
        self.assertEqual([r[1] for r in rooms],
                         ["rmTrainstationEntrance", "rmTrainstationDownstairs", "rmPause", "rmTrainstationEntrance"])
        self.assertEqual(rooms[0][2], rooms[3][2])
        self.assertIn("runtime errors 0", out)

    def test_quit_and_resume(self):
        _, rooms = self.play(1100, METRO + ",START@800,DOWN@860,DOWN@880,A@900")
        self.assertEqual([r[1] for r in rooms[1:3]], ["rmPause", "rmEnableSteam"])   # Quit — game_restart
        _, rooms = self.play(1000, METRO + ",START@800,DOWN@860,DOWN@880,DOWN@890,A@900")
        self.assertEqual([r[1] for r in rooms[1:]], ["rmPause", "rmTrainstationEntrance"])   # коло: знову Resume
        self.assertGreater(rooms[2][0], 915)                                                  # через згасання blacky, не одразу

    def test_unavailable_without_mask_menu(self):   # навчання: у порту кімнати немає — «вниз» веде на Quit
        _, rooms = self.play(1100, "START@600,DOWN@660,A@700", room="rmTutorial")
        self.assertEqual([r[1] for r in rooms if r[0] > 345][:2], ["rmPause", "rmEnableSteam"])

    def test_exe_layout_has_no_restart(self):
        press = METRO[:METRO.index(",LY=")] + ",BACK@800,LY=-32767@860-864,START@900"
        _, rooms = self.play(1100, press, layout="exe")
        self.assertEqual([r[1] for r in rooms[1:3]], ["rmPause", "rmEnableSteam"])

    def test_select_does_not_pause(self):
        _, rooms = self.play(900, METRO + ",BACK@800")
        self.assertEqual([r[1] for r in rooms], ["rmTrainstationEntrance"])

    def test_old_recording_keeps_three_items(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = os.path.join(tmp, "a.rec")
            self.play(1100, METRO + ",START@800,DOWN@860,A@900", "--record", p)
            with open(p, encoding="utf-8") as f:
                s = f.read()
            self.assertTrue(s.startswith("HMREC 22"))
            for ver, want in ((5, "rmTrainstationEntrance"), (4, "rmEnableSteam")):
                with open(p, "w", encoding="utf-8") as f:
                    f.write(f"HMREC {ver}" + s[len("HMREC 22"):])
                r = subprocess.run([EXE, "1100", "--quiet", "--layout", "ps", "--goto", "340:rmTrainstationEntrance", "--replay", p],
                                   cwd=ROOT, capture_output=True, text=True, timeout=120)
                names = re.findall(r"\[pc\] frame \d+: room \d+ (\w+)", r.stdout)
                self.assertEqual(names[names.index("rmPause") + 1], want, ver)


if __name__ == "__main__":
    unittest.main()
