"""Досягнення (D-97): таблиця з копії гри, накладка (achievements.py) і src/gm/achieve.c у справжньому рушії (hm_gssim)."""

import json
import os
import re
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from gm7dec import steam_icons  # noqa: E402
from gmlc import achievements, overlay_assets  # noqa: E402

GSSIM = os.path.join(ROOT, "build", "pc", "hm_gssim")
EXTRACTED = os.path.join(ROOT, "build", "extracted")
IDS = [t[0] for t in achievements.TABLE]


@unittest.skipUnless(os.path.isfile(os.path.join(EXTRACTED, "scripts.json")), "немає build/extracted")
class TestTable(unittest.TestCase):
    def test_every_call_is_known(self):
        """Кожна назва й лічильник, які кличе GML, є в таблиці; і навпаки — крім «усіх інших»."""
        seen, stats = set(), set()
        for base in ("objects", "scripts"):
            for n in os.listdir(os.path.join(EXTRACTED, base)):
                with open(os.path.join(EXTRACTED, base, n), encoding="utf-8") as f:
                    s = re.sub(r"(?m)^\s*//.*$", "", f.read())
                seen |= set(re.findall(r'SteamSetAchievement\("(\w+)"\)', s))
                stats |= set(re.findall(r'SteamIncStat\("(\w+)"', s))
        counted = {t[0] for t in achievements.TABLE if t[2]}
        self.assertEqual(seen, set(IDS) - counted - {achievements.ALL})
        self.assertEqual(stats, {t[2] for t in achievements.TABLE if t[2]})
        self.assertEqual(len(set(IDS)), 35)

    @unittest.skipUnless(os.path.isfile(os.path.join(EXTRACTED, "wad_strings_en.json")), "немає рядків порту")
    def test_texts(self):
        rows = {r[0]: r for r in achievements.table(EXTRACTED)}
        self.assertEqual(len({r[1] for r in rows.values()}), 35)          # назви різні — рядки не зсунуто
        self.assertTrue(all(r[2] for r in rows.values()))
        for name, word, limit in (("ACH_DOGLOVER", "dogs", 99), ("ACH_1989", "enemies", 1989), ("ACH_LET_IN_SOME_FRESH_AIR", "glass", 200),
                                  ("ACH_KARMA", "die", 1000), ("ACH_60_TO_CAR", "car", 60)):   # поріг з коду порту — той самий, що в його описі
            self.assertIn(word, rows[name][2].lower())
            self.assertIn(str(limit), rows[name][2])
            self.assertEqual(rows[name][4], limit)


class TestSteamIcons(unittest.TestCase):
    """Значки — з кешу Steam (gm7dec/steam_icons.py); у git їх немає."""

    def test_schema(self):
        a, b, g = "1" * 40, "2" * 40, "3" * 40
        one = lambda n, i: b"\x01name\x00" + n + b"\x00\x00display\x00\x01icon\x00" + i.encode() + b".jpg\x00\x01icon_gray\x00" + g.encode() + b".jpg\x00\x08"
        self.assertEqual(steam_icons.schema(b"\x00x" + one(b"ACH_1989", a) + one(b"ACH_ACHIEVEMENT_WHORE", b) + b"\x01name\x00Kills\x00"),
                         {"ACH_1989": (a, g), "ACH_TROPHY_WHORE": (b, g)})

    @unittest.skipUnless(os.path.isfile(os.path.join(steam_icons.RAW, steam_icons.SCHEMA)), "немає схеми в raw_dump/steam_ach")
    def test_list_matches_the_schema(self):
        with open(os.path.join(steam_icons.RAW, steam_icons.SCHEMA), "rb") as f:
            s = steam_icons.schema(f.read())
        self.assertEqual(steam_icons.ICONS, [s[n][0] for n in IDS] + sorted({g for _, g in s.values()}))

    @unittest.skipUnless(os.path.isdir(steam_icons.RAW), "немає raw_dump/steam_ach")
    def test_order_and_size(self):
        from PIL import Image
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(steam_icons.export(d), 36)
            im = [Image.open(os.path.join(d, f"{k}.png")).convert("RGBA") for k in range(36)]
        self.assertEqual({i.size for i in im}, {(32, 32)})
        self.assertEqual(len({i.tobytes() for i in im}), 36)
        self.assertTrue(all(max(i.getpixel((0, k))[:3]) < 40 for i in im for k in range(32)))   # рамка — чорна: піксель 32×32 — рівно блок 2×2
        sprites = []
        overlay_assets.add_ach_icons(EXTRACTED, sprites)
        self.assertEqual([(s["index"], len(s["frames"])) for s in sprites], [(8, len(IDS) + 1), (9, len(IDS))])


@unittest.skipUnless(os.path.isfile(GSSIM), "немає build/pc/hm_gssim (make -f Makefile.pc)")
class TestGame(unittest.TestCase):
    MASKS = "1" * 27                                                     # Zoo Keeper порту рахує й 27-му (D-99)

    def run_menu(self, masks, letters, files=None, frames=12, extra=(), goto="5:rmMenu", layout="ps", grades=None):
        """вхід у меню (чи іншу кімнату) зі збереженням → (досягнення з журналу, вміст trophies.dat, вивід)"""
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "s.dat")
            with open(p, "w", newline="") as f:
                f.write("\r\n".join([masks, "1" * 20, "1" * 15 + "0", letters, "0"] + [str(g) for g in grades or [0] * 20] + ["0"] * 25) + "\r\n")
            if files:
                with open(p + ".ach", "w", newline="") as f:
                    f.write(files)
            r = subprocess.run([GSSIM, str(frames), "--quiet", "--layout", layout, "--no-raster", "--goto", goto, "--save", p, *extra], cwd=ROOT,
                               capture_output=True, text=True, timeout=120)
            self.assertEqual(r.returncode, 0, r.stderr[-300:])
            self.assertIn("помилок виконання гри 0;", r.stdout)
            t = open(p + ".ach", newline="").read() if os.path.exists(p + ".ach") else None
        return re.findall(r"\[ach\] (\w+)", r.stdout), t, r.stdout

    def test_old_save_counts_once(self):
        with ThreadPoolExecutor(3) as ex:
            none, old, again = ex.map(lambda a: self.run_menu(*a), [
                ("0" * 26, "0" * 16), (self.MASKS, "1" * 16),
                (self.MASKS, "1" * 16, "".join("1" if n in ("ACH_ZOO_KEEPER", "ACH_EYE_FOR_DETAILS", "ACH_THATS_IT", "ACH_THAT_IS_IT") else "0" for n in IDS) + "\r\n7\r\n98\r\n3\r\n4\r\n5")])
        self.assertEqual((none[0], none[1]), ([], None))                   # нічого — файла немає, карту не чіпаємо
        self.assertEqual(sorted(old[0]), ["ACH_EYE_FOR_DETAILS", "ACH_THATS_IT", "ACH_THAT_IS_IT", "ACH_ZOO_KEEPER"])
        flags = old[1].split("\r\n")[0]
        self.assertEqual({IDS[k] for k, c in enumerate(flags) if c == "1"}, set(old[0]))
        self.assertEqual(again[0], [])                                      # вже є — не повторюється

    def test_all_others_give_the_first(self):
        want = "ACH_ZOO_KEEPER"
        have = "".join("0" if n in (want, achievements.ALL) else "1" for n in IDS)
        got, t, _ = self.run_menu(self.MASKS, "0" * 16, have + "\r\n1\r\n2\r\n3\r\n4\r\n5")
        self.assertEqual(got, [want, achievements.ALL])
        self.assertEqual(t, "1" * 35 + "\r\n1\r\n2\r\n3\r\n4\r\n5")        # лічильники пережили запис

    @staticmethod
    def masks(*extra):
        """18 масок розділів (0 … 17) і названі"""
        return "".join("1" if k < 18 or k in extra else "0" for k in range(27))

    def test_endings(self):
        """Фінал епілогу: досягнення — щоразу, як у порту (0x6e4000), а не лише з новою маскою; пройдений раніше зараховує меню"""
        end = lambda e, m, layout="ps": self.run_menu(self.masks(*m), "0" * 16, frames=440, goto="400:rmBikeEnding", extra=("--gset", f"ending={e}"), layout=layout)[0]
        menu = lambda *m: self.run_menu(self.masks(*m), "0" * 16)[0]
        with ThreadPoolExecutor(8) as ex:
            got = [f.result() for f in (ex.submit(end, 0, ()), ex.submit(end, 0, (18,)), ex.submit(end, 1, (18,)), ex.submit(end, 1, (18, 20)),
                                        ex.submit(end, 0, (18,), "exe"), ex.submit(menu), ex.submit(menu, 18), ex.submit(menu, 18, 20))]
        one, two = "ACH_THATS_IT", "ACH_THAT_IS_IT"
        self.assertEqual(got[0], [one])
        self.assertIn(one, got[1])                                          # автор, 2026-12-29: повторний епілог досягнення не давав
        self.assertIn(two, got[2])
        self.assertIn(two, got[3])
        self.assertEqual(got[4:], [[], [], [one], [one, two]])

    def test_sewer_alligator(self):
        """Порт (0x66d530): Джонс — лише з маскою 22 або коли її взято; в exe — щойно видно крокодила"""
        steps = "LX=-32767@405-420,LX=-32767@700-722,LY=20000@716-722,A@722-724," + ",".join(f"A@{f}" for f in range(430, 690, 12))
        go = lambda m, *extra: self.run_menu(self.masks(*m), "0" * 16, frames=800 if extra else 460, goto="400:rmSecretSewer",
                                             extra=("--gset", "time=0", "--gset", "drawscore=0", *extra))[0]
        with ThreadPoolExecutor(3) as ex:
            seen, have, taken = [f.result() for f in (ex.submit(go, ()), ex.submit(go, (22,)), ex.submit(go, (), "--press", steps))]
        self.assertEqual((seen, have, taken), ([], ["ACH_SEWER_ALLIGATOR"], ["ACH_SEWER_ALLIGATOR"]))

    def test_all_grades(self):
        """GET A+ ON ALL THE CHAPTERS: порт (0x819070) пропускає лише розділи без оцінки — 12, 15, 18, 19"""
        with open(os.path.join(EXTRACTED, "ids.json"), encoding="utf-8") as f:
            rooms = json.load(f)["rooms"]
        seq = next(k if v == "rmSequence3" else v for k, v in (rooms.items() if isinstance(rooms, dict) else enumerate(rooms)) if "rmSequence3" in (k, v))
        sets = [a for g in (f"sequence={seq}", "myscore=999999", "time=100", "title=X", "bonuslist=0", "surf1=0") for a in ("--gset", g)]
        go = lambda low: self.run_menu(self.masks(), "0" * 16, frames=900, goto="400:rmScoreDetails", extra=sets,
                                       grades=[0 if k in low else 15 for k in range(20)])[0]
        with ThreadPoolExecutor(3) as ex:
            got = list(ex.map(go, [(12, 15, 18, 19), (18, 9), (18, 4, 7, 9)]))
        self.assertEqual(sorted(got[0]), ["ACH_ACED_IT", "ACH_GET_A_LIFE"])
        self.assertEqual(got[1:], [["ACH_ACED_IT"]] * 2)

    def test_exe_layout_untouched(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "s.dat")
            with open(p, "w", newline="") as f:
                f.write("\r\n".join(["1" * 26, "1" * 20, "1" * 16, "1" * 16] + ["0"] * 46) + "\r\n")
            r = subprocess.run([GSSIM, "12", "--quiet", "--layout", "exe", "--no-raster", "--goto", "5:rmMenu", "--save", p], cwd=ROOT,
                               capture_output=True, text=True, timeout=120)
            self.assertNotIn("[ach]", r.stdout)
            self.assertFalse(os.path.exists(p + ".ach"))


if __name__ == "__main__":
    unittest.main()
