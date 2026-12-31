"""Значок збереження (tools/gmlc/pack_mc_icon.py): те, без чого браузер консолі пише «Corrupted Data» або показує модель лише з одного боку."""
import os
import struct
import sys
import unittest
from collections import Counter

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools", "gmlc"))
import pack_mc_icon as I  # noqa: E402

R, T = (255, 0, 0, 255), (0, 0, 0, 0)


def picture(*rows):
    return [[R if c == "#" else T for c in row] for row in rows]


def parse(d):
    magic, shapes, kind, one, n = struct.unpack_from("<IIIfI", d)
    v = [struct.unpack_from("<4h4h2h4B", d, 20 + 24 * k) for k in range(n)]
    at = 20 + 24 * n
    assert (magic, shapes, kind, one) == (0x10000, 1, 15, 1.0)
    assert struct.unpack_from("<IIfII", d, at) == (1, 1, 1.0, 0, 1)
    size, = struct.unpack_from("<I", d, at + 36)
    words = struct.unpack_from("<%dH" % (size // 2), d, at + 40)
    k = texels = 0
    while k < len(words):   # як читає браузер: до 0xFF00 — повторення, далі — різні слова
        n = words[k] if words[k] < 0xFF00 else 0x10000 - words[k]
        k += 2 if words[k] < 0xFF00 else 1 + n
        texels += n
    return v, texels, len(d) - at - 40 - size


class TestIcon(unittest.TestCase):
    def check(self, pic):
        v, texels, rest = parse(I.icon(pic))
        self.assertEqual((texels, rest, len(v) % 3), (128 * 128, 0, 0))
        self.assertLessEqual(len(v), I.MAX_VERTS)
        edges = Counter()
        for k in range(0, len(v), 3):
            p, n = [q[:3] for q in v[k:k + 3]], v[k][4:7]
            a, b = [p[1][i] - p[0][i] for i in range(3)], [p[2][i] - p[0][i] for i in range(3)]
            side = sum((a[i - 2] * b[i - 1] - a[i - 1] * b[i - 2]) * n[i] for i in range(3))
            self.assertGreater(side * I.WINDING, 0, f"трикутник {k // 3} видно зсередини")
            for i in range(3):
                edges[p[i], p[(i + 1) % 3]] += 1
        self.assertEqual([e for e in edges if edges[e] != edges[e[::-1]]], [], "поверхня не замкнена")
        return len(v)

    def test_square(self):
        self.assertEqual(self.check(picture("####", "####", "####", "####")), 36)   # куб: 12 трикутників

    def test_steps_notch_and_corner_touch(self):
        self.check(picture("..##....", ".####..#", "########", "###..###", "##....##", "###.....", ".###.##.", "..#####."))

    def test_too_many_vertices_is_an_error(self):
        comb = picture(*(["#." * 60] * 20 + ["#" * 120] * 4))
        with self.assertRaises(SystemExit):
            I.icon(comb)

    @unittest.skipUnless(os.path.isfile(os.path.join(ROOT, "build", "extracted", "sprites", "sprMasksBig", "0.png")), "немає build/extracted")
    def test_richard(self):
        self.assertLess(self.check(I.richard()), 1200)


if __name__ == "__main__":
    unittest.main()
