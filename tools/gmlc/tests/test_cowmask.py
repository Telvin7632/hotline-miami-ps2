"""27-ма маска, Рассел (D-99): tools/gmlc/cowmask.py, src/gm/cowmask.c, спрайти порту.

Крива шейдера — та сама в C (спрайти, підлога) і в Python (копії фонів); маска є лише в розкладці PS і не в записах до версії 15;
рядок масок у збереженні — 27 знаків; підлога, перефарбована під час вибору маски, — піксель у піксель як запечена вже з нею.
"""
import ctypes
import glob
import os
import random
import re
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(os.path.dirname(HERE))
ROOT = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)
EX = os.path.join(ROOT, "build", "extracted")
HEADLESS, GSSIM = (os.path.join(ROOT, "build", "pc", n) for n in ("hm_headless", "hm_gssim"))
ALLEY = os.path.join(EX, "wad_sprites", "sprMasksBig", "26.png")

from gmlc import overlay_assets  # noqa: E402

START = ",".join(f"A@{k}" for k in range(20, 301, 40))   # заставки
PICK = START + ",LY=32767@420-424,A@500"                 # «вгору» від Річарда — остання маска; ×
SAVE = "\r\n".join(["1" * 27, "1" * 20, "1" * 16, "1" * 16, "0"] + ["0"] * 41)


def save_file(tmp, name="s.dat", text=SAVE):
    p = os.path.join(tmp, name)
    with open(p, "w", newline="") as f:
        f.write(text)
    return p


def play(exe, frames, *args):
    r = subprocess.run([exe, str(frames), "--quiet", *args], cwd=ROOT, capture_output=True, text=True, timeout=120)
    return r.stdout + r.stderr


@unittest.skipUnless(os.path.exists(ALLEY), "немає спрайтів порту (extract_all --wad)")
class TestCurve(unittest.TestCase):
    STUB = """
#include "%s/src/gm/cowmask.c"
const GMSpriteDef gm_sprites[90] = { [6] = { "sprUpdCowMask" }, [7] = { "sprUpdCowNoise" }, [12] = { "sprA" }, [81] = { "sprB" } };
const int gm_sprite_count = 90;
int (*gm_sprite_fast)(int, int, const GMSpriteQuad *);
GMState gm_state; int gm_pad_layout, gm_upd_rest; const char *const gm_global_var_names[GM_GLOBAL_VAR_COUNT];
"""

    def test_same_as_background_copies(self):
        with tempfile.TemporaryDirectory() as tmp:
            src, so = os.path.join(tmp, "t.c"), os.path.join(tmp, "t.so")
            with open(src, "w") as f:
                f.write(self.STUB % ROOT)
            r = subprocess.run(["gcc", "-shared", "-fPIC", "-O2", "-std=gnu99", "-Wl,-z,lazy", "-I", os.path.join(ROOT, "src", "gm"),
                                "-I", os.path.join(ROOT, "build", "game"), src, "-o", so], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[-2000:])
            lib = ctypes.CDLL(so, mode=os.RTLD_LAZY)
            lib.gm_cow_tile.restype = ctypes.c_uint
            rnd = random.Random(1)
            colors = [0, 0xFFFFFF, 0xFF, 0xFF00, 0xFF0000] + [rnd.randrange(1 << 24) for _ in range(20000)]
            for c in colors:
                w = overlay_assets.cow_level(c & 255, c >> 8 & 255, c >> 16)
                inv = 255 - w if w < 128 else w
                self.assertEqual(lib.gm_cow_tile(c | 0xFF000000, 0), 0xFF000000 | w * 0x10101, hex(c))
                self.assertEqual(lib.gm_cow_tile(c | 0xFF000000, 1), 0xFF000000 | inv * 0x10101, hex(c))
            # спрайт exe — сірий, кров (81) і значки накладки — ні; альфа та сама
            on = ctypes.c_int.in_dll(lib, "gm_cow_on")
            px = ctypes.c_uint * 1
            for mode, spr, want in ((1, 12, 0x40000000 | overlay_assets.cow_level(200, 100, 50) * 0x10101), (1, 81, 0x403264C8), (1, 7, 0x403264C8),
                                    (1, 6, 0x40000000 | overlay_assets.cow_level(200, 100, 50) * 0x10101), (0, 12, 0x403264C8)):
                on.value = mode
                p = px(0x403264C8)
                lib.gm_cow_pixels(0, spr, p, ctypes.c_ulong(1))
                self.assertEqual(p[0], want, (mode, spr))

    def test_curve_ends(self):
        self.assertEqual([overlay_assets.cow_level(v, v, v) for v in (0, 128, 255)], [0, 30, 255])


@unittest.skipUnless(os.path.exists(HEADLESS) and os.path.exists(ALLEY), "немає build/pc/hm_headless")
class TestMask(unittest.TestCase):
    def pick(self, *args):
        with tempfile.TemporaryDirectory() as tmp:
            out = play(HEADLESS, 560, "--save", save_file(tmp), "--goto", "340:rmTrainstationEntrance", "--dump", "550", *args)
        return re.search(r"global\.maskindex = (\S+)", out).group(1), re.search(r"global\.maskon = (\S+)", out).group(1)

    def test_only_in_ps_layout(self):
        self.assertEqual(self.pick("--layout", "ps", "--press", PICK), ("26", "1"))
        # розкладка exe: у меню маску вибирає START
        self.assertEqual(self.pick("--layout", "exe", "--press", PICK + ",START@500"), ("25", "1"))

    def test_old_recording_has_26(self):
        with tempfile.TemporaryDirectory() as tmp:
            rec = os.path.join(tmp, "a.rec")
            self.assertEqual(self.pick("--layout", "ps", "--press", PICK, "--record", rec), ("26", "1"))
            with open(rec) as f:
                text = f.read()
            for ver, want in ((15, "26"), (14, "25")):
                with open(rec, "w") as f:
                    f.write(re.sub(r"^HMREC \d+", f"HMREC {ver}", text))
                self.assertEqual(self.pick("--layout", "ps", "--replay", rec), (want, "1"), ver)

    def test_save_line(self):
        for layout, old, want in (("ps", "1" * 27, "1" * 27), ("ps", "1" * 26, "1" * 26 + "0"), ("exe", "1" * 26, "1" * 26)):
            with tempfile.TemporaryDirectory() as tmp:   # rmChapter: objLevelTitle Create — scrSaveUnlocked
                p = save_file(tmp, text=SAVE.replace("1" * 27, old, 1))
                play(HEADLESS, 400, "--layout", layout, "--save", p, "--press", START, "--goto", "340:rmChapter")
                with open(p, newline="") as f:
                    self.assertEqual(f.read().split("\r\n")[0], want, (layout, old))


@unittest.skipUnless(os.path.exists(GSSIM) and os.path.exists(ALLEY), "немає build/pc/hm_gssim")
class TestFloor(unittest.TestCase):
    def test_recolored_floor_equals_baked(self):
        """490 — ще меню маски (підлога кольорова); 700 — перефарбована; 1300 — після рестарту запечена з маскою.
        --no-raster: поверхні малює EE, на них растр GS не впливає."""
        from PIL import Image, ImageChops
        with tempfile.TemporaryDirectory() as tmp:
            got = {}
            for f in (490, 700, 1300):
                pre = os.path.join(tmp, f"{f}.")
                play(GSSIM, f + 1, "--no-raster", "--layout", "ps", "--mode", "4", "--save", save_file(tmp, f"{f}.dat"), "--press", PICK + ",A@1100",
                     "--goto", "340:rmBuildingFloor1", "--goto", "760:rmTrainstationDownstairs", "--dump-surf", f"{f}:{pre}")
                p = glob.glob(pre + "_s2_*.ppm")   # global.surf3
                self.assertEqual(len(p), 1, f)
                got[f] = Image.open(p[0]).convert("RGB")
            def colored(im):   # пікселів, де канали різні
                r, g, b = im.split()
                d = ImageChops.lighter(ImageChops.difference(r, g), ImageChops.difference(g, b))
                return im.width * im.height - d.histogram()[0]
            self.assertGreater(colored(got[490]), 100000)
            self.assertEqual(colored(got[700]), 0)
            self.assertEqual(got[700].tobytes(), got[1300].tobytes())


if __name__ == "__main__":
    unittest.main()
