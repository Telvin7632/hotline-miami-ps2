"""Запуск без ПК (R9): шляхи файлів за місцем запуску (src/platform/snd/dev_path.h) і образ диска (tools/make_iso.py)."""
import ctypes
import importlib.util
import os
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CC = os.environ.get("CC", "cc")
HOST, USB, DISC, OTHER = range(4)
# усі пісні гри: імена 8.3 на диску мають бути різними
SONGS = """ANewMorning Crush Crystals Daisuke DeepCover ElectricDreams Flatline HorseSteppin Hotline Hydrogen InnerAnimal ItsSafeNow Knock
Miami2 Musikk2 Paris2 Perturbator Release SilverLights Static ToTheTop TurfIntro TurfMain""".split()


def load_iso():
    spec = importlib.util.spec_from_file_location("make_iso", os.path.join(ROOT, "tools/make_iso.py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


class DevPathTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = tempfile.TemporaryDirectory()
        src, so = os.path.join(cls.dir.name, "p.c"), os.path.join(cls.dir.name, "p.so")
        with open(src, "w") as f:
            f.write('#include "dev_path.h"\nint kind(const char *a) { return dev_kind(a); }\n'
                    "int base(char *o, int n, const char *a, int u) { return dev_base(o, n, a, u); }\n"
                    "int join(char *o, int n, const char *b, const char *r) { return dev_join(o, n, b, r); }\n")
        subprocess.run([CC, "-O2", "-std=gnu99", "-Wall", "-Wextra", "-Werror", "-shared", "-fPIC", "-I" + os.path.join(ROOT, "src/platform/snd"), "-o", so, src], check=True)
        cls.lib = ctypes.CDLL(so)
        cls.iso = load_iso()

    @classmethod
    def tearDownClass(cls):
        cls.dir.cleanup()

    def base(self, argv0, unit=0, cap=64):
        b = ctypes.create_string_buffer(b"\xaa" * (cap + 8), cap + 8)
        ok = self.lib.base(b, cap, argv0, unit)
        self.assertEqual(b.raw[cap:], b"\xaa" * 8)   # за межі не пише
        return b.value.decode() if ok else None

    def join(self, base, rel, cap=160):
        b = ctypes.create_string_buffer(cap)
        return b.value.decode() if self.lib.join(b, cap, base.encode(), rel.encode()) else None

    def test_base(self):
        for argv0, kind, want in (
                (b"host:hm.elf", HOST, "host:"), (b"host:build/hm.elf", HOST, "host:build/"), (b"host0:hm.elf", HOST, "host0:"),
                (b"mass:/HM/hm_engine.elf", USB, "mass0:/HM/"), (b"mass:HM/hm_engine.elf", USB, "mass0:/HM/"), (b"mass0:/hm.elf", USB, "mass0:/"),
                (b"mass1:/games/HM/hm.elf", USB, "mass0:/games/HM/"), (b"usb0:/HM/hm.elf", USB, "mass0:/HM/"), (b"mass:\\HM\\hm.elf", USB, "mass0:/HM\\"),
                (b"cdrom0:\\HMPS_000.01;1", DISC, "cdrom0:\\"), (b"cdrom0:HMPS_000.01;1", DISC, "cdrom0:\\"), (b"cdfs:/HMPS_000.01", DISC, "cdrom0:\\"),
                (b"mc0:/APPS/hm.elf", OTHER, "mass0:/HM/"), (b"", OTHER, "mass0:/HM/"), (None, OTHER, "mass0:/HM/")):
            with self.subTest(argv0=argv0):
                self.assertEqual(self.lib.kind(argv0), kind)
                self.assertEqual(self.base(argv0), want)
        self.assertEqual(self.base(b"mass:/HM/hm.elf", 1), "mass1:/HM/")
        self.assertIsNone(self.base(b"mass:/" + b"d" * 80 + b"/hm.elf"))

    def test_join(self):
        self.assertEqual(self.join("mass0:/HM/", "music/ANewMorning.hms"), "mass0:/HM/music/ANewMorning.hms")
        self.assertEqual(self.join("host:", "sfx.bin"), "host:sfx.bin")
        self.assertEqual(self.join("cdrom0:\\", "music/ANewMorning.hms"), "cdrom0:\\MUSIC\\ANEWMORN.HMS;1")
        self.assertIsNone(self.join("mass0:/HM/", "music/ANewMorning.hms", 20))

    def test_iso_names_same_as_game(self):
        names = [f"music/{s}.hms" for s in SONGS] + ["sfx.bin", "art.bin"]
        for n in names:
            self.assertEqual("cdrom0:\\" + self.iso.iso_name(n), self.join("cdrom0:\\", n))
        self.assertEqual(len({self.iso.iso_name(n) for n in names}), len(names))
        songs = os.path.join(ROOT, "build/game/music")
        if os.path.isdir(songs):
            self.assertEqual(sorted(n[:-4] for n in os.listdir(songs) if n.endswith(".hms")), sorted(SONGS))

    def test_iso(self):
        d = self.dir.name
        files = {"game.elf": b"\x7fELF" + bytes(range(256)) * 700, "sfx.bin": b"sfx" * 1000, "art.bin": b"art" * 900, **{f"{s}.hms": s.encode() * 777 for s in SONGS}}
        for n, b in files.items():
            with open(os.path.join(d, n), "wb") as f:
                f.write(b)
        songs = [os.path.join(d, f"{s}.hms") for s in SONGS]
        a, b = os.path.join(d, "a.iso"), os.path.join(d, "b.iso")
        data = [os.path.join(d, n) for n in ("sfx.bin", "art.bin")]
        self.iso.build(a, os.path.join(d, "game.elf"), data, songs)
        self.iso.build(b, os.path.join(d, "game.elf"), data, songs[::-1])
        with open(a, "rb") as f, open(b, "rb") as g:
            img = f.read()
            self.assertEqual(img, g.read())   # відтворюваний
        self.assertEqual(len(img) % (16 * 2048), 0)
        ls = self.iso.listing(a)
        want = {"SYSTEM.CNF;1": self.iso.SYSTEM_CNF, "HMPS_000.01;1": files["game.elf"], "SFX.BIN;1": files["sfx.bin"], "ART.BIN;1": files["art.bin"]}
        want.update({self.iso.iso_name(f"music/{s}.hms"): files[f"{s}.hms"] for s in SONGS})
        self.assertEqual({n: img[at * 2048:at * 2048 + sz] for n, (at, sz) in ls.items()}, want)
        # PCSX2: тека рівно в сектор — це CD; ROM-драйвер DVD не знаходить файлів, якщо таблиці перед сектором 257
        self.assertNotEqual(int.from_bytes(img[16 * 2048 + 166:16 * 2048 + 170], "little") % 2048, 0)
        self.assertGreaterEqual(int.from_bytes(img[16 * 2048 + 140:16 * 2048 + 144], "little"), 257)


if __name__ == "__main__":
    unittest.main()
