"""Тести транспілятора виконанням: GML → C → gcc → запуск → порівняння з очікуваним за правилами GML.

    python3 -I -m unittest discover -s tools/gmlc/tests -v

Очікувані значення виведено з семантики GML (порядок обчислення зліва направо, switch з
провалюванням, continue у do-until переходить до умови тощо), а не з поведінки генератора.
Місця, де GM 7.0 відрізняється від GM8, звірено за раннером: docs/GM7_RUNNER.md, розділи 5 і 13.
"""

import os
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(os.path.dirname(HERE))
ROOT = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)

from gmlc.codegen_c import cident, transpile_snippets  # noqa: E402

CASES = {
    # --- globalvar — інструкція (раннер GM 7.0: 0x529974 / 0x5299fc; OpenGMK Instruction::GlobalVar): до її виконання ім'я без global. —
    # змінна інстанса, після — глобальна; власна змінна інстанса при цьому не зникає
    "globalvar_at_runtime": ("with objA {gvq=x gva[1]=x*10} with objA {log(gvq) log(gva[1])} declgv() with objA {gvq=x gva[1]=x*10} "
                             "with objA {log(gvq) log(gva[1])} log(global.gvq) log(objA.gvq)",
                             ["1", "10", "2", "20", "2", "20", "2", "20", "2", "1"]),
    "globalvar_static": ("log(declgs()) log(global.gvs) with objA log(gvs)", ["4", "4", "4", "4"]),   # присвоює лише оголошення
    # --- порядок обчислення
    "order_binary": ("log(rnd()*10 + rnd())", ["12"]),
    "order_args": ("show2(rnd(), rnd())", ["1", "2"]),
    "read_before_call": ("x = 5 log(x + setx())", ["5"]),
    "no_short_circuit": ("if 0 and rnd() log(9) log(rnd())", ["2"]),          # OpenGMK: без короткого замикання
    # --- керування потоком
    "switch_fallthrough": ("switch 2 {case 1: log(1) case 2: log(2) case 3: log(3) break; case 4: log(4) default: log(9)}",
                           ["2", "3"]),
    "switch_default": ("switch 7 {case 1: log(1) default: log(9) case 8: log(8)}", ["9", "8"]),
    "switch_string": ('switch "b" {case "a": log(1) break; case "b": log(2) break;}', ["2"]),
    "do_until_continue": ("i=0 do { i+=1 if i=2 continue log(i) } until i>=3", ["1", "3"]),
    "for_continue": ("for (i=0; i<4; i+=1) { if i=1 continue log(i) }", ["0", "2", "3"]),
    "while_break": ("i=0 while true { i+=1 if i>2 break } log(i)", ["3"]),
    "repeat_round": ("n=0 repeat(2.5) n+=1 log(n) n=0 repeat(3.5) n+=1 log(n)", ["2", "4"]),   # банківське
    "exit_stops": ("log(1) exit log(2)", ["1"]),
    # --- with / other / поля
    "with_object": ("with objA log(x)", ["1", "2"]),
    "with_break": ("with objA { if x=2 break log(x) } log(0)", ["1", "0"]),
    "with_other": ("with objB log(other.x)", ["7"]),
    # with <ціль> solid = <стала> → gm_with_set_solid; з var solid — локальна змінна, інстанси не змінюються
    "with_set_solid": ("with objA solid=1 with objA log(solid) with objB log(solid) with objA {solid=0} with objA log(solid)",
                       ["1", "1", "0", "0", "0"]),
    "with_solid_local": ("var solid; solid=5 with objA solid=1 log(solid) log(objA.solid)", ["1", "0"]),
    "field_compound": ("self.v = 1 self.v += 2 log(v)", ["3"]),
    "global_compound": ("global.g = 4 global.g *= 2 log(global.g)", ["8"]),
    "arrays": ("a[2]=5 a[1,1]=6 log(a[2]) log(a[0,2]) log(a[1,1])", ["5", "5", "6"]),
    "var_local": ("var t; t = 3 t += 1 log(t)", ["4"]),
    # --- значення
    "strings": ('log("a" + "b") log("x" = "x") log("a" < "b")', ["ab", "1", "1"]),
    "div_mod": ("log(7 div 2) log(-7 div 2) log(-7 mod 3)", ["3", "-3", "-1"]),               # раннер GM 7.0 0x52a68a, 0x52a71e: обидва — до нуля
    "bitwise": ("log(5 & 3) log(1 << 4) log(5 | 2) log(6 ^ 3)", ["1", "16", "7", "5"]),
    # зсуви в u64 (OpenGMK) → дійсне без double-хелперів libgcc (gm_u64_to_real)
    "shift_u64": ("log(1 << 40) log((1 << 40) >> 38) log(3 << 31)", ["1099511627776", "4", "6442450944"]),
    # Round → Int64 на всіх платформах (раніше long: 32 біти на EE / Windows — інший результат, аудит 2026-12-16 P1.3);
    # значення точні й у float
    "bitwise_large": ("log((1 << 40) | (1 << 35)) log((3 << 40) & (1 << 41)) log(-1 & 255)",
                      ["1133871366144", "2199023255552", "255"]),
    "truthy_half": ("if 0.5 log(1) else log(0) if 0.49 log(2) else log(3)", ["1", "3"]),      # OpenGMK: >= 0.5
    "string_condition": ('if "a" log(1) else log(0)', ["0"]),                                    # рядок — хибність
    "mixed_compare_error": ('log("a" = 1)', ["ERR:cannot compare arguments", "0"]),
    # Раннер GM 7.0 порівнює дійсні точно (docs/GM7_RUNNER.md: різниця проти сталої 0.0), допуску GM8 немає:
    # у double 0.1+0.2 ≠ 0.3. У float (PS2) обидва боки — те саме число 0.3f, і діє допуск D-45 → 1.
    "epsilon_compare": ("log(0.1+0.2 = 0.3)", {"double": ["0"], "float": ["1"]}),
    # накопичення: у double з точним порівнянням 40 і 54 кроки — це еталон GM7; float з допуском D-45 має дати те саме
    "accumulate_to_threshold": ("a=0 n=0 while a<1 {a+=0.025 n+=1} log(n) b=0 m=0 while b<37.6 {b+=0.7 m+=1} log(m)",
                                ["40", "54"]),
    "string_repeat": ('log(3 * "ab")', ["ababab"]),
    "equals_in_expression": ("b = (3=3) log(b) log(2<>2)", ["1", "0"]),
    "type_error": ('log("a" + 1)', ["ERR:wrong type of arguments to +", "0"]),
    "return_value": ("log(twice(21))", ["42"]),
    "bare_argument": ("log(first(5, 6))", ["5"]),                       # argument ≡ argument[0]
    "scalar_is_elem00": ("q = 4 log(q[0]) q[0,0] = 9 log(q)", ["4", "9"]),
}
HELPERS = {
    "show2": "log(argument0) log(argument1)",
    "setx": "x = 100 return 0",
    "twice": "return argument0 * 2",
    "first": "return argument",
    "declgv": "globalvar gvq, gva;",
    "declgs": "globalvar gvs; gvs=4 return gvs",
}


def build_and_run(cases, helpers, tmp, include=None):
    """Транспілює фрагменти, збирає з рантаймом (value.c) у float і double, повертає {режим: {випадок: рядки}}.
    include — заголовок, що підключається до всіх файлів (-include), напр. ін'єкція збою FPU."""
    snippets = dict(helpers)
    snippets.update({k: v[0] for k, v in cases.items()})
    hdr, code, _ = transpile_snippets(snippets)
    with open(os.path.join(tmp, "gm_ids.h"), "w", encoding="utf-8") as f:
        f.write(hdr)
    with open(os.path.join(tmp, "code.c"), "w", encoding="utf-8") as f:
        f.write(code)
    runner = ['#include "gm_ids.h"', "#include <stdio.h>", "void stub_reset_case(GMCtx *ctx);",
              "void stub_run(GMCtx *ctx) {"]
    for name in cases:
        runner.append(f'    printf("=={name}\\n"); stub_reset_case(ctx); gms_{cident(name)}(ctx);')
    runner.append("}")
    with open(os.path.join(tmp, "runner.c"), "w", encoding="utf-8") as f:
        f.write("\n".join(runner) + "\n")
    outputs, warnings = {}, ""
    for mode, flags in (("float", []), ("double", ["-DGM_REAL_DOUBLE"])):
        exe = os.path.join(tmp, f"t_{mode}")
        inc = ["-include", include] if include else []
        cmd = ["gcc", "-std=c99", "-Wall", "-Wno-unused-label", "-Wno-unused-variable",
               "-Wno-unused-but-set-variable", *flags, *inc, "-I", os.path.join(ROOT, "src", "gm"),
               "-I", tmp, os.path.join(tmp, "code.c"), os.path.join(tmp, "runner.c"),
               os.path.join(HERE, "host_stub.c"), os.path.join(ROOT, "src", "gm", "value.c"),
               os.path.join(ROOT, "src", "gm", "alloc_log.c"), "-lm", "-o", exe]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(f"compile failed ({mode}):\n{r.stderr[:4000]}")
        warnings += r.stderr
        out = subprocess.run([exe], capture_output=True, text=True, timeout=10).stdout
        res, cur = {}, None
        for line in out.splitlines():
            if line.startswith("=="):
                cur = line[2:]
                res[cur] = []
            elif cur:
                res[cur].append(line)
        outputs[mode] = res
    return outputs, warnings


@unittest.skipUnless(shutil.which("gcc"), "gcc not found")
class TestCodegenExec(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.mkdtemp(prefix="gmlc_exec_")
        cls.outputs, cls.warnings = build_and_run(CASES, HELPERS, cls.tmp)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def test_no_compiler_warnings(self):
        self.assertEqual(self.warnings.strip(), "")

    def test_cases_float_and_double(self):
        for mode in ("float", "double"):
            for name, (_, expected) in CASES.items():
                with self.subTest(mode=mode, case=name):
                    want = expected[mode] if isinstance(expected, dict) else expected
                    self.assertEqual(self.outputs[mode].get(name), want)


# R1.9.1 (д): ін'єкція збою FPU — кожен ненульовий результат +, -, * зсувається на 1 ulp до нуля (як підозрюване
# залізо EE на екрані рахунку: «5400.00»). Рантайм (value.c: r_add / r_sub / r_mul) для цілих операндів має дати
# точний результат; нецілі операнди — результат FPU без змін (випадок fault_nonint_unfixed доводить, що збій діє).
FAULT_H = """#include <math.h>
#ifdef GM_REAL_DOUBLE
#define FAULT_T double
#define FAULT_NEXT nextafter
#else
#define FAULT_T float
#define FAULT_NEXT nextafterf
#endif
static inline FAULT_T fault_dn(FAULT_T r) { return r != 0 ? FAULT_NEXT(r, (FAULT_T)0) : r; }
#define GM_FPU_ADD(a, b) fault_dn((a) + (b))
#define GM_FPU_SUB(a, b) fault_dn((a) - (b))
#define GM_FPU_MUL(a, b) fault_dn((a) * (b))
"""
FAULT_CASES = {
    # (300 + c·125)·c — сума комбо (scrScoreDrawStory.gml:7); у float 1 ulp при 4625 = 4.9e-4 > допуску D-45
    "fault_combo_mul": ("c=5 log((300+c*125)*c = 4625)", ["1"]),
    "fault_mul_limit": ("log(4096*4096 = 16777216)", ["1"]),          # межа 2^24 включно
    "fault_add": ("a=16000 a+=1 log(a = 16001)", ["1"]),
    "fault_sub": ("log(20000 - 7 = 19993)", ["1"]),
    "fault_nonint_unfixed": ("log(0.5*40000 = 20000)", ["0"]),
}


@unittest.skipUnless(shutil.which("gcc"), "gcc not found")
class TestWithSetSolid(unittest.TestCase):
    """Швидкий шлях лише для рівно `with <ціль> solid = <числова стала>` зі solid — змінною інстанса."""

    def test_fast_path_only_for_exact_form(self):
        cases = {
            "fast": ("with objA solid=0", True),
            "fast_block": ("with objA {solid=1}", True),
            "two_stmts": ("with objA {solid=0 x=1}", False),
            "expr_value": ("with objA solid=x", False),
            "compound": ("with objA solid+=1", False),
            "local": ("var solid; with objA solid=1", False),
            "field": ("with objA self.solid=1", False),
        }
        _, code, _ = transpile_snippets({k: v[0] for k, v in cases.items()})
        for name, (_, fast) in cases.items():
            body = code.split(f"gms_{cident(name)}(GMCtx *ctx) {{", 1)[1].split("\n}\n", 1)[0]
            with self.subTest(case=name):
                self.assertEqual("gm_with_set_solid(" in body, fast)


class TestFpuFaultExact(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.mkdtemp(prefix="gmlc_fault_")
        inc = os.path.join(cls.tmp, "fault.h")
        with open(inc, "w", encoding="utf-8") as f:
            f.write(FAULT_H)
        cls.outputs, cls.warnings = build_and_run(FAULT_CASES, {}, cls.tmp, include=inc)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def test_exact_integer_ops_under_fault(self):
        self.assertEqual(self.warnings.strip(), "")
        for mode in ("float", "double"):
            for name, (_, expected) in FAULT_CASES.items():
                with self.subTest(mode=mode, case=name):
                    self.assertEqual(self.outputs[mode].get(name), expected)


@unittest.skipUnless(shutil.which("gcc") and os.path.isdir(os.path.join(ROOT, "build", "extracted")),
                     "gcc or build/extracted missing")
class TestWholeGameCompiles(unittest.TestCase):
    def test_transpile_and_compile_all_game_code(self):
        from concurrent.futures import ThreadPoolExecutor
        from gmlc.codegen_c import generate
        out = tempfile.mkdtemp(prefix="gmlc_game_")
        try:
            r = generate(out)
            # 404 скрипти гри + 4 накладки Updated (updated.py: scrUpdatedDrop, scrUpdatedLockSwitch, scrUpdatedNearest; updated_rest.py:
            # scrUpdKillShot — і 16 подій «куля» в добиваннях, де exe її не має, та 11 зіткнень порту: _port_events)
            self.assertEqual((r["scripts"], r["events"]), (404 + 4, 2079 + 16 + 11))
            srcs = [os.path.join(out, f) for f in os.listdir(out) if f.endswith(".c")]

            def cc(path):
                p = subprocess.run(["gcc", "-std=c99", "-fsyntax-only", "-Wall", "-Wno-unused-label",
                                    "-Wno-unused-variable", "-Wno-unused-but-set-variable",
                                    "-I", os.path.join(ROOT, "src", "gm"), "-I", out, path],
                                   capture_output=True, text=True)
                return path, p.returncode, p.stderr

            with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
                results = list(ex.map(cc, srcs))
            problems = [(os.path.basename(p), err[:500]) for p, rc, err in results if rc != 0 or err.strip()]
            self.assertEqual(problems, [])
        finally:
            shutil.rmtree(out, ignore_errors=True)


if __name__ == "__main__":
    unittest.main()
