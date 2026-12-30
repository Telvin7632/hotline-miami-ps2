"""Стиснутий ELF (tools/pack_elf.py, tools/ps2pack): образ, адреси, відмови. Саме розпакування на EE перевіряє запуск у PCSX2."""
import importlib.util
import os
import shutil
import struct
import subprocess
import tempfile
import unittest
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DEV = os.environ.get("PS2DEV", "/usr/local/ps2dev")
GCC = shutil.which("mips64r5900el-ps2-elf-gcc") or os.path.join(DEV, "ee/bin/mips64r5900el-ps2-elf-gcc")


def load():
    spec = importlib.util.spec_from_file_location("pack_elf", os.path.join(ROOT, "tools/pack_elf.py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def elf(image, va=0x100000, bss=0x500, entry=0x100040, segs=1):
    head = struct.pack("<16sHHIIIIIHHHHHH", b"\x7fELF\x01\x01\x01", 2, 8, 1, entry, 52, 0, 0, 52, 32, segs, 0, 0, 0)
    ph = b"".join(struct.pack("<8I", 1, 0x100, va, va, len(image), len(image) + bss, 7, 16) for _ in range(segs))
    return (head + ph).ljust(0x100, b"\0") + image


class PackElfTest(unittest.TestCase):
    def setUp(self):
        self.m = load()
        self.tmp = tempfile.TemporaryDirectory()
        self.src, self.dst = (os.path.join(self.tmp.name, n) for n in ("a.elf", "b.elf"))
        self.image = bytes((k * k >> 5) & 255 for k in range(300000))

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, data):
        with open(self.src, "wb") as f:
            f.write(data)

    def test_load_image(self):
        self.write(elf(self.image))
        self.assertEqual(self.m.load_image(self.src), (0x100000, self.image, 0x100000 + len(self.image) + 0x500, 0x100040))
        self.write(elf(self.image, segs=2))
        self.assertRaises(SystemExit, self.m.load_image, self.src)
        self.write(b"MZ" + bytes(100))
        self.assertRaises(SystemExit, self.m.load_image, self.src)

    def test_game_over_the_stub_is_refused(self):
        self.write(elf(self.image, bss=0x1800000))   # .bss гри дістає до розпакувальника
        self.assertRaises(SystemExit, self.m.pack, self.src, self.dst, 0x1800000)

    @unittest.skipUnless(os.path.isfile(GCC), "PS2 toolchain missing")
    def test_round_trip(self):
        self.write(elf(self.image))
        n, size = self.m.pack(self.src, self.dst, 0x1800000)
        self.assertEqual((n, size), (len(self.image), os.path.getsize(self.dst)))
        self.assertLess(size, len(self.image))
        va, out, end, entry = self.m.load_image(self.dst)
        self.assertEqual((va, entry), (0x1800000, 0x1800000))
        self.assertLess(end, 0x2000000 - 0x20000)
        z = self.m.deflate(self.image)
        info = struct.pack("<4I", len(z), 0x100000, len(self.image), 0x100040)
        self.assertEqual(out.count(info + z), 1)
        self.assertEqual(zlib.decompress(z, -zlib.MAX_WBITS), self.image)
        syms = subprocess.run([GCC[:-3] + "readelf", "-h", self.dst], capture_output=True, text=True, check=True).stdout
        self.assertIn("MIPS", syms)


if __name__ == "__main__":
    unittest.main()
