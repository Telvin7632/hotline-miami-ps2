#!/usr/bin/env python3
"""Транспілятор GML → C (бекенд А, рішення 7.4).

    python3 -I tools/gmlc/codegen_c.py [-o build/game]

Вхід: build/extracted (tools/gm7dec). Вихід (поза git — похідне від коду гри):
    gm_ids.h      — id змінних, лічильники, прототипи скриптів/вбудованих функцій/подій
    strings.c     — таблиця рядкових літералів (ключ для локалізації R8)
    scripts_*.c   — по функції на скрипт:            GMValue gms_<name>(GMCtx *ctx)
    objects_*.c   — по функції на подію об'єкта:     GMValue gme_<obj>__<event>(GMCtx *ctx)
    rooms.c       — код створення кімнат та інстансів
    tables.c      — таблиці подій, скриптів, коду створення

Лінеаризація виразів (порядок обчислення GML — зліва направо):
  * кожен виклик функції обчислюється в окрему тимчасову змінну окремим оператором C;
  * якщо праворуч від операнда є виклик, операнд (якщо це не стала/тимчасова) також
    фіксується в тимчасову ДО виклику — у C порядок обчислення аргументів не визначений;
  * && || ^^ — без короткого замикання (обидва операнди обчислюються: docs/GM7_RUNNER.md, 5).
Типи (R1.9.2): typeinfer.py доводить, які вирази завжди числа; їхня арифметика — gmn_* (src/gm/gm_typed.h) над gm_real,
решта — gm_* над GMValue. Генерація — двома проходами: перший збирає код усіх функцій для аналізу й роздає номери
змінним і рядкам (порядок той самий, що й без типів), другий пише C.
Сумнівна семантика винесена в рантайм (src/gm/gm.h), а не в генератор.
"""

import argparse
import json
import os
import re
import struct
import sys

TOOLS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)

from gmlc.check_all import EXTRACTED, walk  # noqa: E402
from gmlc.gm7_builtins import CONSTANTS, GLOBAL_VARS, INSTANCE_VARS  # noqa: E402
from gmlc import typeinfer  # noqa: E402
from gmlc.names_shim import EVENT_TYPES  # noqa: E402
from gmlc import achievements, cowmask, hud_anchor, overlay_assets, updated, updated_menu, updated_rest, updated_rooms, updated_text  # noqa: E402
from gmlc.parser import Node, parse  # noqa: E402

BINOPS = {"+": "gm_add", "-": "gm_sub", "*": "gm_mul", "/": "gm_div", "div": "gm_idiv", "mod": "gm_mod",
          "<": "gm_lt", "<=": "gm_le", "==": "gm_eq", "!=": "gm_ne", ">=": "gm_ge", ">": "gm_gt",
          "&&": "gm_and", "||": "gm_or", "^^": "gm_xor", "&": "gm_band", "|": "gm_bor", "^": "gm_bxor",
          "<<": "gm_shl", ">>": "gm_shr"}
UNOPS = {"-": "gm_neg", "!": "gm_not", "~": "gm_bnot"}
# типізовані відповідники (gm_typed.h): перші дають gm_real, другі — int 0 / 1; решта операцій — функції над GMValue
TYPED_ARITH = {"+": "gmn_add", "-": "gmn_sub", "*": "gmn_mul", "/": "gmn_div"}
TYPED_CMP = {"<": "gmn_lt", "<=": "gmn_le", "==": "gmn_eq", "!=": "gmn_ne", ">=": "gmn_ge", ">": "gmn_gt"}
# вбудована функція → (функція C над gm_real, кількість аргументів, чи потрібен ctx, чи є результат); gm_typed.h.
# Лише коли всі аргументи — числа й їх рівно стільки
TYPED_BUILTINS = {
    "abs": ("gmn_abs", 1, False, True), "floor": ("gmn_floor", 1, False, True), "round": ("gm_round", 1, False, True),
    "random": ("gm_random", 1, False, True), "lengthdir_x": ("gmn_lengthdir_x", 2, False, True),
    "lengthdir_y": ("gmn_lengthdir_y", 2, False, True), "point_distance": ("gmn_point_distance", 4, False, True),
    "point_direction": ("gm_point_direction", 4, False, True), "merge_color": ("gmn_merge_color", 3, False, True),
    "draw_sprite_ext": ("gmn_draw_sprite_ext", 9, True, False),
}
LOGIC = {"&&": "&", "||": "|", "^^": "^"}
# Локалізація (R8, D-101): функції, що показують або міряють текст, код гри кличе через gmt_* (src/gm/lang.c). Перелік — src/gm/lang_fns.h
with open(os.path.join(ROOT, "src", "gm", "lang_fns.h"), encoding="utf-8") as _f:
    LANG_ARGS = set(re.findall(r"^LANG_(?:FN|PAIR)\((\w+),", _f.read(), re.M)) | {"draw_set_font"}
LANG_LETTER_FNS = {"string_length", "string_copy"}   # решта коду ними розбирає дані (збереження масок, рівнів)
# об'єкти, які малюють напис по літері
LANG_LETTERS = {"objLevelComplete", "objLetterFound", "objCheckpoint", "objMCLevelTitle", "objPause", "objPartTitle", "objLevelTitle", "objHospitalTitle", "objBandCredits"}
LIT_RE = re.compile(r"^GMLIT\((\d+\.\d+)\)$")
COMPOUND = {"+=": "+", "-=": "-", "*=": "*", "/=": "/", "|=": "|", "&=": "&", "^=": "^",
            "<<=": "<<", ">>=": ">>"}
ARG_RE = re.compile(r"^argument(\d{1,2})$")
RESOURCE_KINDS = ("objects", "sprites", "sounds", "rooms", "backgrounds", "fonts", "scripts", "timelines", "paths")


def cident(name: str) -> str:
    return re.sub(r"[^A-Za-z0-9_]", "_", name)


def c_string(s: str) -> str:
    out = []
    for b in s.encode("cp1252", errors="replace"):
        ch = chr(b)
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif 32 <= b < 127 and ch != "?":   # '?' екрануємо, щоб уникнути триграфів
            out.append(ch)
        else:
            out.append(f"\\{b:03o}")
    return '"' + "".join(out) + '"'


def fmt_num(v: float) -> str:
    if v != v or v in (float("inf"), float("-inf")):
        raise ValueError("non-finite literal")
    s = repr(float(v))
    if "e" in s or "E" in s:
        s = f"{v:.17f}".rstrip("0")
        if s.endswith("."):
            s += "0"
    return s  # завжди з крапкою: GMLIT(3.0) -> 3.0f


class Symbols:
    def __init__(self, ex=EXTRACTED):
        with open(os.path.join(ex, "ids.json"), encoding="utf-8") as f:
            self.ids = json.load(f)
        self.res = {}
        for kind in RESOURCE_KINDS:
            for idx, name in enumerate(self.ids[kind]):
                if name and name not in self.res:
                    self.res[name] = (kind, idx)
        self.scripts = {}
        for idx, name in enumerate(self.ids["scripts"]):
            if name and name not in self.scripts:
                self.scripts[name] = idx
        self.inst_builtin = sorted(INSTANCE_VARS)
        self.glob_builtin = sorted(n for n in GLOBAL_VARS if not n.startswith("argument"))
        self.inst_user = []
        self.glob_user = []
        self.globalvars = set()   # усі імена з globalvar
        self.dynvars = set()      # з них ті, що до оголошення бувають змінними інстанса (collect_globalvars)
        self.dyn_first = None     # перший номер змінних інстанса, доданих для dynvars (після першого проходу)
        self.inst_id = {n: i for i, n in enumerate(self.inst_builtin)}
        self.glob_id = {n: i for i, n in enumerate(self.glob_builtin)}
        self.lang = False   # generate(): показ тексту — через gmt_*
        self.strings = []
        self.string_id = {}
        self.builtin_calls = set()
        self.units = []      # фрагменти коду для аналізу типів (перший прохід)
        self.types = None    # typeinfer.Types — у другому проході
        self.typed_builtins = False   # лише з рушієм (generate): тестові фрагменти компонуються без builtins.c / draw.c

    def infer_types(self):
        self.dyn_first = len(self.inst_builtin) + len(self.inst_user)
        self.types = typeinfer.infer(self.units, self.scripts, self.res, self.globalvars)

    def inst_var(self, name):
        if name not in self.inst_id:
            if name in updated_rest.VARS and self.types is None:
                return 0   # перший прохід: номер дістане в другому, після всіх інших (хеші старих записів ті самі)
            self.inst_id[name] = len(self.inst_builtin) + len(self.inst_user)
            self.inst_user.append(name)
        return self.inst_id[name]

    def glob_var(self, name):
        if name not in self.glob_id:
            self.glob_id[name] = len(self.glob_builtin) + len(self.glob_user)
            self.glob_user.append(name)
        return self.glob_id[name]

    def dyn_var(self, name):
        """Ім'я з globalvar без «global.» → (номер прапорця, змінна інстанса, глобальна). Номер змінної інстанса видається лише в
        другому проході, після всіх інших: наявні номери не зсуваються, тож хеші стану старих записів (.rec) ті самі."""
        v = self.inst_var(name) if self.types is not None or name in self.inst_id else 0
        return self.globalvar_ids()[name], v, self.glob_var(name)

    def globalvar_ids(self):
        return {n: i for i, n in enumerate(sorted(self.dynvars))}

    def globalvar_tables(self):
        """Таблиці C: глобальна змінна кожного прапорця (−1 — без «global.» не згадується) і чи лишається вона в Updated змінною інстанса."""
        names = sorted(self.dynvars)
        row = lambda xs: ", ".join(str(x) for x in xs) or "0"
        return (f"const short gm_globalvar_var[GM_GLOBALVAR_COUNT] = {{ {row(self.glob_id.get(n, -1) for n in names)} }};\n"
                f"const unsigned char gm_globalvar_own[GM_GLOBALVAR_COUNT] = {{ {row(int(n in updated.OWN_VARS) for n in names)} }};\n")

    def string(self, s):
        if s not in self.string_id:
            self.string_id[s] = len(self.strings)
            self.strings.append(s)
        return self.string_id[s]


def has_call(n) -> bool:
    return any(x.kind == "call" for x in walk(n))


class FnEmitter:
    """Генерує тіло однієї C-функції з AST (або послідовності дій події)."""

    def __init__(self, sym: Symbols, fn_name: str, label: str, script=None):
        self.sym, self.fn_name, self.label, self.script = sym, fn_name, label, script
        self.unit = None   # typeinfer.Unit поточного фрагмента
        self.lines = []
        self.ind = 1
        self.tmp = 0
        self.lbl = 0
        self.locals = set()
        self.ctx = "ctx"
        self.loops = []   # ('c',) | ('goto', label) | ('switch', endlabel)

    # --- утиліти
    def emit(self, s):
        self.lines.append("    " * self.ind + s)

    def new_tmp(self):
        self.tmp += 1
        return f"t{self.tmp}"

    def new_label(self, base):
        self.lbl += 1
        return f"{base}{self.lbl}"

    def fragment(self, ast):
        """Початок фрагмента коду (скрипт, дія події): перший прохід збирає його для аналізу типів."""
        self.unit = typeinfer.Unit(self.fn_name, ast, self.script, set(self.locals))
        if self.sym.types is None:
            self.sym.units.append(self.unit)

    def is_num(self, n):
        return self.sym.types is not None and self.sym.types.expr(n, self.unit) == typeinfer.NUM

    # Вираз — пара (вид, код C): 'n' — gm_real, 'b' — int 0 / 1, 'v' — GMValue
    @staticmethod
    def box(e):
        t, c = e
        if t == "v":
            return c
        m = LIT_RE.match(c)
        if m:
            return f"GM_NUM({m.group(1)})"
        return f"gm_num({c})" if t == "n" else f"gm_num((gm_real){c})"

    @staticmethod
    def num(e):
        t, c = e
        return c if t == "n" else f"(gm_real){c}" if t == "b" else f"gmn_num({c})"

    @staticmethod
    def truth(e):
        t, c = e
        return c if t == "b" else f"gmn_truthy({c})" if t == "n" else f"gm_truthy({c})"

    def materialize(self, expr):
        """GMValue у тимчасовій (або сталій) — рядок коду C."""
        if self.stable(expr):
            return expr
        t = self.new_tmp()
        self.emit(f"GMValue {t} = {expr};")
        return t

    def materialize_t(self, e):
        t, c = e
        if t == "v":
            return t, self.materialize(c)
        if self.stable(c):
            return e
        v = self.new_tmp().replace("t", "n" if t == "n" else "b")
        self.emit(f"{'gm_real' if t == 'n' else 'int'} {v} = {c};")
        return t, v

    @staticmethod
    def stable(expr):
        return bool(re.match(r"^([tnb]\d+|GM_NUM\([^()]*\)|GMLIT\([^()]*\)|gm_num\([nb]\d+\)|gm_str_lit\(\d+\)|GM_UNDEF)$", expr))

    # --- вирази
    def expr(self, n: Node) -> str:
        return self.box(self.texpr(n))

    def texpr(self, n: Node):
        """(вид, код). Вираз, який аналіз вважає числом, — 'n' або 'b'."""
        e = self.texpr_raw(n)
        return ("n", self.num(e)) if e[0] == "v" and self.is_num(n) else e

    def texpr_raw(self, n: Node):
        k = n.kind
        if k == "num":
            return "n", f"GMLIT({fmt_num(n.value)})"
        if k == "str":
            return "v", f"gm_str_lit({self.sym.string(n.value)})"
        if k == "var":
            return self.read_var(n.name)
        if k == "binary":
            a = self.texpr(n.left)
            if has_call(n.right):
                a = self.materialize_t(a)
            return self.binary(n.op, a, self.texpr(n.right))
        if k == "unary":
            e = self.texpr(n.operand)
            if e[0] != "v" and n.op == "-":
                return "n", f"(-{self.num(e)})"
            if e[0] != "v" and n.op == "!":
                return "b", f"(!{self.truth(e)})"
            return "v", f"{UNOPS[n.op]}({self.box(e)})"
        if k == "call":
            return self.call(n, as_stmt=False)
        if k == "field":
            obj = self.field_obj(n.obj, later_has_call=False)
            if obj is None:
                return self.read_global(n.name)
            return "v", f"gm_fget({self.ctx}, {obj}, {self.sym.inst_var(n.name)})"
        if k == "index":
            b = n.base
            if b.kind == "var":
                i, j = self.indices(n.idx)
                return "v", self.read_var2(b.name, i, j)
            if b.kind == "field":
                idx_has_call = any(has_call(x) for x in n.idx)
                obj = self.field_obj(b.obj, later_has_call=idx_has_call)
                i, j = self.indices(n.idx)
                if obj is None:
                    return "v", f"gm_gget2({self.sym.glob_var(b.name)}, {i}, {j})"
                return "v", f"gm_fget2({self.ctx}, {obj}, {self.sym.inst_var(b.name)}, {i}, {j})"
            raise ValueError(f"{self.label}: unsupported index base {b.kind}")
        raise ValueError(f"{self.label}: unsupported expression {k}")

    def binary(self, op, a, b):
        """Операція над уже обчисленими операндами."""
        if self.sym.types is not None and op in LOGIC:   # gm_and / gm_or / gm_xor: істинність обох, рядок — хибність
            return "b", f"({self.truth(a)} {LOGIC[op]} {self.truth(b)})"
        if a[0] == "v" or b[0] == "v" or self.sym.types is None:
            return "v", f"{BINOPS[op]}({self.box(a)}, {self.box(b)})"
        x, y = self.num(a), self.num(b)
        if op in TYPED_CMP:
            return "b", f"{TYPED_CMP[op]}({x}, {y})"
        if op in TYPED_ARITH:
            fn = TYPED_ARITH[op]
            if op == "*" and any(self.fractional(c) for c in (x, y)):
                fn = "gmn_mulf"   # з дробовою сталою точного цілого добутку не буває (value.c: exact_int)
            return "n", f"{fn}({x}, {y})"
        return "v", f"{BINOPS[op]}({self.box(a)}, {self.box(b)})"

    @staticmethod
    def fractional(c):
        """Дійсна стала, дробова й у float: 0.1 — так; 16777217.5 у float ціле — ні."""
        m = LIT_RE.match(c)
        return bool(m) and not struct.unpack("f", struct.pack("f", float(m.group(1))))[0].is_integer()

    def read_global(self, name):
        g = self.sym.glob_var(name)
        if self.sym.types is not None and g >= len(self.sym.glob_builtin) and self.sym.types.glob_type(name) == typeinfer.NUM:
            return "n", f"gmn_gget({g})"
        return "v", f"gm_gget({g})"

    def targs_list(self, args):
        out = []
        for idx, a in enumerate(args):
            e = self.texpr(a)
            if any(has_call(x) for x in args[idx + 1:]):
                e = self.materialize_t(e)
            out.append(e)
        return out

    def args_list(self, args):
        return [self.box(e) for e in self.targs_list(args)]

    def indices(self, idx):
        vals = self.args_list(idx)
        vals = [self.materialize(v) if not self.stable(v) and len(vals) > 1 else v for v in vals]
        if len(vals) == 1:
            return "GM_NUM(0.0)", vals[0]
        if len(vals) == 2:
            return vals[0], vals[1]
        raise ValueError(f"{self.label}: arrays with >2 indices")

    def field_obj(self, objnode, later_has_call):
        """C-вираз цілі для obj.field; None для global.field."""
        if objnode.kind == "var" and objnode.name == "global":
            return None
        e = self.expr(objnode)
        return self.materialize(e) if later_has_call else e

    def call(self, n, as_stmt):
        targs = self.targs_list(n.args)
        name = n.name
        fast = TYPED_BUILTINS.get(name) if self.sym.typed_builtins and self.sym.types is not None else None
        if fast and len(targs) == fast[1] and (as_stmt or fast[3]) and all(t != "v" for t, _ in targs):
            c = f"{fast[0]}({', '.join(([self.ctx] if fast[2] else []) + [self.num(e) for e in targs])})"
            if as_stmt:
                self.emit(f"{c};")
                return None
            return self.materialize_t(("n", c))
        args = [self.box(e) for e in targs]
        if args:
            arr = self.new_tmp().replace("t", "a")
            self.emit(f"const GMValue {arr}[{len(args)}] = {{{', '.join(args)}}};")
        else:
            arr = "0"
        if name in self.sym.scripts:
            c = f"gm_call_script(gms_{cident(name)}, {self.ctx}, {len(args)}, {arr})"
        else:
            self.sym.builtin_calls.add(name)
            shown = self.sym.lang and name in LANG_ARGS and (name not in LANG_LETTER_FNS or self.label.split(" / ")[0][7:] in LANG_LETTERS)
            c = f"{'gmt' if shown else 'gmb'}_{cident(name)}({self.ctx}, {len(args)}, {arr})"
        if as_stmt:
            self.emit(f"{c};")
            return None
        if self.is_num(n):
            return self.materialize_t(("n", f"gmn_num({c})"))
        t = self.new_tmp()
        self.emit(f"GMValue {t} = {c};")
        return "v", t

    def with_set_solid(self, n):
        """`with <ціль> solid = <числова стала>` → gm_with_set_solid (R1.9.2: scrMoveSolidOff / scrMoveSolidOn у Step
        кожного ворога — сотні with на кадр). Тіло без викликів і без читань: ті самі інстанси, що в gm_with_begin /
        gm_with_next, і той самий запис solid кожному. Лише коли solid — змінна інстанса (не var скрипта)."""
        b = n.body
        if b.kind == "block" and len(b.body) == 1:
            b = b.body[0]
        if not (b.kind == "assign" and b.op == "=" and b.target.kind == "var" and b.target.name == "solid"
                and b.value.kind == "num" and self.classify("solid") == "inst"):
            return False
        self.emit("{")
        self.ind += 1
        self.emit(f"gm_with_set_solid({self.ctx}, {self.materialize(self.expr(n.target))}, {self.expr(b.value)});")
        self.ind -= 1
        self.emit("}")
        return True

    def classify(self, name):
        if name in self.locals:
            return "local"
        m = ARG_RE.match(name)
        if m and int(m.group(1)) < 16:
            return "arg"
        if name in self.sym.res:
            return "resource"
        if name in CONSTANTS:
            return "const"
        if name in INSTANCE_VARS:
            return "inst"
        if name in GLOBAL_VARS:
            return "glob"
        if name in self.sym.dynvars:
            return "dyn"
        if name in self.sym.globalvars:
            return "glob"
        return "inst"

    def read_var(self, name):
        types = self.sym.types
        num = types is not None and types.var(name, self.unit) == typeinfer.NUM
        if name == "argument":   # масив без індексу = елемент 0 (у грі: scrUpdateMaskPos)
            return "v", f"gm_arg({self.ctx}, 0)"
        c = self.classify(name)
        if c == "local":
            return "n" if self.local_num(name) else "v", f"l_{cident(name)}"
        if c == "arg":
            k = int(ARG_RE.match(name).group(1))
            return ("n", f"gmn_arg({self.ctx}, {k})") if num else ("v", f"gm_arg({self.ctx}, {k})")
        if c == "resource":
            return "n", f"GMLIT({float(self.sym.res[name][1])})"
        if c == "const":
            v = CONSTANTS[name]
            return ("n", f"GMLIT({fmt_num(v)})") if v >= 0 else ("n", f"(-GMLIT({fmt_num(-v)}))")
        if c == "glob":
            return self.read_global(name)
        if c == "dyn":   # globalvar: глобальна лише після виконання оголошення (runtime.c: gm_globalvar)
            k, v, g = self.sym.dyn_var(name)
            return ("n", f"gmn_dvget({self.ctx}->self, {k}, {v}, {g})") if num else ("v", f"gm_dvget({self.ctx}->self, {k}, {v}, {g})")
        var = self.sym.inst_var(name)
        # gm_inst_inl.h: пряме читання простих полів
        return ("n", f"gmn_iget({self.ctx}->self, {var})") if num else ("v", f"GM_IGET({self.ctx}->self, {var})")

    def local_num(self, name):
        """Змінна var — gm_real, якщо в жодному фрагменті функції їй не присвоюють можливий рядок."""
        types = self.sym.types
        return types is not None and types.local.get((self.fn_name, name), typeinfer.NUM) == typeinfer.NUM

    def read_var2(self, name, i, j):
        if name == "argument":
            return f"gm_argi({self.ctx}, {j})"
        c = self.classify(name)
        if c == "glob":
            return f"gm_gget2({self.sym.glob_var(name)}, {i}, {j})"
        if c == "dyn":
            k, v, g = self.sym.dyn_var(name)
            return f"(gm_globalvar[{k}] ? gm_gget2({g}, {i}, {j}) : gm_iget2({self.ctx}->self, {v}, {i}, {j}))"
        if c in ("inst",):
            return f"gm_iget2({self.ctx}->self, {self.sym.inst_var(name)}, {i}, {j})"
        raise ValueError(f"{self.label}: indexing {c} '{name}'")

    # --- присвоєння
    def assign(self, n):
        t, op = n.target, n.op
        val_has_call = has_call(n.value)
        # 1) ціль: обчислюємо компоненти (об'єкт, індекси) зліва направо [?R3: порядок у GM]
        if t.kind == "index":
            base = t.base
            idx_has_call = any(has_call(x) for x in t.idx)
            obj = self.field_obj(base.obj, later_has_call=(idx_has_call or val_has_call)) if base.kind == "field" else None
            i, j = self.indices(t.idx)
            if val_has_call:
                i, j = self.materialize(i), self.materialize(j)
        else:
            i = j = None
            base = t
            obj = self.field_obj(base.obj, later_has_call=val_has_call) if base.kind == "field" else None
        # 2) значення
        v = self.texpr(n.value)
        if op != "=":
            v = self.materialize_t(v)
            cur = self.read_target(base, obj, i, j)
            if cur[0] == "v" and self.is_num(t):
                cur = ("n", self.num(cur))
            v = self.binary(COMPOUND[op], cur, v)
        self.write_target(base, obj, i, j, v)

    def read_target(self, base, obj, i, j):
        if base.kind == "field":
            if obj is None:
                return self.read_global(base.name) if i is None else ("v", f"gm_gget2({self.sym.glob_var(base.name)}, {i}, {j})")
            v = self.sym.inst_var(base.name)
            return "v", f"gm_fget({self.ctx}, {obj}, {v})" if i is None else f"gm_fget2({self.ctx}, {obj}, {v}, {i}, {j})"
        return self.read_var(base.name) if i is None else ("v", self.read_var2(base.name, i, j))

    def write_target(self, base, obj, i, j, e):
        """e — (вид, код) значення."""
        v = self.box(e)
        if base.kind == "field":
            if obj is None:
                g = self.sym.glob_var(base.name)
                self.emit(f"gm_gset({g}, {v});" if i is None else f"gm_gset2({g}, {i}, {j}, {v});")
            else:
                var = self.sym.inst_var(base.name)
                self.emit(f"gm_fset({self.ctx}, {obj}, {var}, {v});" if i is None
                          else f"gm_fset2({self.ctx}, {obj}, {var}, {i}, {j}, {v});")
            return
        name = base.name
        if name == "argument":
            self.emit(f"gm_argi_set({self.ctx}, {j}, {v});" if i is not None else f"gm_arg_set({self.ctx}, 0, {v});")
            return
        c = self.classify(name)
        if c == "local":
            if i is not None:
                raise ValueError(f"{self.label}: local array")
            self.emit(f"l_{cident(name)} = {self.num(e) if self.local_num(name) else v};")
        elif c == "arg":
            self.emit(f"gm_arg_set({self.ctx}, {int(ARG_RE.match(name).group(1))}, {v});")
        elif c in ("resource", "const"):
            raise ValueError(f"{self.label}: assignment to {c} '{name}'")
        elif c == "glob":
            g = self.sym.glob_var(name)
            self.emit(f"gm_gset({g}, {v});" if i is None else f"gm_gset2({g}, {i}, {j}, {v});")
        elif c == "dyn":   # виконується рівно одна гілка — значення обчислюється один раз
            k, var, g = self.sym.dyn_var(name)
            if i is not None:
                self.emit(f"if (gm_globalvar[{k}]) gm_gset2({g}, {i}, {j}, {v}); else gm_iset2({self.ctx}->self, {var}, {i}, {j}, {v});")
            else:
                own = f"gmn_iset({self.ctx}->self, {var}, {self.num(e)});" if e[0] != "v" else f"gm_iset({self.ctx}->self, {var}, {v});"
                self.emit(f"if (gm_globalvar[{k}]) gm_gset({g}, {v}); else {own}")
        else:
            var = self.sym.inst_var(name)
            if i is None and e[0] != "v":
                self.emit(f"gmn_iset({self.ctx}->self, {var}, {self.num(e)});")
                return
            self.emit(f"gm_iset({self.ctx}->self, {var}, {v});" if i is None
                      else f"gm_iset2({self.ctx}->self, {var}, {i}, {j}, {v});")

    # --- оператори
    def cond(self, n):
        return self.truth(self.texpr(n))

    def block(self, stmts):
        for s in stmts:
            self.stmt(s)

    def body(self, s):
        self.emit("{")
        self.ind += 1
        self.stmt(s)
        self.ind -= 1
        self.emit("}")

    def stmt(self, n):
        k = n.kind
        if k == "block":
            self.emit("{")
            self.ind += 1
            self.block(n.body)
            self.ind -= 1
            self.emit("}")
        elif k == "assign":
            self.emit("{")
            self.ind += 1
            self.assign(n)
            self.ind -= 1
            self.emit("}")
        elif k == "expr_stmt":
            self.emit("{")
            self.ind += 1
            self.call(n.expr, as_stmt=True)
            self.ind -= 1
            self.emit("}")
        elif k == "if":
            self.emit("{")
            self.ind += 1
            c = self.cond(n.cond)
            self.emit(f"if ({c})")
            self.body(n.then)
            if n.els is not None:
                self.emit("else")
                self.body(n.els)
            self.ind -= 1
            self.emit("}")
        elif k == "while":
            self.emit("for (;;) {")
            self.ind += 1
            self.emit(f"if (!{self.cond(n.cond)}) break;")
            self.loops.append(("c",))
            self.body(n.body)
            self.loops.pop()
            self.ind -= 1
            self.emit("}")
        elif k == "do_until":
            lc = self.new_label("cont")
            self.emit("for (;;) {")
            self.ind += 1
            self.loops.append(("goto", lc))
            self.body(n.body)
            self.loops.pop()
            self.emit(f"{lc}: ;")
            self.emit(f"if ({self.cond(n.cond)}) break;")
            self.ind -= 1
            self.emit("}")
        elif k == "repeat":
            self.emit("{")
            self.ind += 1
            cnt = self.expr(n.count)
            r = self.new_tmp().replace("t", "r")
            self.emit(f"for (int {r} = gm_repeat_count({cnt}); {r} > 0; {r}--)")
            self.loops.append(("c",))
            self.body(n.body)
            self.loops.pop()
            self.ind -= 1
            self.emit("}")
        elif k == "for":
            lc = self.new_label("cont")
            self.emit("{")
            self.ind += 1
            self.stmt(n.init)
            self.emit("for (;;) {")
            self.ind += 1
            self.emit(f"if (!{self.cond(n.cond)}) break;")
            self.loops.append(("goto", lc))
            self.body(n.body)
            self.loops.pop()
            self.emit(f"{lc}: ;")
            self.stmt(n.step)
            self.ind -= 1
            self.emit("}")
            self.ind -= 1
            self.emit("}")
        elif k == "with" and self.with_set_solid(n):
            pass
        elif k == "with":
            self.emit("{")
            self.ind += 1
            target = self.materialize(self.expr(n.target))
            w = self.new_tmp().replace("t", "w")
            c = self.new_tmp().replace("t", "c")
            self.emit(f"GMWith {w}; GMCtx {c}_ctx;")
            self.emit(f"gm_with_begin(&{w}, {self.ctx}, {target});")
            self.emit(f"while (gm_with_next(&{w}, &{c}_ctx)) {{")
            self.ind += 1
            saved = self.ctx
            self.emit(f"GMCtx *{c} = &{c}_ctx;")
            self.ctx = c
            self.loops.append(("c",))
            self.stmt(n.body)
            self.loops.pop()
            self.ctx = saved
            self.ind -= 1
            self.emit("}")
            self.ind -= 1
            self.emit("}")
        elif k == "switch":
            self.switch(n)
        elif k == "break":
            self.emit(self.jump("break"))
        elif k == "continue":
            self.emit(self.jump("continue"))
        elif k == "exit":
            self.emit("return GM_UNDEF;")
        elif k == "return":
            self.emit("{")
            self.ind += 1
            self.emit(f"return {self.expr(n.value)};")
            self.ind -= 1
            self.emit("}")
        elif k == "vardecl":
            pass
        elif k == "globalvardecl":   # інструкція: ім'я стає глобальним з цієї миті (docs/GM7_RUNNER.md, розділ 5)
            for name in sorted(self.sym.dynvars.intersection(n.names)):
                self.emit(f"gm_globalvar_exec({self.sym.globalvar_ids()[name]});   /* globalvar {name} */")
        else:
            raise ValueError(f"{self.label}: unsupported statement {k}")

    def jump(self, what):
        for entry in reversed(self.loops):
            if entry[0] == "switch":
                if what == "break":
                    return f"goto {entry[1]};"
                continue
            if entry[0] == "c":
                return f"{what};"
            if entry[0] == "goto":
                return "break;" if what == "break" else f"goto {entry[1]};"
        # break/continue поза циклом — завершення коду (docs/GM7_RUNNER.md, 13.5)
        return f"return GM_UNDEF; /* {what} outside loop */"

    def switch(self, n):
        end = self.new_label("swend")
        self.emit("{")
        self.ind += 1
        sv = self.materialize_t(self.texpr(n.value))
        targets = []
        default = None
        for item in n.body:
            if item.kind == "case":
                lab = self.new_label("case")
                targets.append(lab)
                self.emit(f"if ({self.truth(self.binary('==', sv, self.texpr(item.value)))}) goto {lab};")
                item.a["_label"] = lab
            elif item.kind == "default":
                default = self.new_label("dflt")
                item.a["_label"] = default
        self.emit(f"goto {default or end};")
        self.loops.append(("switch", end))
        for item in n.body:
            if item.kind in ("case", "default"):
                self.emit(f"{item.a['_label']}: ;")
            else:
                self.stmt(item)
        self.loops.pop()
        self.emit(f"{end}: ;")
        self.ind -= 1
        self.emit("}")

    # --- точки входу
    def prologue_locals(self, ast):
        for x in walk(ast):
            if x.kind == "vardecl":
                self.locals.update(x.names)

    def function(self, ret_proto):
        decl = [f"/* {self.label} */", f"{ret_proto} {{"]
        decl += [f"    gm_real l_{cident(v)} = 0;" if self.local_num(v) else f"    GMValue l_{cident(v)} = GM_UNDEF;"
                 for v in sorted(self.locals)]
        return decl + self.lines + ["    return GM_UNDEF;", "}", ""]


def collect_globalvars(sym, asts):
    """Імена з globalvar. Якщо ім'я без «global.» і без var присвоює лише код, що сам його оголошує (імена Steamworks), то до
    оголошення змінної інстанса з ним не буває — глобальна від старту рівнозначна. Решта (dynvars) — за прапорцем рантайму."""
    asts = list(asts)
    declared = [{n for x in walk(a) if x.kind == "globalvardecl" for n in x.names} for a in asts]
    sym.globalvars.update(*declared)
    for ast, own in zip(asts, declared):
        local = {n for x in walk(ast) if x.kind == "vardecl" for n in x.names}
        for x in walk(ast):
            if x.kind == "assign":
                t = x.target.base if x.target.kind == "index" else x.target
                if t.kind == "var" and t.name in sym.globalvars and t.name not in own | local:
                    sym.dynvars.add(t.name)


IF_VARIABLE_OPS = {0: "gm_eq", 1: "gm_lt", 2: "gm_gt"}


def emit_actions(em: FnEmitter, actions, sym: Symbols, onames):
    """Послідовність дій події; D&D-питання керує наступною дією."""
    i = 0

    def one(idx):
        a = actions[idx]
        if a["kind"] == 7 and a["args"]:
            ast = parse(a["args"][0])
            em.prologue_locals(ast)
            em.fragment(ast)
            if a["applies_to"] != -1:
                em.emit("{")
                em.ind += 1
                tgt = "GM_NUM(-2.0)" if a["applies_to"] == -2 else f"GM_NUM({float(a['applies_to'])})"
                fake = Node("with", 0, target=Node("num", 0, value=-2.0 if a["applies_to"] == -2 else float(a["applies_to"])), body=ast)
                em.stmt(fake)
                em.ind -= 1
                em.emit("}")
                _ = tgt
            else:
                em.stmt(ast)
            return idx + 1
        fn = a["fn_name"]
        if fn == "action_execute_script":
            sname = sym.ids["scripts"][int(a["args"][0])]
            call = Node("call", 0, name=sname, args=[parse(f"_x={x or 0}").body[0].value for x in a["args"][1:]])
            stmt = Node("expr_stmt", 0, expr=call)
            em.fragment(stmt)
            em.stmt(stmt)
            return idx + 1
        if fn == "action_if_variable":
            var = parse(f"_x={a['args'][0]}").body[0].value
            val = parse(f"_x={a['args'][1]}").body[0].value
            op = {0: "==", 1: "<", 2: ">"}[int(a["args"][2])]
            cond = Node("binary", 0, op=op, left=var, right=val)
            if a["negate"]:
                cond = Node("unary", 0, op="!", operand=cond)
            em.fragment(cond)
            em.emit("{")
            em.ind += 1
            em.emit(f"if ({em.cond(cond)}) {{")
            em.ind += 1
            nxt = one(idx + 1) if idx + 1 < len(actions) else idx + 1
            em.ind -= 1
            em.emit("}")
            em.ind -= 1
            em.emit("}")
            return nxt
        raise ValueError(f"{em.label}: unsupported D&D action {fn}")

    while i < len(actions):
        i = one(i)


def event_cname(obj_index, obj, ev_name):
    # індекс у назві: у грі є різні об'єкти з однаковими іменами (objRestaurantTable, objSaunaFountain)
    return f"gme_{obj_index}_{cident(obj)}__{cident(ev_name)}"


def load_sources(ex=EXTRACTED):
    """Код гри з усіма накладками — те, що справді компілюється: (sym, скрипти {ім'я: код}, об'єкти, кімнати, тексти PS, нові скрипти).
    Звідси ж бере рядки витягувач локалізації (tools/loc/extract.py)."""
    sym = Symbols(ex)
    with open(os.path.join(ex, "scripts.json"), encoding="utf-8") as f:
        scripts = list(json.load(f))
    with open(os.path.join(ex, "objects.json"), encoding="utf-8") as f:
        objects = json.load(f)
    with open(os.path.join(ex, "rooms.json"), encoding="utf-8") as f:
        rooms_meta = json.load(f)["rooms"]
    onames = sym.ids["objects"]

    script_src = {}
    for s in scripts:
        if s["name"] in script_src:
            continue   # дубль (scrRotate: ідентичний)
        with open(os.path.join(ex, "scripts", s["file"]), encoding="utf-8") as f:
            script_src[s["name"]] = f.read()
    rooms = []
    for r in rooms_meta:
        with open(os.path.join(ex, "rooms", r["file"]), encoding="utf-8") as f:
            rooms.append(json.load(f))
    # накладка режиму Updated (механіки порту, рішення 6): нові скрипти — нові індекси після скриптів гри
    ps_text = updated_text.build(ex)   # тексти Updated зі значками PS (порожньо без локалізації порту)
    updated.apply_objects(objects)     # приціл захоплення цілі (Updated): червоний, без bm_add
    for name in updated.apply(script_src) + updated.apply_aim(script_src, objects):   # D-87: огляд, перемикання цілі, стрілка
        sym.ids["scripts"].append(name)
        sym.scripts[name] = len(sym.ids["scripts"]) - 1
    for name in overlay_assets.SOUNDS:   # звуки порту — після звуків exe (pack_data, pack_audio — той самий порядок)
        sym.res[name] = ("sounds", len(sym.ids["sounds"]))
        sym.ids["sounds"].append(name)
    updated.apply_clear(objects)     # «STAGE CLEAR» не чекає на тих, хто повзе (Updated)
    updated.apply_logo(objects)      # заставка Abstraction Games після Devolver (D-94)
    updated.apply_pause(script_src, objects, rooms)   # Restart у меню паузи (Updated)
    updated_menu.apply(script_src, objects)           # меню як в Updated (D-89), «моно» (D-86)
    updated_rooms.add_code(rooms)                     # рівні порту (D-98)
    updated.apply_letter(objects)                     # літера puzzle — глибина порту
    late = updated_rest.apply(script_src, objects)   # решта змін логіки Updated; куля під час добивання — спільний скрипт
    for name in late:
        sym.ids["scripts"].append(name)
        sym.scripts[name] = len(sym.ids["scripts"]) - 1
    achievements.apply(script_src, objects)           # досягнення всередині гри (D-97)
    cowmask.apply(script_src, objects, ex)            # маска Рассела (D-99)
    hud_anchor.apply(script_src, objects)   # D-80: інтерфейс біля видимого краю (без обрізання — без змін)
    return sym, script_src, objects, rooms, ps_text, late


def generate(out_dir, ex=EXTRACTED):
    sym, script_src, objects, rooms, ps_text, late = load_sources(ex)
    onames = sym.ids["objects"]
    sym.lang = True

    # globalvar — з усього коду
    all_asts = [parse(c) for c in script_src.values()]
    for o in objects:
        for e in o["events"]:
            for a in e["actions"]:
                if a["kind"] == 7 and a["args"]:
                    all_asts.append(parse(a["args"][0]))
    for rm in rooms:
        if rm["creation_code"].strip():
            all_asts.append(parse(rm["creation_code"]))
        for inst in rm["instances"]:
            if inst["creation_code"].strip():
                all_asts.append(parse(inst["creation_code"]))
    collect_globalvars(sym, all_asts)

    def emit_all():
        chunks = {}
        proto_scripts, proto_events, event_table, room_cc, inst_cc = [], [], [], [], []

        def add(chunk, text):
            chunks.setdefault(chunk, []).append(text)

        def emit_script(n, name, code):
            em = FnEmitter(sym, f"gms_{cident(name)}", f"script {name}", script=name)
            ast = parse(code)
            em.prologue_locals(ast)
            em.fragment(ast)
            em.stmt(ast)
            proto = f"GMValue gms_{cident(name)}(GMCtx *ctx)"
            proto_scripts.append(proto + ";")
            add(f"scripts_{n // 60}", "\n".join(em.function(proto)))

        for n, (name, code) in enumerate(script_src.items()):
            if name not in late:
                emit_script(n, name, code)
        for n, o in enumerate(objects):
            for e in o["events"]:
                fn = event_cname(o["index"], o["name"], e["name"])
                em = FnEmitter(sym, fn, f"object {o['name']} / {e['name']}")
                emit_actions(em, e["actions"], sym, onames)
                proto = f"GMValue {fn}(GMCtx *ctx)"
                proto_events.append(proto + ";")
                event_table.append((o["index"], EVENT_TYPES.index(e["type"]), e["number"], fn))
                add(f"objects_{n // 80}", "\n".join(em.function(proto)))

        for rm in rooms:
            if rm["creation_code"].strip():
                fn = f"gmr_{cident(rm['name'])}"
                em = FnEmitter(sym, fn, f"room {rm['name']}")
                ast = parse(rm["creation_code"])
                em.prologue_locals(ast)
                em.fragment(ast)
                em.stmt(ast)
                proto = f"GMValue {fn}(GMCtx *ctx)"
                proto_events.append(proto + ";")
                room_cc.append((rm["index"], fn))
                add("rooms", "\n".join(em.function(proto)))
            for inst in rm["instances"]:
                if inst["creation_code"].strip():
                    fn = f"gmi_{rm['index']}_{inst['id']}"   # id інстансів повторюються в різних кімнатах
                    em = FnEmitter(sym, fn, f"instance {rm['name']}#{inst['id']}")
                    ast = parse(inst["creation_code"])
                    em.prologue_locals(ast)
                    em.fragment(ast)
                    em.stmt(ast)
                    proto = f"GMValue {fn}(GMCtx *ctx)"
                    proto_events.append(proto + ";")
                    inst_cc.append((rm["index"], inst["id"], fn))
                    add("rooms", "\n".join(em.function(proto)))
        for n, (name, code) in enumerate(script_src.items()):   # нові скрипти — останніми: номери змінних гри (і хеші старих записів) ті самі
            if name in late:
                emit_script(n, name, code)
        return chunks, proto_scripts, proto_events, event_table, room_cc, inst_cc

    sym.typed_builtins = True
    emit_all()   # перший прохід: код для аналізу типів, номери змінних і рядків
    sym.infer_types()
    chunks, proto_scripts, proto_events, event_table, room_cc, inst_cc = emit_all()
    for name in updated_rest.VARS:
        sym.inst_var(name)   # ті, що їх знає лише src/gm/updrest.c, теж мають номер

    os.makedirs(out_dir, exist_ok=True)
    hdr = ["/* gm_ids.h — АВТОГЕН tools/gmlc/codegen_c.py. НЕ РЕДАГУВАТИ. Похідне від коду гри — поза git. */",
           "#ifndef GM_IDS_H", "#define GM_IDS_H", '#include "gm.h"', "",
           f"#define GM_INST_BUILTIN_COUNT {len(sym.inst_builtin)}",
           f"#define GM_INST_VAR_COUNT {len(sym.inst_builtin) + len(sym.inst_user)}",
           f"#define GM_GLOBAL_BUILTIN_COUNT {len(sym.glob_builtin)}",
           f"#define GM_GLOBAL_VAR_COUNT {len(sym.glob_builtin) + len(sym.glob_user)}",
           f"#define GM_STRING_COUNT {len(sym.strings)}",
           f"#define GM_GLOBALVAR_COUNT {max(1, len(sym.dynvars))}",
           f"#define GM_INST_DYN_FIRST {sym.dyn_first}   /* далі — змінні інстанса, додані для globalvar */", ""]
    hdr += [f"#define GMV_{cident(n)} {i}" for i, n in enumerate(sym.inst_builtin)]
    hdr += [f"#define GMG_{cident(n)} {i}" for i, n in enumerate(sym.glob_builtin)]
    hdr += ["", "extern const char *const gm_inst_var_names[GM_INST_VAR_COUNT];",
            "extern const char *const gm_global_var_names[GM_GLOBAL_VAR_COUNT];",
            "extern const char *const gm_strings[GM_STRING_COUNT];",
            "extern const char *const gm_strings_ps[GM_STRING_COUNT];   /* тексти Updated для розкладки PS або 0 */", ""]
    hdr += [f"GMValue gmb_{cident(b)}(GMCtx *ctx, int argc, const GMValue *argv);" for b in sorted(sym.builtin_calls)]
    hdr += [f"GMValue gmt_{b}(GMCtx *ctx, int argc, const GMValue *argv);" for b in sorted(LANG_ARGS)]
    hdr += [""] + proto_scripts + [""] + proto_events + ["", '#include "gm_inst_inl.h"   /* GM_IGET: читання змінних інстанса */', "#endif", ""]
    with open(os.path.join(out_dir, "gm_ids.h"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(hdr))

    with open(os.path.join(out_dir, "strings.c"), "w", encoding="utf-8", newline="\n") as f:
        f.write('#include "gm_ids.h"\n\nconst char *const gm_strings[GM_STRING_COUNT] = {\n')
        f.write("".join(f"    {c_string(s)},\n" for s in sym.strings))
        f.write("};\n\n/* тексти Updated (tools/gmlc/updated_text.py, D-73): рядок для розкладки PS або 0 */\n")
        f.write("const char *const gm_strings_ps[GM_STRING_COUNT] = {\n")
        f.write("".join(f"    {c_string(ps_text[s]) if s in ps_text else '0'},\n" for s in sym.strings))
        f.write("};\n\nconst char *const gm_inst_var_names[GM_INST_VAR_COUNT] = {\n")
        f.write("".join(f'    "{n}",\n' for n in sym.inst_builtin + sym.inst_user))
        f.write("};\n\nconst char *const gm_global_var_names[GM_GLOBAL_VAR_COUNT] = {\n")
        f.write("".join(f'    "{n}",\n' for n in sym.glob_builtin + sym.glob_user))
        f.write("};\n\n/* globalvar (runtime.c: gm_globalvar) */\n" + sym.globalvar_tables())

    for name, parts in chunks.items():
        with open(os.path.join(out_dir, f"{name}.c"), "w", encoding="utf-8", newline="\n") as f:
            f.write('/* АВТОГЕН tools/gmlc/codegen_c.py. НЕ РЕДАГУВАТИ. */\n#include "gm_ids.h"\n\n')
            f.write("\n".join(parts))

    with open(os.path.join(out_dir, "tables.c"), "w", encoding="utf-8", newline="\n") as f:
        f.write('/* АВТОГЕН: таблиці подій, скриптів і коду створення */\n#include "gm_ids.h"\n#include "gm_tables.h"\n\n')
        f.write(f"const GMEventEntry gm_event_table[{len(event_table)}] = {{\n")
        f.write("".join(f"    {{ {o}, {t}, {num}, {fn} }},\n" for o, t, num, fn in event_table))
        f.write(f"}};\nconst int gm_event_count = {len(event_table)};\n\n")
        f.write(f"const GMScriptFn gm_script_table[{len(sym.ids['scripts'])}] = {{\n")
        f.write("".join(f"    {('gms_' + cident(n)) if n else '0'},\n" for n in sym.ids["scripts"]))
        f.write(f"}};\nconst int gm_script_count = {len(sym.ids['scripts'])};\n\n")
        # імена — для рантайму, що прив'язує поведінку платформи до скриптів гри за іменем (padmap.c)
        f.write(f"const char *const gm_script_names[{len(sym.ids['scripts'])}] = {{\n")
        f.write("".join(f'    "{n}",\n' if n else "    0,\n" for n in sym.ids["scripts"]))
        f.write("};\n\n")
        f.write(f"const GMCodeEntry gm_room_cc_table[{max(1, len(room_cc))}] = {{\n")
        f.write("".join(f"    {{ {r}, {fn} }},\n" for r, fn in room_cc) or "    { -1, 0 },\n")
        f.write(f"}};\nconst int gm_room_cc_count = {len(room_cc)};\n\n")
        f.write(f"const GMInstanceCodeEntry gm_instance_cc_table[{max(1, len(inst_cc))}] = {{\n")
        f.write("".join(f"    {{ {r}, {i}, {fn} }},\n" for r, i, fn in inst_cc) or "    { -1, -1, 0 },\n")
        f.write(f"}};\nconst int gm_instance_cc_count = {len(inst_cc)};\n")

    return {"scripts": len(script_src), "events": len(event_table), "room_cc": len(room_cc),
            "instance_cc": len(inst_cc), "strings": len(sym.strings), "inst_vars": len(sym.inst_user),
            "global_vars": len(sym.glob_user), "builtins": len(sym.builtin_calls),
            "files": sorted(chunks) + ["gm_ids.h", "strings.c", "tables.c"]}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-o", "--out", default=os.path.join(ROOT, "build", "game"))
    a = ap.parse_args()
    r = generate(a.out)
    print(f"[codegen_c] → {a.out}: scripts {r['scripts']}, events {r['events']}, room code {r['room_cc']}, "
          f"instance code {r['instance_cc']}, strings {r['strings']}, instance variables {r['inst_vars']}, "
          f"global variables {r['global_vars']}, built-in functions {r['builtins']}, files {len(r['files'])}")


if __name__ == "__main__":
    main()


def transpile_snippets(snippets: dict, objects=("objA", "objB")):
    """Транспіляція довільних GML-скриптів (для тестів): повертає (gm_ids.h, code.c, symbols).

    snippets: {ім'я_скрипта: код}. Ресурси: лише вказані об'єкти (індекси 0, 1, ...).
    """
    import tempfile
    with tempfile.TemporaryDirectory() as td:
        ids = {k: [] for k in RESOURCE_KINDS}
        ids["objects"] = list(objects)
        ids["scripts"] = list(snippets)
        with open(os.path.join(td, "ids.json"), "w", encoding="utf-8", newline="\n") as f:
            json.dump(ids, f)
        sym = Symbols(td)
    asts = {n: parse(c) for n, c in snippets.items()}
    collect_globalvars(sym, asts.values())
    for _ in range(2):   # як у generate: перший прохід — для аналізу типів
        funcs, protos = [], []
        for name, ast in asts.items():
            em = FnEmitter(sym, f"gms_{cident(name)}", f"script {name}", script=name)
            em.prologue_locals(ast)
            em.fragment(ast)
            em.stmt(ast)
            proto = f"GMValue gms_{cident(name)}(GMCtx *ctx)"
            protos.append(proto + ";")
            funcs.append("\n".join(em.function(proto)))
        if sym.types is None:
            sym.infer_types()
    hdr = ["#ifndef GM_IDS_H", "#define GM_IDS_H", '#include "gm.h"',
           f"#define GM_INST_BUILTIN_COUNT {len(sym.inst_builtin)}",
           f"#define GM_INST_VAR_COUNT {len(sym.inst_builtin) + len(sym.inst_user)}",
           f"#define GM_GLOBAL_BUILTIN_COUNT {len(sym.glob_builtin)}",
           f"#define GM_GLOBAL_VAR_COUNT {len(sym.glob_builtin) + len(sym.glob_user)}",
           f"#define GM_STRING_COUNT {max(1, len(sym.strings))}",
           f"#define GM_GLOBALVAR_COUNT {max(1, len(sym.dynvars))}",
           f"#define GM_INST_DYN_FIRST {sym.dyn_first}"]
    hdr += [f"#define GMV_{cident(n)} {i}" for i, n in enumerate(sym.inst_builtin)]
    hdr += [f"GMValue gmb_{cident(b)}(GMCtx *ctx, int argc, const GMValue *argv);" for b in sorted(sym.builtin_calls)]
    hdr += protos + ["extern const char *const gm_strings[GM_STRING_COUNT];", '#include "gm_inst_inl.h"', "#endif", ""]
    code = ['#include "gm_ids.h"', "const char *const gm_strings[GM_STRING_COUNT] = {"]
    code += [f"    {c_string(s)}," for s in sym.strings] or ['    "",']
    code += ["};", "", sym.globalvar_tables()] + funcs
    return "\n".join(hdr), "\n".join(code), sym
