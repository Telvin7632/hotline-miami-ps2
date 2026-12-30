"""Тести PS2-формату текстур (tools/gmlc/pack_data.py: to_ps2_texture) на синтетичних кадрах.

    python3 -I -m unittest discover -s tools/gmlc/tests -v
"""

import os
import struct
import sys
import unittest

TOOLS = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, TOOLS)

from gmlc.pack_data import to_ps2_texture  # noqa: E402


def rgba(*pixels):
    return b"".join(struct.pack("<BBBB", *p) for p in pixels)


def decode(fmt, stride, raw, w, h):
    """Зворотне перетворення в RGBA w×h (як читатиме рантайм)."""
    out = bytearray()
    if fmt == 1:
        clut, idx = raw[:1024], raw[1024:]
        for y in range(h):
            for x in range(w):
                n = idx[y * stride + x]
                out += clut[4 * n:4 * n + 4]
    else:
        for y in range(h):
            out += raw[y * stride * 4:(y * stride + w) * 4]
    return bytes(out)


class TestPs2Texture(unittest.TestCase):
    def test_t8_lossless_with_alpha(self):
        w, h = 3, 2
        src = rgba((255, 0, 0, 255), (0, 255, 0, 128), (0, 0, 0, 0),
                   (255, 0, 0, 255), (10, 20, 30, 1), (0, 255, 0, 128))
        fmt, stride, ncol, raw = to_ps2_texture(src, w, h)
        self.assertEqual((fmt, stride, ncol), (1, 16, 4))
        self.assertEqual(len(raw), 1024 + 16 * 2)
        self.assertEqual(decode(fmt, stride, raw, w, h), src)
        # доповнення рядка — повтор останнього стовпчика
        idx = raw[1024:]
        self.assertEqual(set(idx[3:16]), {idx[2]})
        self.assertEqual(set(idx[16 + 3:32]), {idx[16 + 2]})

    def test_exactly_256_colors_is_t8(self):
        src = b"".join(struct.pack("<BBBB", k, 255 - k, k // 2, 255) for k in range(256))
        fmt, stride, ncol, raw = to_ps2_texture(src, 16, 16)
        self.assertEqual((fmt, stride, ncol), (1, 16, 256))
        self.assertEqual(decode(fmt, stride, raw, 16, 16), src)

    def test_257_colors_is_ct32(self):
        w, h = 257, 1
        src = b"".join(struct.pack("<BBBB", k & 255, k >> 8, 7, 200) for k in range(w))
        fmt, stride, ncol, raw = to_ps2_texture(src, w, h)
        self.assertEqual((fmt, stride, ncol), (0, 260, 0))
        self.assertEqual(len(raw), 260 * 4)
        self.assertEqual(decode(fmt, stride, raw, w, h), src)
        self.assertEqual(raw[257 * 4:], raw[256 * 4:257 * 4] * 3)

    def test_clut_keeps_true_alpha(self):
        """Шкала альфи GS (0x80 = 1.0) у файл не потрапляє: CLUT зберігає вихідні 0..255."""
        fmt, _, _, raw = to_ps2_texture(rgba((1, 2, 3, 255), (4, 5, 6, 77)), 2, 1)
        self.assertEqual(fmt, 1)
        alphas = {raw[4 * n + 3] for n in range(2)}
        self.assertEqual(alphas, {255, 77})


if __name__ == "__main__":
    unittest.main()
