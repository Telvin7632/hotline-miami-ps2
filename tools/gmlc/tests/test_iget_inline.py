"""gm_iget_inl (src/gm/gm_inst_inl.h) — кожен варіант той самий, що й у gm_iget (src/gm/runtime.c).

Згенерований код читає змінні інстанса через GM_IGET; у збірках рушія (-DGM_INST_INLINE) прості вбудовані поля
читаються напряму. Тест звіряє текстуально: кожен `case GMV_<ім'я>: return <вираз>;` з gm_iget_inl має бути
дослівно таким самим рядком у switch функції gm_iget, а гілка default — передавати решту в gm_iget. Також перевіряє,
що транспілятор емітує GM_IGET, а gm_ids.h підключає gm_inst_inl.h."""
import os
import re
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))

CASE = re.compile(r"case (GMV_\w+): (return [^;]+;)")


def read(*p):
    with open(os.path.join(ROOT, *p), encoding="utf-8") as f:
        return f.read()


class TestIgetInline(unittest.TestCase):
    def test_inline_cases_match_runtime(self):
        inl = read("src", "gm", "gm_inst_inl.h")
        rt = read("src", "gm", "runtime.c")
        m = re.search(r"GMValue gm_iget\(GMInstance \*in, int var\) \{(.*?)\n\}\n", rt, re.S)
        self.assertIsNotNone(m, "gm_iget not found in runtime.c")
        rt_cases = dict(CASE.findall(m.group(1)))
        inl_body = re.search(r"static inline GMValue gm_iget_inl\(GMInstance \*in, int var\) \{(.*?)\n\}\n", inl, re.S)
        self.assertIsNotNone(inl_body)
        inl_cases = CASE.findall(inl_body.group(1))
        self.assertGreaterEqual(len(inl_cases), 20)
        for var, expr in inl_cases:
            with self.subTest(var=var):
                self.assertIn(var, rt_cases)
                self.assertEqual(expr, rt_cases[var])
                self.assertNotIn("(", expr.replace("gm_num(", "").replace("(gm_real)", ""),
                                 "лише чисте читання поля, без викликів")
        self.assertIn("default: return gm_iget(in, var);", inl_body.group(1))

    def test_codegen_uses_macro(self):
        src = read("tools", "gmlc", "codegen_c.py")
        self.assertIn('GM_IGET({self.ctx}->self', src)
        self.assertEqual(src.count('#include "gm_inst_inl.h"'), 2)


if __name__ == "__main__":
    unittest.main()
