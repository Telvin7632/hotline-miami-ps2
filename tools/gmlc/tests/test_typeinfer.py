"""Типізований код транспілятора (R1.9.2): аналіз типів (typeinfer.py), списки рядкових функцій і gm_typed.h.

Хибне «число» означало б, що рядок гри мовчки стає нулем, тому перевіряється кожне припущення аналізу: що рантайм
повертає рядок лише з перелічених функцій, що прямі записи полів — ті самі, що в gm_iset, і що типізовані
вбудовані функції дають біт у біт те саме, що gmb_*."""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(os.path.dirname(HERE))
ROOT = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)

from gmlc import typeinfer  # noqa: E402
from gmlc.codegen_c import TYPED_BUILTINS, cident, transpile_snippets  # noqa: E402

RUNTIME = ("builtins.c", "draw.c", "external.c", "paths.c", "sound.c", "vfs.c", "runtime.c", "padmap.c")
STRINGY = re.compile(r"\bmkstr\(|\bmk\(|\.s\s*=[^=]|return argv\[|return s_empty_string\(|gm_str_lit\(|return v;")


def read(*p):
    with open(os.path.join(ROOT, *p), encoding="utf-8") as f:
        return f.read()


def builtin_bodies():
    """{ім'я: тіло} усіх BI(…) / BIT(…) рантайму; тіло — до парної дужки."""
    out = {}
    for f in RUNTIME:
        s = read("src", "gm", f)
        for m in re.finditer(r"^(?:HM_TAIL )?(?:BIT?\((\w+)\)|GMValue gmb_(\w+)\([^)]*\)) \{", s, re.M):
            i, depth = m.end() - 1, 0
            for j in range(i, len(s)):
                depth += {"{": 1, "}": -1}.get(s[j], 0)
                if depth == 0:
                    break
            out[m.group(1) or m.group(2)] = s[i:j + 1]
    return out


def types_of(snippets):
    return transpile_snippets(snippets)


class TestInference(unittest.TestCase):
    def body(self, code, name):
        return code.split(f"gms_{cident(name)}(GMCtx *ctx) {{", 1)[1].split("\n}\n", 1)[0]

    def test_numeric_and_string_variables(self):
        _, code, sym = transpile_snippets({
            "init": 'hp = 3 name = "a" global.score2 = 1 global.title = name mix = 1',
            "other_writer": 'mix = "s"',
            "use": "log(hp + 1) log(name + name) log(mix + 1) log(global.score2 * 2) log(global.title = name)",
        })
        t = sym.types
        self.assertEqual([t.inst_type(n) for n in ("hp", "name", "mix")], [0, 1, 1])
        self.assertEqual([t.glob_type(n) for n in ("score2", "title")], [0, 1])
        use = self.body(code, "use")
        self.assertIn("gmn_add(gmn_iget(", use)
        self.assertIn("gm_add(GM_IGET(", use)
        self.assertIn("gmn_mul(gmn_gget(", use)

    def test_string_reaches_variable_through_calls_arrays_and_fields(self):
        _, _, sym = transpile_snippets({
            "ret": 'if argument0 return "x" return 1',
            "arg": "stored = argument1",
            "main": 'a = ret(0) arg(1, "z") b[3] = "q" objA.c = "w" d = b[0] global.e = 1 global.f = c',
            "copy": "g = a h = stored k = global.f",
        })
        t = sym.types
        self.assertEqual({n: t.inst_type(n) for n in "abcdghk"}, dict.fromkeys("abcdghk", 1))
        self.assertEqual(t.inst_type("stored"), 1)
        self.assertEqual(t.glob_type("e"), 0)

    def test_same_name_in_instance_and_global_is_joined(self):
        _, _, sym = transpile_snippets({"a": 'global.v = "s"', "b": "v = 1 log(v)"})
        self.assertEqual(sym.types.inst_type("v"), 1)   # obj.v з obj = global пише в глобальну

    def test_string_repeat_and_concat(self):
        _, _, sym = transpile_snippets({"a": 'p = 3 * "ab" q = "a" + "b" r = "a" + 1 s = "a" * 2 u = -"a"'})
        self.assertEqual([sym.types.inst_type(n) for n in "pqrsu"], [1, 1, 0, 0, 0])   # r, s, u — помилка типу, 0

    def test_script_execute_is_rejected(self):
        with self.assertRaises(ValueError):
            transpile_snippets({"a": "script_execute(0, 1)"})


class TestRuntimeAgreesWithLists(unittest.TestCase):
    def test_only_listed_builtins_return_strings(self):
        bodies = builtin_bodies()
        self.assertGreater(len(bodies), 180)
        listed = typeinfer.STRING_BUILTINS | typeinfer.JOIN_BUILTINS | typeinfer.LIST_GET
        for name in ("hm_rows", "hm_line", "hm_fit_text", "string", "choose"):   # усі форми: BI, BIT, HM_TAIL
            self.assertIn(name, bodies)
        found = {n for n, b in bodies.items() if STRINGY.search(b)}
        self.assertEqual(sorted(found - listed), [], "функція може повернути рядок, а typeinfer.py вважає її числовою")

    @unittest.skipUnless(os.path.isfile(os.path.join(ROOT, "build", "game", "gm_builtin_stubs.c")), "build/game missing")
    def test_unimplemented_builtins_return_number(self):
        self.assertIsNone(STRINGY.search(read("build", "game", "gm_builtin_stubs.c")))   # слабкі заглушки

    def test_direct_field_writes_match_gm_iset(self):
        inl = read("src", "gm", "gm_inst_inl.h")
        body = re.search(r"static inline void gmn_iset\(.*?\) \{(.*?)\n\}\n", inl, re.S).group(1)
        rt = re.search(r"\nvoid gm_iset\(.*?\) \{(.*?)\n\}\n", read("src", "gm", "runtime.c"), re.S).group(1)
        cases = re.findall(r"case (GMV_\w+): (in->\w+ = r; return;)", body)
        self.assertGreaterEqual(len(cases), 10)
        for var, stmt in cases:
            with self.subTest(var=var):
                self.assertIn(f"case {var}: {stmt.replace('= r;', '= v.r;')}", rt)
        self.assertIn("default: gm_iset(in, var, gm_num(r)); return;", body)

    def test_ee_operand_order_is_pinned(self):
        h = read("src", "gm", "gm_typed.h")
        for op, order in (("add.s", "%0,%1,%2"), ("sub.s", "%0,%1,%2"), ("mul.s", "%0,%2,%1"), ("div.s", "%0,%1,%2")):
            self.assertIn(f'__asm__("{op} {order}"', h)


CHECK_C = r"""
#include "gm_ids.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "rt.h"
gm_real gm_merge_color_full(gm_real k1, gm_real k2, gm_real a);   /* draw.c */
const unsigned char *gm_masks, *gm_masks_z;   /* те, що дає hm_headless */
void ir_room_start(void) {}
static unsigned s_r = 12345;
static gm_real rnd(void) {
    static const gm_real edge[] = {0, -0.0f, 0.5f, -0.5f, 1, -1, 1.5f, 2.5f, -2.5f, 255, 360, 720, 0.49999997f, 16777215, 65280,
                                   8388607.5f, -8388608, 8388608, 1e9f, -3e9f, 0.1f, 1.025f, -0.3f, 1e-9f};
    s_r = s_r * 1103515245u + 12345u;
    if ((s_r >> 28) < 4) return edge[(s_r >> 8) % (sizeof edge / sizeof edge[0])];
    return ((gm_real)(int)((s_r >> 8) & 0xFFFFF) - 524288.0f) / (gm_real)(1 << ((s_r >> 4) & 15));
}
static int same(gm_real a, gm_real b) { return !memcmp(&a, &b, sizeof a); }
int typed_check(void) {
    GMCtx c; long k; int bad[10] = {0};
    static const gm_real mul[] = {1, 9, 0.2f, 12, 30, 7, -1, 0}, amts[] = {0, 1, 0.5f, 0.25f, 0.75f, 0.49999997f, 1.0f / 255, 254.0f / 255};
    memset(&c, 0, sizeof c);
    /* таблиця cos (runtime.c: gm_dcos): порожня, влучання, витіснення — завжди те саме, що cosf без неї (і «fudge» раннера); кути — як у objDanceFloor */
    bad[8] += !same(gmn_lengthdir_x(3, 0), 3) || !same(gmn_lengthdir_x(3, -0.0f), 3) || !same(gmn_lengthdir_x(3, 0), 3);
    for (k = 0; k < 1500000; k++) {
        gm_real sd = (gm_real)(int)(k / 900) + (gm_real)(int)(k % 18) * 8, len = rnd(), d = sd * mul[k % 8];
        if (k % 11 == 0) d = rnd();
        bad[8] += !same(gmn_lengthdir_x(len, d), gmn_fudge(gmn_mulf(len, cosf(gm_deg2rad_dir(d))))) || !same(gm_dir_cos(d), cosf(gm_deg2rad_dir(d)));
    }
    /* швидкий шлях merge_color — усі пари складових 0..255 з кожною часткою, і межі, де він передає роботу повному */
    for (k = 0; k < 65536 * 24; k++) {
        int u = (int)(k & 255), v = (int)((k >> 8) & 255), n = (int)(k >> 16);
        gm_real c1 = (gm_real)(u | v << 8 | (255 - u) << 16), c2 = (gm_real)(v | u << 8 | (255 - v) << 16);
        gm_real a = n < 8 ? amts[n] : (rnd(), (gm_real)(int)(s_r >> 8) / (gm_real)(1 << 24));
        if (n == 23) { c1 = rnd(); c2 = (u & 1) ? 16777216.0f : rnd(); a = a * 1.2f - 0.1f; }
        if (n == 22) c1 = (gm_real)(u * 256 + v) * 0.5f;
        bad[9] += !same(gm_merge_color_full(c1, c2, a), gmn_merge_color(c1, c2, a));
    }
    /* запис вводу до версії 19 — без «fudge» */
    gm_rec_ver = 18;
    for (k = 0; k < 100000; k++) { gm_real len = rnd(), d = rnd(); bad[8] += !same(gmn_lengthdir_x(len, d), gmn_mulf(len, cosf(gm_deg2rad_dir(d)))); }
    gm_rec_ver = GM_REC_LIVE;
    for (k = 0; k < 2000000; k++) {
        gm_real p[4] = {rnd(), rnd(), rnd(), rnd()}, amt = (gm_real)((int)(s_r >> 9) % 1300) / 1000.0f - 0.1f;
        GMValue v[4] = {gm_num(p[0]), gm_num(p[1]), gm_num(p[2]), gm_num(p[3])}, m[3] = {v[0], v[1], gm_num(amt)};
        bad[0] += !same(gmb_floor(&c, 1, v).r, gmn_floor(p[0]));
        bad[1] += !same(gmb_abs(&c, 1, v).r, gmn_abs(p[0]));
        bad[2] += !same(gmb_lengthdir_x(&c, 2, v).r, gmn_lengthdir_x(p[0], p[1]));
        bad[3] += !same(gmb_lengthdir_y(&c, 2, v).r, gmn_lengthdir_y(p[0], p[1]));
        bad[4] += !same(gmb_point_distance(&c, 4, v).r, gmn_point_distance(p[0], p[1], p[2], p[3]));
        bad[5] += !same(gmb_merge_color(&c, 3, m).r, gmn_merge_color(p[0], p[1], amt));
        bad[6] += !same(gm_mul(v[0], v[1]).r, gmn_mul(p[0], p[1])) || !same(gm_add(v[0], v[1]).r, gmn_add(p[0], p[1]))
               || !same(gm_sub(v[0], v[1]).r, gmn_sub(p[0], p[1])) || (p[1] != 0 && !same(gm_div(v[0], v[1]).r, gmn_div(p[0], p[1])));
        bad[7] += (gm_eq(v[0], v[1]).r != gmn_eq(p[0], p[1])) || (gm_ne(v[0], v[1]).r != gmn_ne(p[0], p[1]))
               || (gm_lt(v[0], v[1]).r != gmn_lt(p[0], p[1])) || (gm_le(v[0], v[1]).r != gmn_le(p[0], p[1]))
               || (gm_gt(v[0], v[1]).r != gmn_gt(p[0], p[1])) || (gm_ge(v[0], v[1]).r != gmn_ge(p[0], p[1]))
               || (gm_eq(v[0], v[0]).r != gmn_eq(p[0], p[0])) || (gm_truthy(v[0]) != gmn_truthy(p[0]));
    }
    printf("%d %d %d %d %d %d %d %d %d %d\n", bad[0], bad[1], bad[2], bad[3], bad[4], bad[5], bad[6], bad[7], bad[8], bad[9]);
    return 0;
}
"""


@unittest.skipUnless(shutil.which("gcc") and os.path.isfile(os.path.join(ROOT, "build", "game", "gm_ids.h")),
                     "gcc or build/game missing")
class TestTypedBuiltinsBitExact(unittest.TestCase):
    """2 млн наборів аргументів: gmn_* проти gmb_* / gm_* справжнього рантайму (об'єкти зборки hm_headless)."""

    def test_bit_exact(self):
        pc = os.path.join(ROOT, "build", "pc")
        objs = [os.path.join(pc, d, f) for d in (os.path.join("src", "gm"), os.path.join("build", "game"))
                for f in sorted(os.listdir(os.path.join(pc, d))) if f.endswith(".o")]
        objs.append(os.path.join(pc, "src", "platform", "pc", "plat_null.o"))
        if not all(map(os.path.isfile, objs)):
            self.skipTest("hm_headless не зібрано (make -f Makefile.pc)")
        with tempfile.TemporaryDirectory(prefix="gmlc_typed_") as td:
            src, exe = os.path.join(td, "t.c"), os.path.join(td, "t")
            with open(src, "w", encoding="utf-8") as f:
                f.write(CHECK_C + "int main(void) { return typed_check(); }\n")
            cmd = ["gcc", "-std=gnu99", "-O1", "-DGM_INST_INLINE", "-I", os.path.join(ROOT, "src", "gm"),
                   "-I", os.path.join(ROOT, "build", "game"), src, *objs, "-lz", "-lm", "-o", exe]
            r = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[-3000:])
            out = subprocess.run([exe], capture_output=True, text=True, timeout=120).stdout.split()
        self.assertEqual(out[-10:], ["0"] * 10)

    def test_every_typed_builtin_is_declared(self):
        h = read("src", "gm", "gm_typed.h")
        for name, (fn, argc, ctx, _) in TYPED_BUILTINS.items():
            with self.subTest(name=name):
                m = re.search(rf"\b{fn}\(([^)]*)\);", h)
                self.assertIsNotNone(m)
                self.assertEqual(len(m.group(1).split(",")), argc + (1 if ctx else 0))


if __name__ == "__main__":
    unittest.main()
