"""tools/trim_rec.py: простої вирізаються, кадри перенумеровуються, зерно й id відновлюються на вході в наступну кімнату.

    python3 -I -m unittest discover -s tools/tests -p "test_trim_rec.py" -v
"""
import importlib.util
import os
import re
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
spec = importlib.util.spec_from_file_location("trim_rec", os.path.join(ROOT, "tools", "trim_rec.py"))
tr = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tr)
HEADLESS = os.path.join(ROOT, "build", "pc", "hm_headless")

REC = """HMREC 3 --layout ps
S 7
Z 0 7 168 100
P 5 1 0 0 0 0 0 0 0
Z 312 11 1 100
E 1000
P 5000 1 4000 0 0 0 0 0 0
P 5004 1 0 0 0 0 0 0 0
Z 5100 22 131 170
P 5200 1 1 0 0 0 0 0 0
E 5300
"""


class TestTrim(unittest.TestCase):
    def test_text(self):
        _, lines = tr.parse(REC)
        self.assertEqual(tr.idles(lines, 600), [(612, 5000)])
        out = tr.trim(REC, [(313, 5000)]).splitlines()
        self.assertEqual(out, ["HMREC 3 --layout ps", "S 7", "Z 0 7 168 100", "P 5 1 0 0 0 0 0 0 0", "Z 312 11 1 100",
                               "P 313 1 4000 0 0 0 0 0 0", "P 317 1 0 0 0 0 0 0 0", "Z 413 22 131 170", "T 413 22 170",
                               "P 513 1 1 0 0 0 0 0 0", "E 613"])
        for bad in ((300, 400), (4990, 5002), (5201, 5250)):   # кімната всередині / ввід усередині / далі немає кімнати
            with self.assertRaises(SystemExit):
                tr.trim(REC, [bad])
        # рядок C (роздільність змінено в меню, D-90): кадр зсувається, а вирізати його не можна
        rec = REC.replace("P 5004", "C 5002 79 15 5 1\nP 5004")
        self.assertIn("C 315 79 15 5 1", tr.trim(rec, [(313, 5000)]).splitlines())
        rec = REC.replace("P 5000", "C 3000 79 15 5 1\nP 5000")
        self.assertEqual(tr.idles(tr.parse(rec)[1], 600), [(612, 3000), (3300, 5000)])
        with self.assertRaises(SystemExit):
            tr.trim(rec, [(313, 5000)])

    @unittest.skipUnless(os.path.exists(HEADLESS), "немає build/pc/hm_headless")
    def test_replay_same_room_after_splice(self):
        """Меню 1500 кадрів простою → рівень. На вході зерно й останній id обрізаного запису = повного."""
        with tempfile.TemporaryDirectory() as tmp:
            src, full, cut, again = (os.path.join(tmp, n) for n in ("src.rec", "full.rec", "cut.rec", "again.rec"))
            body = ["HMREC 3 --layout ps", "S 5", "P 0 1 0 0 0 0 0 0 0"]
            for k in range(1900, 2300, 40):   # × у меню: «нова гра» і далі
                body += [f"P {k} 1 1000 0 0 0 0 0 0", f"P {k + 4} 1 0 0 0 0 0 0 0"]
            with open(src, "w") as f:
                f.write("\n".join(body) + "\nE 2600\n")

            def run(frames, rep, rec):
                subprocess.run([HEADLESS, str(frames), "--quiet", "--layout", "ps", "--replay", rep, "--record", rec],
                               check=True, capture_output=True, timeout=120)
                with open(rec) as f:
                    return f.read()
            t = run(2600, src, full)
            _, lines = tr.parse(t)
            cuts = tr.idles(lines, 600)
            self.assertTrue(cuts, t[:400])
            n = sum(b - a for a, b in cuts)
            with open(cut, "w") as f:
                f.write(tr.trim(t, cuts))
            t2 = run(2600 - n, cut, again)
            z = re.findall(r"^Z (\d+) (\d+) (\d+) (\d+)$", t, re.M)
            z2 = re.findall(r"^Z (\d+) (\d+) (\d+) (\d+)$", t2, re.M)
            last = [(int(a) - n, *r) for a, *r in z if int(a) >= cuts[-1][1]]
            self.assertTrue(last)
            self.assertEqual(last, [(int(a), *r) for a, *r in z2][-len(last):])


if __name__ == "__main__":
    unittest.main()
