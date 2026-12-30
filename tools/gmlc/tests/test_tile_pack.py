"""Стиснення холодних тайлів програмних поверхонь (soft_surf.c: ss_pack_cold): коли RAM мало, кадр той самий.

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_tile_pack.py" -v

rmHouse4Middle (Hot & Heavy) — найбільша потреба в тайлах: у грі автора (play14) 1892 відмови пам'яті й кімната без підлоги після
повернення з іншого поверху. Тут той самий шлях у hm_gssim: на поверх вище й назад, область тайлів — звичайна і мала (--ram-kb).
"""

import os
import re
import subprocess
import unittest
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
SIM = os.path.join(ROOT, "build", "pc", "hm_gssim")
PRESS = ",".join(f"A@{f}" for f in range(20, 381, 20))   # меню й маска


def run(*extra):
    r = subprocess.run([SIM, "1104", "--quiet", "--layout", "ps", "--goto", "340:rmHouse4Middle", "--press", PRESS,
                        "--carry", "700:rmHouse4Upstairs", "--carry", "1000:rmHouse4Middle", "--raster-from", "1095",
                        "--frame-hash", "1100-1102", *extra], cwd=ROOT, capture_output=True, text=True, timeout=240)
    m = re.search(r"стискань (\d+), розпакувань (\d+), відмов (\d+)", r.stdout)
    return r.returncode, re.findall(r"^.*hash.*$", r.stdout, re.M), tuple(map(int, m.groups())) if m else (0, 0, 0)


# malloc двічі не дає місця під буфер знімка — далі дає; тим часом стискаються тайли, а знімок має вийти цілим
SNAP = r"""
#include <stdio.h>
#include <stdlib.h>
#include "soft_surf.h"
unsigned plat_gs_opt_off;
void *__real_malloc(size_t n);
static int s_deny;
void *__wrap_malloc(size_t n) { if (n > 65536u && n < 70000u && s_deny > 0) { s_deny--; return 0; } return __real_malloc(n); }
int main(void) {
    SoftSurf *a = ss_create(256, 256, 1.0f), *b = ss_create(256, 256, 1.0f), *c;
    SSSnap *p;
    unsigned n, kb, bad = 0;
    unsigned long packs, unpacks;
    int k, i, x, y, own;
    for (k = 0; k < 4; k++) {
        unsigned *q = ss_tile_writable(&a->tiles[k]);
        for (i = 0; i < SS_TILE * SS_TILE; i++) q[i] = 0x80000000u | (unsigned)(i >> 7) * 77u;
        q = ss_tile_writable(&b->tiles[k]);
        for (i = 0; i < SS_TILE * SS_TILE; i++) q[i] = 0x80000000u | (unsigned)(i & 127) * 991u;
    }
    ss_frame(50);
    s_deny = 2;
    p = ss_snap_create(b, 0);
    ss_pack_stats(&n, &kb, &packs, &unpacks);
    c = p ? ss_snap_expand(p) : 0;
    own = b->tiles[0].packed + b->tiles[1].packed + b->tiles[2].packed + b->tiles[3].packed;
    for (k = 0; k < 4; k++) if (b->tiles[k].packed) ss_tile_unpack(&b->tiles[k]);   /* ss_pixel стиснених не читає */
    for (y = 0; c && y < 256; y++) for (x = 0; x < 256; x++) bad += ss_pixel(c, x, y) != ss_pixel(b, x, y);
    printf("snap=%d packs=%lu own=%d bad=%u\n", p != 0, packs, own, bad);
    return 0;
}
"""

# Купі нікуди рости, вільного всередині немає (ra_test_heap_tiles(0)): копії лягають у сторінки — тайли, що самі щойно стиснулись; а коли
# більше місця просить купа (ra_test_sbrk — як _sbrk на EE), холодні тайли стискаються заради неї. Пікселі після всього — ті самі.
PAGES = r"""
#include <stdio.h>
#include <stdlib.h>
#include "soft_surf.h"
#include "ram_split.h"
unsigned plat_gs_opt_off;
static int hook(int step) { if (step && !ss_pack_for_heap()) return 0; while (ss_compact()) ; return 1; }
static unsigned want(int k, int i) { return 0x80000000u | ((unsigned)(i >> 7) * 77u + (unsigned)(i & 127) / 16u * 991u + (unsigned)k * 5u) % 0xFFFFFFu; }
int main(void) {
    SoftSurf *a;
    unsigned n, kb, tiles, gap, lo, bad = 0;
    unsigned long packs, unpacks, room = 40ul * 65600ul + 512ul * 1024ul;
    int k, i, grown = 0;
    ra_test_region(malloc(room + 64u), room);
    ra_test_heap_tiles(0);
    a = ss_create(128 * 8, 128 * 12, 1.0f);              /* 96 тайлів, місця — на 40 */
    for (k = 0; k < 96; k++) {
        unsigned *q;
        ss_frame(10 + 2 * k);
        q = ss_tile_writable(&a->tiles[k]);
        if (!q) { printf("fail %d\n", k); return 1; }
        for (i = 0; i < SS_TILE * SS_TILE; i++) q[i] = want(k, i);
    }
    ss_frame(1000);
    ra_stats(&tiles, &gap, &lo);
    ra_brk_hook = hook;
    grown = ra_test_sbrk((long)gap * 1024 + 20 * 65600) != (void *)-1;   /* ще на 20 тайлів більше, ніж вільно */
    ss_pack_stats(&n, &kb, &packs, &unpacks);
    for (k = 0; k < 96; k++) {
        ss_frame(1010 + 2 * k);
        if (a->tiles[k].packed && !ss_tile_unpack(&a->tiles[k])) { bad += 100000; continue; }
        for (i = 0; i < SS_TILE * SS_TILE; i++) bad += a->tiles[k].px[i] != want(k, i);
    }
    ss_free(a);
    ss_free_deferred();
    ss_pack_stats(&k, &kb, &packs, &unpacks);
    ra_stats(&tiles, &gap, &lo);
    printf("grown=%d packed=%d bad=%u failures=%lu left=%d tiles=%u\n", grown, n > 56, bad, ss_alloc_failures(), k, tiles);
    return 0;
}
"""


class TestSnapshotMemory(unittest.TestCase):
    def test_packed_copies_live_in_pages(self):
        self.assertEqual(self.build(PAGES), "grown=1 packed=1 bad=0 failures=0 left=0 tiles=0")

    def test_snapshot_packs_tiles(self):
        """Стискаються й тайли самої поверхні (own=2) — тоді знімок бере їхню стиснену копію, пікселі ті самі."""
        self.assertEqual(self.build(SNAP, "-Wl,--wrap=malloc"), "snap=1 packs=2 own=2 bad=0")

    def test_pause_in_largest_room(self):
        """Пауза в HIGHBALL (play17): підлога кімнати стиснена, бо розпакованою не вміщається, — знімок не має її розпаковувати.
        Було: «surface snapshot: out of memory», і підлога після паузи зникала."""
        def pause(*extra):
            r = subprocess.run([SIM, "760", "--quiet", "--layout", "ps", "--goto", "340:rmHighballer", "--press",
                                PRESS + ",A@400,A@420,A@440,LX=32767@460-560,RT=255@460-590,START@600-603,START@680-683",
                                "--no-raster", "--surf-hash", "740-741", *extra], cwd=ROOT, capture_output=True, text=True, timeout=240)
            m = re.search(r"стискань (\d+), розпакувань (\d+), відмов (\d+)", r.stdout)
            return r.returncode, re.findall(r"surfhash f=\d+ n=\d+ h=\w+", r.stdout + r.stderr), tuple(map(int, m.groups())) if m else (0, 0, 0)
        rc, full, _ = pause()
        rc2, low, (packs, _, fails) = pause("--ram-kb", "5120")
        self.assertEqual((rc, rc2, fails), (0, 0, 0))
        self.assertGreater(packs, 50)
        self.assertTrue(full)
        self.assertEqual(low, full)

    def build(self, code, *flags):
        import shutil
        import tempfile
        if not shutil.which("gcc"):
            self.skipTest("gcc missing")
        ps2, gm = os.path.join(ROOT, "src", "platform", "ps2"), os.path.join(ROOT, "src", "gm")
        with tempfile.TemporaryDirectory(prefix="hm_snap_") as tmp:
            src, exe = os.path.join(tmp, "m.c"), os.path.join(tmp, "snap")
            with open(src, "w", encoding="utf-8") as f:
                f.write(code)
            r = subprocess.run(["gcc", "-std=gnu99", "-O1", "-g", "-Wall", *flags, "-I" + ps2, "-I" + gm, "-o", exe, src]
                               + [os.path.join(ps2, n) for n in ("soft_surf.c", "ram_split.c", "texstore.c")]
                               + [os.path.join(gm, "alloc_log.c"), "-lz", "-lm"], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[-3000:])
            r = subprocess.run([exe], capture_output=True, text=True, timeout=60)
        self.assertEqual(r.returncode, 0, r.stdout[-300:] + r.stderr[-500:])
        return r.stdout.strip()


@unittest.skipUnless(os.path.isfile(SIM), "немає build/pc/hm_gssim (make -f Makefile.pc)")
class TestTilePack(unittest.TestCase):
    def test_floor_survives_return_with_little_ram(self):
        with ThreadPoolExecutor(2) as ex:
            (rc0, full, p0), (rc1, small, p1) = ex.map(lambda a: run(*a), ((), ("--ram-kb", "7168")))
        self.assertEqual((rc0, rc1), (0, 0))
        self.assertGreaterEqual(len(full), 3)
        self.assertEqual(p0, (0, 0, 0))        # без нестачі стиснення не працює
        self.assertEqual(small, full)          # ті самі кадри
        self.assertGreater(p1[0], 0)           # стиснення справді було
        self.assertEqual(p1[2], 0)             # і жодної відмови

    def test_exposed_floor_with_little_ram(self):
        """rmEurogamer (D-95), 1500×640 — найбільша кімната гри: у PCSX2 було 34 відмови на вході."""
        def exposed(*extra):
            r = subprocess.run([SIM, "458", "--quiet", "--layout", "ps", "--autoA", "20", "--goto", "340:rmEurogamer", "--raster-from", "450",
                                "--frame-hash", "455-457", *extra], cwd=ROOT, capture_output=True, text=True, timeout=240)
            m = re.search(r"стискань (\d+), розпакувань (\d+), відмов (\d+)", r.stdout)
            return re.findall(r"^.*hash.*$", r.stdout, re.M), tuple(map(int, m.groups())) if m else (0, 0, 0)
        with ThreadPoolExecutor(2) as ex:
            (full, p0), (small, p1) = ex.map(lambda a: exposed(*a), ((), ("--ram-kb", "6144")))
        self.assertGreaterEqual(len(full), 3)
        self.assertEqual(small, full)
        self.assertGreater(p1[0], 50)
        self.assertEqual(p1[2], 0)


if __name__ == "__main__":
    unittest.main()
