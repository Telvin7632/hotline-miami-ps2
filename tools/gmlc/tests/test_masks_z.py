"""masks_z.bin (pack_data.write_masks_z): кожен блок розпаковується рівно в той самий шматок masks.bin.
На PS2 маски зберігаються стиснутими по спрайту й розпаковуються на вимогу (runtime.c: mask_block).

    python3 -I -m unittest discover -s tools/gmlc/tests -v
"""

import os
import struct
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
GAME = os.path.join(ROOT, "build", "game")


@unittest.skipUnless(os.path.exists(os.path.join(GAME, "masks_z.bin")), "немає build/game (make -f Makefile.pc gen)")
class TestMasksZ(unittest.TestCase):
    def test_roundtrip(self):
        with open(os.path.join(GAME, "masks.bin"), "rb") as f:
            raw = f.read()
        with open(os.path.join(GAME, "masks_z.bin"), "rb") as f:
            z = f.read()
        self.assertEqual(z[:4], b"HMMZ")
        n = struct.unpack_from("<I", z, 4)[0]
        total, blocks = 0, 0
        offs = []
        for i in range(n):
            zoff, zsize, size = struct.unpack_from("<III", z, 8 + 12 * i)
            if not size:
                continue
            data = zlib.decompress(z[zoff:zoff + zsize])
            self.assertEqual(len(data), size)
            offs.append((data, size))
            total += size
            blocks += 1
        self.assertEqual(total, len(raw))      # усі маски, без пропусків і перекриттів
        self.assertEqual(b"".join(d for d, _ in offs), raw)   # блоки в порядку спрайтів = masks.bin
        self.assertGreater(blocks, 0)
        self.assertLess(len(z), len(raw) // 4)


if __name__ == "__main__":
    unittest.main()
