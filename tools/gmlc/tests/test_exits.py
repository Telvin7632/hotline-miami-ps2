"""Кожен вихід гри й кінець кожного рівня (--leave, src/platform/pc/debug_carry.c): ворогів немає, гравець у виході, далі вирішує лише гра.

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_exits.py" -v

Механіки — як на консолі (--layout ps). У 1.0 тут не рушав жоден ліфт: правка з порту зачепила всі, а інші тести або грали за правилами exe,
або відправляли ліфт самі (--carry). Потрібні build/extracted і build/game.
"""

import os
import re
import shutil
import subprocess
import sys
import unittest
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

import all_rooms  # noqa: E402

FIRST = all_rooms.GOTO_FRAME + 300   # меню масок уже закрито
GAP = 420
# рівень закінчується не екраном очок (scrCarNextRoom, objMCBike)
AFTER_LEVEL = {"rmTrainstationEntrance": "rmAlley", "rmBuildingFloor1": "rmPhoneHomEntrance", "rmPhoneHomEntranceBiker": "rmMCSequence4",
               "rmJanitors": "rmBikeEnding"}


@unittest.skipUnless(shutil.which("gcc") and shutil.which("make") and os.path.isfile(os.path.join(ROOT, "build", "game", "gm_data.c")),
                     "gcc/make or build/game missing")
class TestExits(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        r = subprocess.run(["make", "-f", "Makefile.pc", "-j4", "build/pc/hm_headless"], cwd=ROOT, capture_output=True, text=True)
        if r.returncode:
            raise RuntimeError(r.stdout[-3000:] + r.stderr[-3000:])
        cls.names, cls.chains = all_rooms.room_names(), all_rooms.chains()

    def leave(self, chain, to):
        """→ (об'єкт-вихід, кімнати після виходу)"""
        at = FIRST + (len(chain) - 1) * GAP
        args = [all_rooms.EXE, str(at + GAP), "--quiet", "--layout", "ps", "--autoA", "20", "--goto", f"{all_rooms.GOTO_FRAME}:#{chain[0]}"]
        for k, r in enumerate(chain[1:]):
            args += ["--carry", f"{FIRST + k * GAP}:#{r}"]
        p = subprocess.run([*args, "--leave", f"{at}:{to}"], cwd=ROOT, capture_output=True, text=True, timeout=300)
        self.assertEqual(p.returncode, 0, p.stderr[-500:])
        seen = [(int(f), int(i)) for f, i in re.findall(r"\[pc\] frame (\d+): room (\d+) ", p.stdout)]
        return re.findall(r"\[pc\] leave via (.+)", p.stdout), [self.names[i] for f, i in seen if f > at]

    def all(self, jobs):
        with ThreadPoolExecutor(8) as ex:
            return list(ex.map(lambda j: self.leave(*j), jobs))

    def test_every_exit(self):
        _, exits, _ = all_rooms.room_graph()
        edges = sorted({(r, t, o) for r, l in exits.items() for t, o in l})
        edges = [e for e in edges if self.names[e[0]] != "rmHospitalCutscene"]   # сцена без гравця: ліфт відправляє її сценарій
        self.assertEqual((len(edges), sum(o == "objElevator" for _, _, o in edges)), (87, 13))
        bad = [(self.names[r], self.names[t], via, seen) for (r, t, o), (via, seen) in zip(edges, self.all([(self.chains[r], f"#{t}") for r, t, _ in edges]))
               if via != [o] or seen[:1] != [self.names[t]]]
        self.assertEqual(bad, [])

    def test_every_level_ends(self):
        objs = {o["index"]: o["name"] for o in all_rooms.load("objects.json")}
        meta = {r["index"]: r for r in all_rooms.load("rooms.json")["rooms"]}
        has = {r: {objs[i["object"]] for i in all_rooms.load(f"rooms/{meta[r]['file']}")["instances"]} for r in self.chains}
        rooms = [r for r in sorted(has) if has[r] & {"objPlayerCarEnter", "objMCBike"} and self.names[r] != "rmMCBar"]   # бар — сцена без гравця
        self.assertEqual(len(rooms), 53)
        for r, (via, seen) in zip(rooms, self.all([(self.chains[r], "@car") for r in rooms])):
            name = self.names[r]
            home = "rmMCChapter" if name.startswith("rmMC") else "rmInterlude"
            level = has[r] & {"objPlayerMouse", "objPlayerBiker"}
            self.assertEqual(seen[:1], [AFTER_LEVEL.get(name, "rmScore" if level else home)], (name, via))


if __name__ == "__main__":
    unittest.main()
