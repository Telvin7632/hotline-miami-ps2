"""Парсер GML (GameMaker 7) → AST.

Граматика (лояльна, як рантайм GM):
  * `;` між операторами необов'язкова; блоки `{ }` або `begin end`;
  * у виразах `=` означає порівняння (`==`); присвоєння — лише на рівні оператора;
  * оператор-вираз допускається лише як присвоєння або виклик функції.

Пріоритети бінарних операторів (від найнижчого) — за раннером GM 7.0 (0x544120 … 0x543b28; docs/GM7_RUNNER.md, 5), усі ліворуч:
    0: && || ^^   1: < <= = == != <> >= >   2: | & ^   3: << >>   4: + -   5: * / div mod %
Унарні `! - ~ +` зв'язують сильніше за будь-який бінарний.
"""

from .lexer import Tok, tokenize

PREC = {
    "&&": 0, "||": 0, "^^": 0,
    "<": 1, "<=": 1, "=": 1, "==": 1, "!=": 1, "<>": 1, ">=": 1, ">": 1,
    "|": 2, "&": 2, "^": 2,
    "<<": 3, ">>": 3,
    "+": 4, "-": 4,
    "*": 5, "/": 5, "div": 5, "mod": 5, "%": 5,
}
NORMALIZE = {"=": "==", "<>": "!=", "%": "mod"}
ASSIGN_OPS = {"=", ":=", "+=", "-=", "*=", "/=", "|=", "&=", "^=", "<<=", ">>="}


class ParseError(Exception):
    pass


class Node:
    __slots__ = ("kind", "line", "a")

    def __init__(self, kind, line, **a):
        self.kind, self.line, self.a = kind, line, a

    def __getattr__(self, k):
        try:
            return self.a[k]
        except KeyError:
            raise AttributeError(k) from None

    def __repr__(self):
        return f"{self.kind}({', '.join(f'{k}={v!r}' for k, v in self.a.items())})"


class Parser:
    def __init__(self, src: str):
        self.t = tokenize(src)
        self.i = 0

    # --- утиліти
    @property
    def cur(self) -> Tok:
        return self.t[self.i]

    def is_(self, kind, value=None) -> bool:
        c = self.cur
        return c.kind == kind and (value is None or c.value == value)

    def accept(self, kind, value=None):
        if self.is_(kind, value):
            tok = self.cur
            self.i += 1
            return tok
        return None

    def expect(self, kind, value=None) -> Tok:
        tok = self.accept(kind, value)
        if tok is None:
            c = self.cur
            raise ParseError(f"line {c.line}: expected {value or kind}, got {c.kind} {c.value!r}")
        return tok

    def err(self, msg):
        c = self.cur
        raise ParseError(f"line {c.line}: {msg} (at {c.kind} {c.value!r})")

    # --- програма та оператори
    def program(self) -> Node:
        body = []
        while not self.is_("eof"):
            if self.accept("op", ";"):
                continue
            body.append(self.statement())
        return Node("block", 1, body=body)

    def block_until(self, closer_kind, closer_value) -> list:
        body = []
        while not self.is_(closer_kind, closer_value):
            if self.is_("eof"):
                self.err(f"unterminated block, expected {closer_value}")
            if self.accept("op", ";"):
                continue
            body.append(self.statement())
        self.i += 1
        return body

    def statement(self) -> Node:
        c = self.cur
        ln = c.line
        if self.accept("op", "{"):
            return Node("block", ln, body=self.block_until("op", "}"))
        if self.accept("kw", "begin"):
            return Node("block", ln, body=self.block_until("kw", "end"))
        if c.kind == "kw":
            kw = c.value
            self.i += 1
            if kw == "if":
                cond = self.expression()
                self.accept("kw", "then")
                then = self.statement_opt_semi()
                self.semi_before("else")
                els = None
                if self.accept("kw", "else"):
                    els = self.statement_opt_semi()
                return Node("if", ln, cond=cond, then=then, els=els)
            if kw == "while":
                cond = self.expression()
                self.accept("kw", "do")
                return Node("while", ln, cond=cond, body=self.statement_opt_semi())
            if kw == "do":
                body = self.statement_opt_semi()
                self.semi_before("until")
                self.expect("kw", "until")
                return Node("do_until", ln, body=body, cond=self.expression())
            if kw == "repeat":
                count = self.expression()
                return Node("repeat", ln, count=count, body=self.statement_opt_semi())
            if kw == "with":
                target = self.expression()
                self.accept("kw", "do")
                return Node("with", ln, target=target, body=self.statement_opt_semi())
            if kw == "for":
                self.expect("op", "(")
                init = self.statement()
                self.accept("op", ";")
                cond = self.expression()
                self.accept("op", ";")
                step = self.statement()
                self.accept("op", ";")
                self.expect("op", ")")
                return Node("for", ln, init=init, cond=cond, step=step, body=self.statement_opt_semi())
            if kw == "switch":
                value = self.expression()
                if not self.accept("op", "{"):
                    self.expect("kw", "begin")
                    closer = ("kw", "end")
                else:
                    closer = ("op", "}")
                cases = []
                while not self.is_(*closer):
                    if self.accept("op", ";"):
                        continue
                    if self.accept("kw", "case"):
                        label = self.expression()
                        self.expect("op", ":")
                        cases.append(Node("case", self.cur.line, value=label))
                    elif self.accept("kw", "default"):
                        self.expect("op", ":")
                        cases.append(Node("default", self.cur.line))
                    elif self.is_("eof"):
                        self.err("unterminated switch")
                    else:
                        cases.append(self.statement())
                self.i += 1
                return Node("switch", ln, value=value, body=cases)
            if kw in ("break", "continue", "exit"):
                return Node(kw, ln)
            if kw == "return":
                return Node("return", ln, value=self.expression())
            if kw in ("var", "globalvar"):
                names = [self.expect("id").value]
                while self.accept("op", ","):
                    names.append(self.expect("id").value)
                return Node("vardecl" if kw == "var" else "globalvardecl", ln, names=names)
            self.err(f"unexpected keyword {kw}")
        # оператор-вираз: присвоєння або виклик
        target = self.postfix()
        if self.is_("op") and self.cur.value in ASSIGN_OPS:
            op = self.cur.value
            self.i += 1
            if target.kind not in ("var", "field", "index"):
                raise ParseError(f"line {ln}: cannot assign to {target.kind}")
            op = "=" if op == ":=" else op
            return Node("assign", ln, target=target, op=op, value=self.expression())
        if target.kind == "call":
            return Node("expr_stmt", ln, expr=target)
        raise ParseError(f"line {ln}: statement is neither assignment nor call ({target.kind})")

    def statement_opt_semi(self) -> Node:
        while self.accept("op", ";"):
            pass
        st = self.statement()
        return st

    def semi_before(self, kw):
        """`if (a) b=1; else …`, `do x+=1; until …`: «;» після тіла належить йому, а не наступному оператору."""
        k = self.i
        while self.t[k].kind == "op" and self.t[k].value == ";":
            k += 1
        if self.t[k].kind == "kw" and self.t[k].value == kw:
            self.i = k

    # --- вирази
    def expression(self, min_prec=0) -> Node:
        left = self.unary()
        while self.is_("op") and self.cur.value in PREC and PREC[self.cur.value] >= min_prec:
            tok = self.cur
            prec = PREC[tok.value]
            self.i += 1
            right = self.expression(prec + 1)
            left = Node("binary", tok.line, op=NORMALIZE.get(tok.value, tok.value), left=left, right=right)
        return left

    def unary(self) -> Node:
        tok = self.cur
        if tok.kind == "op" and tok.value in ("!", "-", "~", "+"):
            self.i += 1
            operand = self.unary()
            if tok.value == "+":
                return operand
            if tok.value == "-" and operand.kind == "num":
                return Node("num", tok.line, value=-operand.value)
            return Node("unary", tok.line, op=tok.value, operand=operand)
        return self.postfix()

    def primary(self) -> Node:
        tok = self.cur
        if tok.kind == "num":
            self.i += 1
            return Node("num", tok.line, value=tok.value)
        if tok.kind == "str":
            self.i += 1
            return Node("str", tok.line, value=tok.value)
        if tok.kind == "id":
            self.i += 1
            if self.is_("op", "("):
                self.i += 1
                args = []
                if not self.accept("op", ")"):
                    args.append(self.expression())
                    while self.accept("op", ","):
                        args.append(self.expression())
                    self.expect("op", ")")
                return Node("call", tok.line, name=tok.value, args=args)
            return Node("var", tok.line, name=tok.value)
        if self.accept("op", "("):
            e = self.expression()
            self.expect("op", ")")
            return e
        self.err("expected expression")

    def postfix(self) -> Node:
        node = self.primary()
        while True:
            if self.is_("op", "."):
                self.i += 1
                name = self.expect("id")
                node = Node("field", name.line, obj=node, name=name.value)
            elif self.is_("op", "["):
                self.i += 1
                idx = [self.expression()]
                while self.accept("op", ","):
                    idx.append(self.expression())
                self.expect("op", "]")
                node = Node("index", node.line, base=node, idx=idx)
            else:
                return node


def parse(src: str) -> Node:
    return Parser(src).program()
