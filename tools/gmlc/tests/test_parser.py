"""Тести парсера GML: форма AST на особливостях діалекту GM7.

    python3 -I -m unittest discover -s tools/gmlc/tests -v
"""

import os
import sys
import unittest

TOOLS = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ROOT = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)

from gmlc.parser import ParseError, parse  # noqa: E402


def sx(n):
    """Компактний S-вираз для порівняння AST."""
    k = n.kind
    if k == "num":
        v = n.value
        return str(int(v)) if v == int(v) else str(v)
    if k == "str":
        return repr(n.value)
    if k == "var":
        return n.name
    if k == "field":
        return f"{sx(n.obj)}.{n.name}"
    if k == "index":
        return f"{sx(n.base)}[{','.join(sx(i) for i in n.idx)}]"
    if k == "call":
        return f"{n.name}({','.join(sx(x) for x in n.args)})"
    if k == "binary":
        return f"({sx(n.left)} {n.op} {sx(n.right)})"
    if k == "unary":
        return f"({n.op}{sx(n.operand)})"
    if k == "assign":
        return f"{sx(n.target)} {n.op} {sx(n.value)}"
    if k == "expr_stmt":
        return sx(n.expr)
    if k == "block":
        return "{" + "; ".join(sx(s) for s in n.body) + "}"
    if k == "if":
        e = f" else {sx(n.els)}" if n.els else ""
        return f"if {sx(n.cond)} {sx(n.then)}{e}"
    if k in ("while", "repeat", "with"):
        head = {"while": "cond", "repeat": "count", "with": "target"}[k]
        return f"{k} {sx(n.a[head])} {sx(n.body)}"
    if k == "do_until":
        return f"do {sx(n.body)} until {sx(n.cond)}"
    if k == "for":
        return f"for({sx(n.init)};{sx(n.cond)};{sx(n.step)}) {sx(n.body)}"
    if k == "switch":
        return f"switch {sx(n.value)} {{{'; '.join(sx(c) for c in n.body)}}}"
    if k == "case":
        return f"case {sx(n.value)}:"
    if k == "default":
        return "default:"
    if k == "return":
        return f"return {sx(n.value)}"
    if k in ("vardecl", "globalvardecl"):
        return f"{k} {','.join(n.names)}"
    return k


def p(src):
    return sx(parse(src))


class TestParser(unittest.TestCase):
    def test_equals_in_condition_is_comparison(self):
        self.assertEqual(p("if a=b c=d"), "{if (a == b) c = d}")

    def test_statements_without_separators(self):
        self.assertEqual(p("x+=1 y=2 z-=x"), "{x += 1; y = 2; z -= x}")

    def test_precedence_logic_lowest(self):
        self.assertEqual(p("v = a=b and c<d or e"), "{v = (((a == b) && (c < d)) || e)}")

    def test_precedence_arith_and_bitwise(self):
        self.assertEqual(p("v = 1+2*3 div 4 mod 5"), "{v = (1 + (((2 * 3) div 4) mod 5))}")
        self.assertEqual(p("v = a|b+c"), "{v = (a | (b + c))}")
        self.assertEqual(p("v = a<<1+1"), "{v = (a << (1 + 1))}")

    def test_unary_binds_tighter(self):
        self.assertEqual(p("v = -x*2"), "{v = ((-x) * 2)}")
        self.assertEqual(p("if !a=b exit"), "{if ((!a) == b) exit}")
        self.assertEqual(p("if not instance_exists(o) exit"), "{if (!instance_exists(o)) exit}")

    def test_negative_literal_folded(self):
        self.assertEqual(p("x=-5"), "{x = -5}")

    def test_fields_arrays_globals(self):
        self.assertEqual(p("other.swingspeed+=-hspeed*0.2"), "{other.swingspeed += ((-hspeed) * 0.2)}")
        self.assertEqual(p("global.killx[global.kills]=x"), "{global.killx[global.kills] = x}")
        self.assertEqual(p("my_id.line1[0]=\"HI\""), "{my_id.line1[0] = 'HI'}")
        self.assertEqual(p("a[i,j]=1"), "{a[i,j] = 1}")

    def test_control_flow(self):
        self.assertEqual(p("with objDoorV {if solid=1 exit}"), "{with objDoorV {if (solid == 1) exit}}")
        self.assertEqual(p("repeat (3+random(2)) instance_create(x,y,o)"),
                         "{repeat (3 + random(2)) instance_create(x,y,o)}")
        self.assertEqual(p("do x+=1 until x>3"), "{do x += 1 until (x > 3)}")
        self.assertEqual(p("for (i=0;i<3;i+=1) a[i]=0"), "{for(i = 0;(i < 3);i += 1) a[i] = 0}")
        self.assertEqual(p("while place_free(x,y+1) do y+=1"), "{while place_free(x,(y + 1)) y += 1}")
        self.assertEqual(p("if a then b=1 else begin c=2 end"), "{if a b = 1 else {c = 2}}")

    def test_switch(self):
        self.assertEqual(p("switch global.test {case 0: a=1 break; default: a=2}"),
                         "{switch global.test {case 0:; a = 1; break; default:; a = 2}}")

    def test_literals(self):
        self.assertEqual(p("x=$FF y=.5"), "{x = 255; y = 0.5}")
        with self.assertRaises(ParseError):
            parse("s='it''s'")    # у GM7 немає екранування лапок: другий рядок «висить»
        self.assertEqual(p("s='a\"b'"), "{s = 'a\"b'}")
        self.assertEqual(p('s="multi\nline"'), "{s = 'multi\\nline'}")

    def test_comments(self):
        self.assertEqual(p("x=1 // c\n/* y=2 */ z=3"), "{x = 1; z = 3}")
        self.assertEqual(p("x=1 /* unterminated"), "{x = 1}")

    def test_declarations_and_return(self):
        self.assertEqual(p("var i,j; globalvar g; return i+j"), "{vardecl i,j; globalvardecl g; return (i + j)}")

    def test_semicolon_before_else_and_until(self):
        self.assertEqual(p("if (a) b=1; else c=2;"), p("if (a) b=1 else c=2"))
        self.assertEqual(p("if a { if b x=1; else y=2; } z=3"), p("if a { if b x=1 else y=2 } z=3"))
        self.assertEqual(p("do x+=1; until (x>3);"), p("do x+=1 until (x>3)"))
        self.assertEqual(p("if (a) b=1; c=2"), p("if (a) {b=1} c=2").replace("{b = 1}", "b = 1"))   # без else «;» — кінець if

    def test_errors(self):
        with self.assertRaises(ParseError):
            parse("x+1")          # вираз не є оператором
        with self.assertRaises(ParseError):
            parse("if (x {")       # незакрита дужка


@unittest.skipUnless(os.path.isdir(os.path.join(ROOT, "build", "extracted")), "build/extracted not generated")
class TestWholeGame(unittest.TestCase):
    def test_all_game_code_parses(self):
        from gmlc.check_all import load_fragments
        frags = load_fragments()
        self.assertGreater(len(frags), 4800)
        bad = []
        for label, code in frags:
            try:
                parse(code)
            except Exception as e:  # noqa: BLE001
                bad.append((label, str(e)))
        self.assertEqual(bad, [])


@unittest.skipUnless(os.path.isdir(os.path.join(ROOT, "build", "extracted")), "build/extracted not generated")
class TestResolver(unittest.TestCase):
    def test_only_known_dead_references_unresolved(self):
        from gmlc.resolve import analyze
        r = analyze()
        # Посилання на об'єкти, видалені з гри, у недосяжних гілках
        # (global.controller ніколи не стає 1 — обидва присвоєння закоментовані в GML).
        self.assertEqual(r["user_instance_vars_never_assigned"],
                         ["objBrainChunk", "objGuts", "objPlayerShieldController", "objSkinPiece"])
        self.assertEqual(r["globals_never_assigned"], ["afterreset"])
        self.assertEqual(len(r["user_instance_vars"]), 474)


if __name__ == "__main__":
    unittest.main()
