"""gm_round і ifloor_exact (src/gm/runtime.c): швидкий шлях без програмної floorf (R1.9.1) дає побітово той самий результат,
що й колишня формула (R_FLOOR / R_FMOD), у float і double.

Тіло gm_round береться прямо з runtime.c (від `gm_real gm_round(` до наступної функції), компілюється поруч з еталоном —
колишньою формулою — і звіряється побітово (знак нуля, NaN — за бітами) на вибірці: цілі й півцілі в обох знаках, межі
2^23 / 2^24 / 2^30 / 2^31, дробові з кроком 1/64, псевдовипадкові біти float / double, ±0, ±inf, NaN."""
import os
import re
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))

HARNESS = r"""
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#ifdef GM_REAL_DOUBLE
typedef double gm_real;
#define RF(x) x
#define R_FLOOR floor
#define R_FMOD fmod
typedef uint64_t bits_t;
#else
typedef float gm_real;
#define RF(x) x##f
#define R_FLOOR floorf
#define R_FMOD fmodf
typedef uint32_t bits_t;
#endif
static gm_real ref_round(gm_real r) {   /* колишня формула gm_round */
    gm_real f = R_FLOOR(r), d = r - f;
    if (d > (gm_real)RF(0.5)) return f + 1;
    if (d < (gm_real)RF(0.5)) return f;
    return (R_FMOD(f, (gm_real)2) == 0) ? f : f + 1;
}
/* GM_ROUND_BODY */
/* IFLOOR_BODY */
static int ref_ifloor_ok(gm_real r) { return r > -2147483648.0 && r < 2147483647.0; }   /* (int)floor визначено */
static bits_t bits(gm_real v) { bits_t b; memcpy(&b, &v, sizeof b); return b; }
static gm_real from_bits(bits_t b) { gm_real v; memcpy(&v, &b, sizeof v); return v; }
static unsigned long bad, n;
static void check(gm_real r) {
    gm_real a = gm_round(r), b = ref_round(r);
    n++;
    if (bits(a) != bits(b) && !(a != a && b != b)) {
        if (bad < 10) printf("MISMATCH r=%.17g new=%.17g ref=%.17g\n", (double)r, (double)a, (double)b);
        bad++;
    }
    if (ref_ifloor_ok(r) && ifloor_exact(r) != (int)R_FLOOR(r)) {
        if (bad < 10) printf("IFLOOR MISMATCH r=%.17g new=%d ref=%d\n", (double)r, ifloor_exact(r), (int)R_FLOOR(r));
        bad++;
    }
}
int main(void) {
    long k;
    unsigned long long x = 0x9E3779B97F4A7C15ull;
    static const double edges[] = { 8388608.0, 16777216.0, 1073741824.0, 2147483648.0, 4294967296.0, 1e12 };
    unsigned e;
    check((gm_real)0); check(-(gm_real)0); check((gm_real)INFINITY); check(-(gm_real)INFINITY); check((gm_real)NAN);
    for (k = -200000; k <= 200000; k++) {   /* дробові з кроком 1/64 — і половинки, і цілі */
        check((gm_real)k / (gm_real)64);
    }
    for (e = 0; e < sizeof edges / sizeof edges[0]; e++) {
        for (k = -40; k <= 40; k++) {
            gm_real base = (gm_real)edges[e];
            check(base + (gm_real)k * (gm_real)0.5); check(-base + (gm_real)k * (gm_real)0.5);
            check(nextafter((double)base, 0.0)); check(-nextafter((double)base, 0.0));
        }
    }
    for (k = 0; k < 4000000; k++) {   /* псевдовипадкові біти */
        bits_t b;
        x ^= x << 13; x ^= x >> 7; x ^= x << 17;
        b = (bits_t)x;
        check(from_bits(b));
    }
    printf("checked=%lu bad=%lu\n", n, bad);
    return bad != 0;
}
"""


@unittest.skipUnless(shutil.which("gcc"), "gcc not found")
class TestRoundExact(unittest.TestCase):
    def test_fast_round_matches_old_formula(self):
        with open(os.path.join(ROOT, "src", "gm", "runtime.c"), encoding="utf-8") as f:
            src = f.read()
        m = re.search(r"gm_real gm_round\(gm_real r\) \{.*?\n\}\n", src, re.S)
        self.assertIsNotNone(m, "gm_round not found in runtime.c")
        body = m.group(0)
        self.assertIn("1073741824", body)   # саме швидкий шлях, а не колишня формула
        mf = re.search(r"static inline int ifloor_exact\(gm_real v\) \{.*?\n\}\n", src, re.S)
        self.assertIsNotNone(mf, "ifloor_exact not found in runtime.c")
        tmp = tempfile.mkdtemp(prefix="gm_round_")
        try:
            c = os.path.join(tmp, "t.c")
            with open(c, "w", encoding="utf-8") as f:
                f.write(HARNESS.replace("/* GM_ROUND_BODY */", body).replace("/* IFLOOR_BODY */", mf.group(0)))
            for mode, flags in (("float", []), ("double", ["-DGM_REAL_DOUBLE"])):
                with self.subTest(mode=mode):
                    exe = os.path.join(tmp, "t_" + mode)
                    # -ffloat-store / без -ffast-math: еталон рахує за IEEE, як і швидкий шлях
                    p = subprocess.run(["gcc", "-std=c99", "-O2", "-Wall", *flags, c, "-lm", "-o", exe],
                                       capture_output=True, text=True)
                    self.assertEqual(p.returncode, 0, p.stderr)
                    r = subprocess.run([exe], capture_output=True, text=True)
                    self.assertEqual(r.returncode, 0, r.stdout)
                    self.assertIn("bad=0", r.stdout)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


HARNESS_INT = r"""
#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
typedef float gm_real;
#define RF(x) x##f
#define R_FLOOR floorf
#define R_FMOD fmodf
/* GM_ROUND_BODY */
/* GM_ROUND_INT_BODY */
int main(void) {
    unsigned long n = 0, bad = 0;
    uint32_t u;
    for (u = 0;; u++) {   /* усі float з |r| < 2^30 (експонента < 157), обидва знаки */
        uint32_t e = (u >> 23) & 0xFFu;
        if (e < 157u) {
            gm_real r;
            int a, b;
            memcpy(&r, &u, 4);
            a = gm_round_int(r);
            b = (int)gm_round(r);
            n++;
            if (a != b) {
                if (bad < 10) printf("MISMATCH bits=%08x r=%.9g int=%d ref=%d\n", (unsigned)u, (double)r, a, b);
                bad++;
            }
        }
        if (u == 0xFFFFFFFFu) break;
    }
    printf("checked=%lu bad=%lu\n", n, bad);
    return bad != 0;
}
"""


@unittest.skipUnless(shutil.which("gcc"), "gcc not found")
class TestRoundIntExact(unittest.TestCase):
    """gm_round_int (src/gm/rt.h, цілі операції над бітами float) = (int)gm_round для кожного float з |r| < 2^30
    (повний перебір ≈ 2.6 млрд; решта — той самий колишній шлях у самій функції). На EE — round_selftest (PS2 DEBUG=1)."""

    def test_round_int_matches_int_of_gm_round_exhaustive(self):
        with open(os.path.join(ROOT, "src", "gm", "runtime.c"), encoding="utf-8") as f:
            src = f.read()
        with open(os.path.join(ROOT, "src", "gm", "rt.h"), encoding="utf-8") as f:
            hdr = f.read()
        m = re.search(r"gm_real gm_round\(gm_real r\) \{.*?\n\}\n", src, re.S)
        mi = re.search(r"static inline int gm_round_int\(gm_real r\) \{.*?\n\}\n", hdr, re.S)
        self.assertIsNotNone(m, "gm_round not found in runtime.c")
        self.assertIsNotNone(mi, "gm_round_int not found in rt.h")
        tmp = tempfile.mkdtemp(prefix="gm_round_int_")
        try:
            c = os.path.join(tmp, "t.c")
            exe = os.path.join(tmp, "t")
            with open(c, "w", encoding="utf-8") as f:
                f.write(HARNESS_INT.replace("/* GM_ROUND_BODY */", m.group(0))
                        .replace("/* GM_ROUND_INT_BODY */", mi.group(0)))
            p = subprocess.run(["gcc", "-std=c99", "-O2", "-Wall", c, "-lm", "-o", exe], capture_output=True, text=True)
            self.assertEqual(p.returncode, 0, p.stderr)
            r = subprocess.run([exe], capture_output=True, text=True, timeout=600)
            self.assertEqual(r.returncode, 0, r.stdout)
            self.assertIn("bad=0", r.stdout)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    unittest.main()
