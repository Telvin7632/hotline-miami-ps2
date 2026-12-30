"""Пропуск розмов, снів і туторіалу утриманням × (розкладка PS), як в Updated: реверс HotlineGL.exe, docs/UPDATED_PORT.md, «Пропуск сцен».

Запуск — справжній код гри: python3 -I -m unittest discover -s tools/gmlc/tests -p test_hold_skip.py
"""

import os
import re
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
EXE = os.path.join(ROOT, "build", "pc", "hm_headless")


def run(frames, *args):
    r = subprocess.run([EXE, str(frames), *args], cwd=ROOT, capture_output=True, text=True, timeout=120)
    return r.stdout + r.stderr


def talks(out):
    return [(int(f), s) for f, s in re.findall(r"\[obj\] f=(\d+) ([+-])objPhoneConversation", out)]


def rooms(out):
    return [(int(f), n) for f, n in re.findall(r"\[pc\] frame (\d+): room \d+ (\w+)", out)]


@unittest.skipUnless(os.path.exists(EXE), "немає build/pc/hm_headless")
class HoldSkip(unittest.TestCase):
    BAR = ("--goto", "340:rmMCBar", "--obj-log", "objPhoneConversation", "--quiet")   # розмова починається сама, кадр 400

    def test_button_that_opened_the_talk_skips_it(self):
        """Порт 0x5be99a: presstart=1 у Create — × , затиснутий ще до розмови, рахується, 30 кадрів → кінець."""
        ps = talks(run(470, "--layout", "ps", *self.BAR, "--press", "A@380-460"))
        self.assertEqual(ps, [(400, "+"), (430, "-")])
        short = talks(run(470, "--layout", "ps", *self.BAR, "--press", "A@380-420"))   # відпустили раніше — розмова триває
        self.assertEqual(short, [(400, "+")])

    def test_old_recordings_keep_the_old_rule(self):
        with tempfile.TemporaryDirectory() as d:
            rec = os.path.join(d, "a.rec")
            run(470, "--layout", "ps", *self.BAR, "--press", "A@380-460", "--record", rec)
            with open(rec) as f:
                text = f.read()
            self.assertTrue(text.startswith("HMREC 22 "))
            old = os.path.join(d, "b.rec")
            with open(old, "w") as f:
                f.write(text.replace("HMREC 22", "HMREC 19", 1))
            self.assertEqual(talks(run(470, "--layout", "ps", *self.BAR, "--replay", rec)), [(400, "+"), (430, "-")])
            self.assertEqual(talks(run(470, "--layout", "ps", *self.BAR, "--replay", old)), [(400, "+")])

    def test_dreams_and_tutorial(self):
        """Порт 0x6170f0, 0x619df0: 30 кадрів утримання — і сцена згасає; у розкладці exe на геймпаді цього немає."""
        for room, after in (("rmDream1", "rmSequence1"), ("rmDream2", "rmSequence5"), ("rmDream3", "rmSequence9"), ("rmTutorial", "rmPart")):
            go = ("--goto", f"340:{room}")
            self.assertEqual([n for _, n in rooms(run(700, "--layout", "ps", *go, "--press", "A@600-635"))][-1], after, room)
            self.assertEqual([n for _, n in rooms(run(700, "--layout", "ps", *go, "--press", "A@600-620"))][-1], room)
            self.assertEqual([n for _, n in rooms(run(700, "--layout", "exe", *go, "--press", "A@600-635"))][-1], room)


if __name__ == "__main__":
    unittest.main()
