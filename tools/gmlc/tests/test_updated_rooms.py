"""Рівні порту (D-98): склад із копії гри (wad_rooms.json, updated_rooms.CODE) і те, що рантайм бере їх лише в новій грі."""

import json
import os
import re
import subprocess
import sys
import unittest
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from gmlc import updated_rooms  # noqa: E402

EX = os.path.join(ROOT, "build", "extracted")
EXE = os.path.join(ROOT, "build", "pc", "hm_headless")


def rooms():
    with open(os.path.join(EX, "ids.json"), encoding="utf-8") as f:
        ids = json.load(f)
    with open(os.path.join(EX, "rooms.json"), encoding="utf-8") as f:
        meta = json.load(f)["rooms"]
    defs = [None] * len(ids["rooms"])
    for r in meta:
        with open(os.path.join(EX, "rooms", r["file"]), encoding="utf-8") as f:
            defs[r["index"]] = json.load(f)
    return ids, defs


@unittest.skipUnless(os.path.isfile(os.path.join(EX, "wad_rooms.json")), "немає build/extracted/wad_rooms.json (extract_all --wad)")
class TestRooms(unittest.TestCase):
    def test_changes(self):
        ids, defs = rooms()
        got = {}
        for rm in updated_rooms.build(EX, defs):
            e = defs[rm["index"]]
            a, b = ({(ids["objects"][i["object"]], i["x"], i["y"]) for i in r["instances"]} for r in (e, rm))
            name = ids["rooms"][rm["index"]]
            got[name] = (sorted(a - b), sorted(b - a), rm["height"] - e["height"], len(rm["tiles"]) - len(e["tiles"]), len(rm["instances"]) - len(e["instances"]))
            self.assertEqual(rm["tiles"][:len(e["tiles"])], e["tiles"], name)   # спільний масив: плитки exe — на початку
            self.assertTrue(all(i["object"] < len(ids["objects"]) for i in rm["instances"]))
        self.assertEqual(got["rmAlley"], ([("objTrashbag", 464, 288), ("objTrashbag", 472, 288), ("objTrashbag", 472, 304)], [("objSecretMask", 368, 285)], 0, 0, -2))
        self.assertEqual(got["rmArcadeDownstairs"][3], 1)
        self.assertEqual([got[f"rmOffice{n}"][2] for n in ("Entrance", "Floor2", "Floor3")], [48, 48, 48])
        self.assertEqual(got["rmHouse4Left"][4], 7)
        self.assertEqual({n for n, *_ in got["rmEurogamer"][0]}, {"objAssassinsBreed", "objBallOfDuty"})
        self.assertEqual(len(got), 12)

    def test_creation_code(self):
        _, defs = rooms()
        upd = {rm["index"]: {i["id"]: i["creation_code"] for i in rm["instances"]} for rm in updated_rooms.build(EX, defs)}
        for (room, n), code in updated_rooms.CODE.items():
            self.assertEqual(upd[room][n], code)
            self.assertFalse([i for i in defs[room]["instances"] if i["id"] == n and i["creation_code"].strip()])   # в exe коду немає


@unittest.skipUnless(os.path.isfile(EXE), "немає build/pc/hm_headless (make -f Makefile.pc)")
class TestRuntime(unittest.TestCase):
    def dump(self, room, layout):
        out = subprocess.run([EXE, "330", "--quiet", "--layout", layout, "--goto", "320:" + room, "--dump", "325"], cwd=ROOT, capture_output=True, text=True, timeout=120).stdout
        self.assertIn("room " + room, out)   # стрибок повз меню: глобальних гри ще немає, тож помилки GML — як і на рівні exe
        return out

    def test_layout_selects_rooms(self):
        with ThreadPoolExecutor(4) as ex:
            ps, exe, ps2, exe2 = ex.map(lambda a: self.dump(*a), [("rmAlley", "ps"), ("rmAlley", "exe"), ("rmHouse4Left", "ps"), ("rmHouse4Left", "exe")])
        n = lambda s, o: int((re.findall(r"\b%s +x(\d+)" % o, s) or [0])[0])  # noqa: E731
        self.assertEqual((n(ps, "objSecretMask"), n(exe, "objSecretMask")), (1, 0))
        self.assertEqual(n(exe, "objTrashbag") - n(ps, "objTrashbag"), 3)
        self.assertEqual(n(ps2, "objGlassPanelH") - n(exe2, "objGlassPanelH"), 7)


if __name__ == "__main__":
    unittest.main()
