"""Регресійний прогін усіх кімнат (R1.8.4): tools/all_rooms.py у build/pc/hm_headless.

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_all_rooms.py" -v

Кожна зі 152 кімнат: без падінь і зависань, цільову кімнату досягнуто (поверхи — ланцюжком --goto + --carry через
виходи попередніх поверхів), помилки рантайму — лише з tools/all_rooms.py: ALLOWED, і докази кожного запису
підтверджуються за GML гри (verify_allowed). Потрібні build/extracted і build/game.
"""

import os
import shutil
import subprocess
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

import all_rooms  # noqa: E402


@unittest.skipUnless(shutil.which("gcc") and shutil.which("make")
                     and os.path.isfile(os.path.join(ROOT, "build", "game", "gm_data.c")),
                     "gcc/make or build/game missing")
class TestAllRooms(unittest.TestCase):
    layout = "exe"

    @classmethod
    def setUpClass(cls):
        r = subprocess.run(["make", "-f", "Makefile.pc", f"-j{os.cpu_count() or 4}", "build/pc/hm_headless"], cwd=ROOT,
                           capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(r.stdout[-3000:] + r.stderr[-3000:])
        cls.results = all_rooms.run_all(layout=cls.layout)

    def test_every_room_runs(self):
        self.assertEqual(len(self.results), 152)
        bad = [(r["room"], r["status"]) for r in self.results if r["status"] != "ok"]
        self.assertEqual(bad, [])

    def test_every_room_reached(self):
        bad = [(r["room"], r["chain"]) for r in self.results if not r.get("reached")]
        self.assertEqual(bad, [])

    def test_floors_reached_through_exits(self):
        # поверхи без власного гравця відкриваються з попереднього поверху — ланцюжків щонайменше 40
        self.assertGreaterEqual(sum(len(r["chain"]) > 1 for r in self.results), 40)
        no_exit = [r["room"] for r in self.results if len(r["chain"]) > 1 and
                   any(via.startswith("-") for _, via in r.get("carried", []))]
        self.assertEqual(no_exit, [])

    def test_only_allowed_errors(self):
        bad = {(r["room"], e[2], e[3]) for r in self.results for e in all_rooms.unexpected(r)}
        self.assertEqual(sorted(bad), [])

    def test_allowed_errors_proved(self):
        self.assertEqual(all_rooms.verify_allowed(), [])

    def test_consequence_errors_have_cause(self):
        for a in all_rooms.ALLOWED:
            if a["kind"] != "consequence":
                continue
            for r in self.results:
                errs = {(e[2], e[3]) for e in r["errors"]}
                if (a["owner"], a["text"]) in errs:
                    self.assertIn(a["cause"], errs, r["room"])

    def test_allowed_list_is_used(self):
        # кожен дозволений запис справді трапляється — список не обростає мертвими винятками
        seen = {(r["room"], e[2], e[3]) for r in self.results for e in r["errors"]}
        unused = sorted(k for k in all_rooms.allowed_keys() if k not in seen)
        self.assertEqual(unused, [])


class TestAllRoomsUpdated(TestAllRooms):
    """Ті самі кімнати з усім, що додала версія Updated, — так грає консоль. До 1.0.1 тут перевірялись лише правила exe."""
    layout = "ps"


if __name__ == "__main__":
    unittest.main()
