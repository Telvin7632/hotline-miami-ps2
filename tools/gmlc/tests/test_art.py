"""Текстури поза ELF (R9): art.bin (tools/gmlc/pack_data.py) і довантаження (src/platform/ps2/texstore.c: tex_set_rest).

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_art.py" -v
"""

import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(os.path.dirname(HERE))
ROOT = os.path.dirname(TOOLS)
PS2, GM, GAME = (os.path.join(ROOT, *p) for p in (("src", "platform", "ps2"), ("src", "gm"), ("build", "game")))
sys.path.insert(0, TOOLS)

from gmlc import overlay_assets, pack_data, pack_lang  # noqa: E402


def read(name):
    with open(os.path.join(GAME, name), "rb") as f:
        return f.read()


class TestSplit(unittest.TestCase):
    def test_split(self):
        full = bytes(range(256)) * 20
        boot, art = pack_data.split_art(full, 1234, [1000, 2000, 3000, len(full) - 1234])
        self.assertEqual(boot + art[pack_data.ART_HEAD:], full)
        self.assertEqual(struct.unpack_from("<4s7I", art), (b"HMAR", zlib.crc32(boot), 1000, 1234, 1000, 2000, 3000, len(full) - 1234))
        self.assertEqual(pack_data.ART_HEAD % 2048, 0)   # дані — з межі сектора DVD


@unittest.skipUnless(os.path.isfile(os.path.join(GAME, "art.bin")), "build/game missing")
class TestArtFiles(unittest.TestCase):
    def test_files_match(self):
        full, boot, art = read("textures_ps2.bin"), read("textures_boot.bin"), read("art.bin")
        segs = list(struct.unpack_from("<4I", art, 16))
        self.assertEqual((boot, art), pack_data.split_art(full, len(boot), segs))
        inc = read("art.inc").decode()
        self.assertEqual({k: int(v) for k, v in re.findall(r"\.set (\w+), (\d+)", inc)},
                         {"HM_ART_SPLIT": len(boot), "HM_ART_SIZE": segs[0], "HM_ART_ALL": len(art) - pack_data.ART_HEAD, "HM_ART_CRC": zlib.crc32(boot)})
        self.assertEqual([int(x) for x in re.search(r"\.word ([\d, ]+)", inc)[1].split(",")], segs)
        self.assertEqual([x % 2048 for x in segs], [0] * 4)

    def test_language_fonts_come_last(self):
        """кожен набір шрифтів — у своїх межах, і нічого іншого там немає"""
        full, split, segs = read("textures_ps2.bin"), len(read("textures_boot.bin")), struct.unpack_from("<4I", read("art.bin"), 16)
        kind_of = {new: kind for _, new, _, _, _, kind in pack_lang.fonts(os.path.join(ROOT, "build", "extracted"))}
        seen = set()
        for k in range(struct.unpack_from("<I", full, 4)[0]):
            kind, _, index, _, _, _, _, off, zs, _ = struct.unpack_from("<BBHHHHHIII", full, 8 + 24 * k)
            lang = kind_of.get(index) if kind == 2 else None
            lo, hi = (0, split + segs[0]) if lang is None else (split + segs[pack_lang.KINDS.index(lang)], split + segs[pack_lang.KINDS.index(lang) + 1])
            self.assertTrue(lo <= off and off + zs <= hi, (kind, index, lang))
            seen.add(lang)
        self.assertEqual(seen, {None, *kind_of.values()})   # у виданні GOG немає японської

    def test_boot_textures_come_first(self):
        """кожна назва зі списку є в грі, і саме ці записи лежать перед межею"""
        names = {}
        for kind, name in ((0, "sprites"), (2, "fonts")):
            with open(os.path.join(ROOT, "build", "extracted", name + ".json"), encoding="utf-8") as f:
                names.update({(kind, x["index"]): x["name"] for x in json.load(f)})
        with open(os.path.join(ROOT, "build", "extracted", "ids.json"), encoding="utf-8") as f:
            base = len(json.load(f)["sprites"])
        names.update({(0, base + k): o["name"] for k, o in enumerate(overlay_assets.SPRITES)})
        names.update({(2, new): f"{m['name']}_{kind}" for _, new, m, _, _, kind in pack_lang.fonts(os.path.join(ROOT, "build", "extracted"))})
        full, split = read("textures_ps2.bin"), len(read("textures_boot.bin"))
        seen = set()
        for k in range(struct.unpack_from("<I", full, 4)[0]):
            kind, _, index, _, _, _, _, off, zs, _ = struct.unpack_from("<BBHHHHHIII", full, 8 + 24 * k)
            name = names.get((kind, index), "")
            first = kind != 1 and (name in pack_data.BOOT_SPRITES | pack_data.BOOT_FONTS or (kind == 0 and name.startswith("spl")))
            self.assertEqual(off + zs <= split, first, name)
            self.assertTrue(off + zs <= split or off >= split)
            if first:
                seen.add(name)
        self.assertLessEqual(pack_data.BOOT_SPRITES | pack_data.BOOT_FONTS, seen)

    @unittest.skipUnless(shutil.which("gcc"), "gcc missing")
    def test_runtime_reads_two_parts(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, "tex_rest_check")
            r = subprocess.run(["gcc", "-std=gnu99", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", "-I" + PS2, "-I" + GM, "-o", exe,
                                os.path.join(HERE, "tex_rest_check.c"), os.path.join(PS2, "texstore.c"), os.path.join(GM, "alloc_log.c"), "-lz"],
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[-3000:])
            r = subprocess.run([exe] + [os.path.join(GAME, n) for n in ("textures_ps2.bin", "textures_boot.bin", "art.bin")],
                               capture_output=True, text=True, timeout=300, env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0"))
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr[-3000:])
            m = re.search(r"texrest n=(\d+) diff=(\d+) early=(\d+) lost=(\d+)", r.stdout)
            self.assertIsNotNone(m, r.stdout)
            self.assertEqual((m[2], m[4]), ("0", "0"))
            self.assertGreater(int(m[3]), 50)   # гра справді просила раніше, ніж прийшло
            self.assertIn("texstop lost=1 wrong=0", r.stdout)

    @unittest.skipUnless(shutil.which("gcc"), "gcc missing")
    def test_loader(self):
        """res_load.c зі справжнім art.bin: потік — співпрограма, що віддає процесор лише в read, open, printf і DelayThread (на консолі так само:
        процесор один, пріоритет потоку вищий). Мову міняють у випадкову мить; набір завжди той, що вибраний, буфер — не довший за потрібне"""
        with tempfile.TemporaryDirectory() as tmp:
            for h, text in (("tamtypes.h", ""), ("delaythread.h", ""), ("snd_ps2.h", "void snd_ps2_bank(void);\n"),
                            ("kernel.h", "#pragma once\ntypedef struct { void *func, *stack; int stack_size; void *gp_reg; int initial_priority; } ee_thread_t;\n"
                             "typedef struct { int current_priority; } ee_thread_status_t;\nextern int _gp;\nint GetThreadId(void); int ReferThreadStatus(int, ee_thread_status_t *); int ChangeThreadPriority(int, int);\n"
                             "int CreateThread(ee_thread_t *); int StartThread(int, void *); void ExitDeleteThread(void); void DelayThread(int);\n")):
                with open(os.path.join(tmp, h), "w") as f:
                    f.write(text)
            exe = os.path.join(tmp, "res_load_check")
            r = subprocess.run(["gcc", "-std=gnu99", "-O1", "-g", "-Wall", "-fsanitize=undefined", "-fno-sanitize-recover=all", "-DHM_EXT_ART", "-I" + tmp, "-I" + PS2, "-I" + GM, "-o", exe,
                                os.path.join(HERE, "res_load_check.c")], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[-3000:])
            r = subprocess.run([exe, os.path.join(GAME, "art.bin")], capture_output=True, text=True, timeout=300)
            self.assertEqual(r.returncode, 0, r.stdout[-2000:] + r.stderr[-3000:])
            self.assertRegex(r.stdout, r"res_load ok switches=\d{3,} threads=\d{2,} leaks=0 broken=1 nofile=1")


if __name__ == "__main__":
    unittest.main()
