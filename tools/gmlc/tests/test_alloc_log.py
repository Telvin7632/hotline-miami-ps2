"""Спільний журнал відмов розподілу пам'яті (src/gm/alloc_log.c, R1.9.3): лічильник, останнє місце, проріджування.

    python3 -I -m unittest discover -s tools/gmlc/tests -p "test_alloc_log.py" -v
"""
import os
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
GM = os.path.join(ROOT, "src", "gm")

PROG = r"""
#include <stdio.h>
#include "alloc_log.h"
int main(void) {
    int k;
    printf("before %lu %s\n", gm_alloc_fail_count(), gm_alloc_fail_last());
    for (k = 1; k <= 600; k++) gm_alloc_fail(k == 600 ? "last site" : "site", (unsigned long)k);
    printf("after %lu %s\n", gm_alloc_fail_count(), gm_alloc_fail_last());
    return 0;
}
"""


class AllocLogTest(unittest.TestCase):
    def test_count_last_and_thinning(self):
        if not shutil.which("gcc"):
            self.skipTest("gcc")
        tmp = tempfile.mkdtemp(prefix="hm_alog_")
        try:
            src = os.path.join(tmp, "t.c")
            with open(src, "w") as f:
                f.write(PROG)
            exe = os.path.join(tmp, "t")
            r = subprocess.run(["gcc", "-std=c99", "-Wall", "-Wextra", "-I", GM, src, os.path.join(GM, "alloc_log.c"),
                                "-o", exe], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.stdout.splitlines(), ["before 0 -", "after 600 last site"])
            lines = run.stderr.splitlines()
            # перші 16 — кожна, далі кожна 256-та (256, 512)
            nums = [int(ln.split("#")[1].split(":")[0]) for ln in lines]
            self.assertEqual(nums, list(range(1, 17)) + [256, 512], lines)
            self.assertEqual(lines[0], "[mem] alloc fail #1: site (1 B)")
            self.assertTrue(lines[15].endswith("(16 B) (further: every 256th)"), lines[15])
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    unittest.main()
