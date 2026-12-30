"""Титри й плівка з датою (D-93): зменшені поверхні зі швидким змішуванням (soft_fx.c) проти загального шляху (ss_draw_rect).

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_soft_fx.py" -v

Формули soft_fx.c мають 128 рівнів альфи, загальний шлях — 255 у float: різниця — до 2 рівнів кольору. Ядра MMI = формули на C
звіряє на EE fx_selftest (--bench-soft 1). Накладка hm_surf_fx — лише в цих двох сценах.
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
PS2 = os.path.join(ROOT, "src", "platform", "ps2")
GM = os.path.join(ROOT, "src", "gm")
EX = os.path.join(ROOT, "build", "extracted")
SIM = os.path.join(ROOT, "build", "pc", "hm_gssim")
sys.path.insert(0, os.path.join(ROOT, "tools"))

from gmlc import hud_anchor  # noqa: E402

PROG = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "soft_fx.h"
#include "texstore.h"
unsigned plat_gs_opt_off;
static unsigned r = 7u;
static unsigned rnd(void) { r = r * 1103515245u + 12345u; return r >> 8; }
static float f01(void) { return (float)(rnd() % 256u) / 255.0f; }
static SoftSurf *mk(int seed) {
    SoftSurf *s = ss_create(400, 256, 1.0f);
    int k, i;
    s->fx = 1; s->fx_y0 = 0; s->fx_y1 = 256;
    r = (unsigned)seed;
    for (k = 0; k < s->tx * s->ty; k++) { unsigned *p = ss_tile_writable(&s->tiles[k]); for (i = 0; i < SS_TILE * SS_TILE; i++) p[i] = (rnd() & 0xFFFFFFu) | ((rnd() % 129u) << 24); }
    return s;
}
static int worst(const SoftSurf *a, const SoftSurf *b, int *outside) {
    int x, y, k, w = 0;
    for (y = 0; y < 256; y++) for (x = 0; x < 400; x++) {
        unsigned p = ss_pixel(a, x, y), q = ss_pixel(b, x, y);
        for (k = 0; k < 32; k += 8) { int d = abs((int)((p >> k) & 255u) - (int)((q >> k) & 255u)); if (d > w) w = d; if (d > 4) (*outside)++; }
    }
    return w;
}
int main(void) {
    static unsigned char pix[64 * 64] __attribute__((aligned(16)));
    static unsigned clut[256];
    TexEntry te;
    int t, clip[4] = { 0, 0, 400, 256 }, i, w[4] = { 0, 0, 0, 0 }, out = 0, n[4] = { 0, 0, 0, 0 };
    memset(&te, 0, sizeof te);
    for (i = 0; i < 64 * 64; i++) pix[i] = (unsigned char)(rnd() % 16u);
    for (i = 0; i < 16; i++) clut[i] = (rnd() & 0xFFFFFFu) | ((i < 4 ? 0u : i < 12 ? 255u : rnd() % 256u) << 24);
    te.fmt = TEX_FMT_T8; te.w = te.h = te.stride = 64; te.pixels = pix; te.clut = clut;
    for (t = 0; t < 90; t++) {
        SoftSurf *a = mk(t), *b = mk(t), *src = mk(1000 + t);
        SSampler sm;
        SSVert v0 = { 0 }, v1 = { 0 };
        SSBlend bl = { 5, 6, 0, 0 };
        int kind = t % 3, ok;
        r = 5000u + (unsigned)t;
        v0.r = v0.g = v0.b = v0.a = 1.0f;
        if (kind == 0) {                     /* суцільний прямокутник (плівка: чорний з альфою) */
            v0.x = (float)(rnd() % 200u); v0.y = (float)(rnd() % 100u); v1.x = v0.x + 1.0f + (float)(rnd() % 200u); v1.y = v0.y + 1.0f + (float)(rnd() % 150u);
            v0.r = f01(); v0.g = f01(); v0.b = f01(); v0.a = f01();
        } else if (kind == 1) {              /* поверхня 1:1 з альфою 0.998 (титри: surf2 → surf3) */
            v1.x = v1.u = 400.0f; v1.y = v1.v = 256.0f; v0.a = 0.998f;
            ss_sampler(src, &sm);
        } else {                             /* текст T8 довільного розміру */
            v0.x = (float)(rnd() % 200u); v0.y = (float)(rnd() % 100u); v1.x = v0.x + 40.0f + (float)(rnd() % 100u); v1.y = v0.y + 40.0f + (float)(rnd() % 100u);
            v0.x += 0.0137f; v1.x += 0.0137f; v0.y += 0.0137f; v1.y += 0.0137f;   /* не рівно на межі текселів */
            v1.u = v1.v = 64.0f; v0.r = f01(); v0.g = f01(); v0.a = 0.5f + 0.5f * f01();
            memset(&sm, 0, sizeof sm); sm.kind = 2; sm.src = &te; sm.uscale = 1.0f;
        }
        v1.r = v0.r; v1.g = v0.g; v1.b = v0.b; v1.a = v0.a;
        ok = fx_rect(a, &v0, &v1, kind ? &sm : 0, &bl, clip, 0);
        ss_draw_rect(b, &v0, &v1, kind ? &sm : 0, &bl, clip);
        n[kind] += ok;
        i = worst(a, b, &out);
        if (i > w[kind]) w[kind] = i;
        ss_free(a); ss_free(b); ss_free(src);
    }
    printf("n=%d,%d,%d worst=%d,%d,%d outside=%d selftest=%u\n", n[0], n[1], n[2], w[0], w[1], w[2], out, fx_selftest());
    return 0;
}
"""


@unittest.skipUnless(shutil.which("gcc"), "gcc missing")
class TestSoftFx(unittest.TestCase):
    def test_close_to_general_path(self):
        with tempfile.TemporaryDirectory(prefix="hm_fx_") as tmp:
            src, exe = os.path.join(tmp, "m.c"), os.path.join(tmp, "fx")
            with open(src, "w", encoding="utf-8") as f:
                f.write(PROG)
            files = [src] + [os.path.join(PS2, n) for n in ("soft_fx.c", "soft_surf.c", "ram_split.c", "texstore.c")] + [os.path.join(GM, "alloc_log.c")]
            base = ["-std=gnu99", "-O1", "-g", "-Wall", "-I" + PS2, "-I" + GM, "-o", exe, *files, "-lz", "-lm"]
            r = subprocess.run(["gcc", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", *base], capture_output=True, text=True)
            if r.returncode:
                r = subprocess.run(["gcc", *base], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[-3000:])
            r = subprocess.run([exe], capture_output=True, text=True, timeout=120, env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0"))
        m = re.search(r"n=(\d+),(\d+),(\d+) worst=(\d+),(\d+),(\d+) outside=(\d+) selftest=(\d+)", r.stdout)
        self.assertIsNotNone(m, r.stdout + r.stderr[-2000:])
        v = list(map(int, m.groups()))
        self.assertEqual(v[:3], [30, 30, 30], m[0])      # усі виклики пішли швидким шляхом
        self.assertLessEqual(max(v[3:6]), 2, m[0])
        self.assertEqual(v[6:], [0, 0], m[0])


@unittest.skipUnless(os.path.isdir(EX), "немає build/extracted")
class TestOverlay(unittest.TestCase):
    def test_only_two_scenes(self):
        with open(os.path.join(EX, "objects.json"), encoding="utf-8") as f:
            objects = json.load(f)
        code = {(o["name"], e["type"]): "\n".join(a["args"][0] for a in e["actions"] if a["kind"] == 7 and a["args"])
                for o in objects for e in o["events"]}
        got = {k: fn(code[k]).count("hm_surf_fx(") for k, fn in hud_anchor.EVENTS.items() if "hm_surf_fx(" in fn(code[k])}
        self.assertEqual(got, {("objCredits", "Create"): 4, ("objCredits", "Step"): 4, ("objDateRewind", "Create"): 2})


@unittest.skipUnless(os.path.isfile(SIM), "немає build/pc/hm_gssim")
class TestScenes(unittest.TestCase):
    def scene(self, room):
        r = subprocess.run([SIM, "400", "--quiet", "--layout", "ps", "--mode", "4", "--no-raster", "--goto", "340:" + room],
                           cwd=ROOT, capture_output=True, text=True, timeout=120)
        self.assertEqual(r.returncode, 0, r.stderr[-500:])
        return re.findall(r"surface id=\d+ 1200x768 soft store=(\d+x\d+)", r.stdout)

    def test_reduced_storage(self):
        self.assertEqual(self.scene("rmCredits"), ["200x128", "200x128"])
        self.assertEqual(self.scene("rmRewind"), ["400x256"])


if __name__ == "__main__":
    unittest.main()
