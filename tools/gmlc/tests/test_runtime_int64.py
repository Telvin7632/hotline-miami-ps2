"""64-бітні перетворення рантайму без double-хелперів libgcc (src/gm/value.c: gm_u64_to_real,
gm_real_to_i64) — звірка з нативними приведеннями хост-компілятора в режимі float.

    python3 -I -m unittest discover -s tools/gmlc/tests -v
"""

import os
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))

PROG = r"""
#include <stdio.h>
#include "gm.h"
gm_real gm_u64_to_real(unsigned long long u);
long long gm_real_to_i64(gm_real r);
void gm_runtime_error(const char *m) { (void)m; }
int main(void) {
    static const unsigned long long u[] = { 0ull, 1ull, 65535ull, 65536ull, 16777215ull, 16777216ull, 16777217ull,
        4294967295ull, 4294967296ull, 1099511627776ull, 6442450944ull, 123456789012345ull, 18446744073709551615ull };
    static const float r[] = { 0.0f, 0.75f, -0.75f, 1.0f, -1.0f, 65535.5f, 65536.0f, 8388607.5f, -8388607.5f,
        16777216.0f, 4294967296.0f, -4294967296.0f, 1099511627776.0f, 8.9e15f, -8.9e15f, 123456.0f * 1000.0f };
    unsigned k, bad = 0;
    for (k = 0; k < sizeof u / sizeof u[0]; k++)
        if (gm_u64_to_real(u[k]) != (float)u[k]) { bad++; printf("u64 %llu\n", u[k]); }
    for (k = 0; k < sizeof r / sizeof r[0]; k++)
        if (gm_real_to_i64(r[k]) != (long long)r[k]) { bad++; printf("i64 %lld vs %lld\n", gm_real_to_i64(r[k]), (long long)r[k]); }
    printf("bad=%u\n", bad);
    return 0;
}
"""


@unittest.skipUnless(shutil.which("gcc"), "gcc not found")
class TestRuntimeInt64(unittest.TestCase):
    def test_conversions_match_native(self):
        tmp = tempfile.mkdtemp(prefix="gm_i64_")
        try:
            src = os.path.join(tmp, "t.c")
            with open(src, "w") as f:
                f.write(PROG)
            exe = os.path.join(tmp, "t")
            r = subprocess.run(["gcc", "-std=c99", "-O1", "-I", os.path.join(ROOT, "src", "gm"), src,
                                os.path.join(ROOT, "src", "gm", "value.c"),
                                os.path.join(ROOT, "src", "gm", "alloc_log.c"), "-lm", "-o", exe],
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[:2000])
            out = subprocess.run([exe], capture_output=True, text=True, timeout=10).stdout
            self.assertEqual(out.strip().splitlines()[-1], "bad=0", out)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    unittest.main()
