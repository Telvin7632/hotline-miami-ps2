"""Еталонний рушій GM 7.0 на Python — незалежна звірка транспілятора й рантайму (R3).

    python3 -I tools/gmlc/refgm.py КАДРІВ [файл вводу] [--goto КАДР:КІМНАТА]…   — прогін сам по собі (кімнати, помилки)

Виконує оригінальні події й скрипти з build/extracted (без накладок Updated) у `double`, з тим самим генератором випадкових
чисел. Правила — з дизасемблера раннера (docs/GM7_RUNNER.md, адреси в коментарях), а не з src/gm: спільні з рушієм лише парсер
(tools/gmlc/parser.py) і дані гри. Порівняння станів — tools/gmlc/tests/test_refgm.py.

Чого немає: малювання (функції draw_* лише обчислюють аргументи), звук (лише час sound_isplaying), клавіатура й миша,
криві шляхи, відскок advanced — гра ними не користується або вони не змінюють стан.
"""

import copy
import functools
import json
import math
import os
import pickle
import sys
from fractions import Fraction

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.dirname(HERE))

from gmlc.gm7_builtins import CONSTANTS, GLOBAL_VARS, INSTANCE_VARS  # noqa: E402
from gmlc.parser import parse  # noqa: E402

EXT = os.path.join(ROOT, "build", "extracted")
PI = math.pi
EVENT = {"Create": 0, "Destroy": 1, "Alarm": 2, "Step": 3, "Collision": 4, "Keyboard": 5, "Mouse": 6, "Other": 7, "Draw": 8,
         "KeyPress": 9, "KeyRelease": 10, "Trigger": 11}


class GMError(Exception):
    """помилка виконання GML: решта коду події не виконується"""


def rnd(v):
    """Round Delphi (0x402d24): до найближчого, половина — до парного"""
    return round(v)


def fudge(v):
    """ближче 0.0001 до цілого — ціле (0x5536eb, 0x4ac733, 0x4ac8xx)"""
    r = round(v)
    return float(r) if abs(v - r) < 0.0001 else v


def rad(d):
    return PI * d / 180


# ---------------------------------------------------------------- компілятор GML → Python

VIEW_VARS = {n for n in GLOBAL_VARS if n.startswith("view_") and n not in ("view_enabled", "view_current")}
PLAIN = {"image_speed", "image_alpha", "image_index", "friction", "depth", "gravity", "gravity_direction", "path_speed",
         "path_scale", "path_orientation", "xprevious", "yprevious", "xstart", "ystart"}   # запис без побічних дій (0x5287c4…)
READONLY_FN = {"sprite_width", "sprite_height", "sprite_xoffset", "sprite_yoffset", "image_number", "bbox_left", "bbox_right",
               "bbox_top", "bbox_bottom"}


class Compiler:
    """Один фрагмент коду → функція Python (s — self, o — other, A — argument0…15)."""

    def __init__(self, eng, ast):
        self.e = eng
        self.out = []
        self.ind = 1
        self.tmp = 0
        self.s, self.o = "s", "o"
        self.loc = set()
        self.scan(ast)
        self.block(ast)

    def scan(self, n):   # var діє на весь фрагмент (оголошення у грі — на початку коду)
        if n.kind == "vardecl":
            self.loc.update(n.names)
        for v in n.a.values():
            for m in (v if isinstance(v, list) else [v]):
                if hasattr(m, "kind"):
                    self.scan(m)

    def text(self, name):
        return f"def {name}(s, o, A):\n" + "".join(f"  L_{n} = 0.0; LA_{n} = {{}}\n" for n in sorted(self.loc)) \
            + "\n".join(self.out) + "\n  return 0.0\n"

    def put(self, t):
        self.out.append("  " * self.ind + t)

    def t(self):
        self.tmp += 1
        return f"t{self.tmp}"

    # --- вирази
    def val(self, n):
        k = n.kind
        if k == "num":
            return repr(float(n.value)) if n.value >= 0 else f"({float(n.value)!r})"
        if k == "str":
            return repr(n.value)
        if k == "var":
            return self.name(n.name)
        if k == "field":
            return self.field(n)
        if k == "index":
            return self.index(n)
        if k == "call":
            return self.call(n)
        if k == "unary":
            if n.op == "-":
                return f"(-{self.val(n.operand)})"
            if n.op == "+":
                return self.val(n.operand)
            if n.op == "~":
                return f"float(~rnd({self.val(n.operand)}))"
            return f"(1.0 if {self.cond(n)} else 0.0)"
        if k == "binary":
            op = n.op
            if op in ("+", "-", "*", "/"):
                return f"({self.val(n.left)} {op} {self.val(n.right)})"
            if op in ("div", "mod"):
                return f"g{op}({self.val(n.left)}, {self.val(n.right)})"
            if op in ("|", "&", "^", "<<", ">>"):
                return f"float(rnd({self.val(n.left)}) {op} rnd({self.val(n.right)}))"
            return f"(1.0 if {self.cond(n)} else 0.0)"
        raise NotImplementedError(k)

    def cond(self, n):   # логічний вираз Python; обидва операнди обчислюються завжди (0x52ad44: істина — >= 0.5)
        if n.kind == "binary":
            if n.op in ("==", "!=", "<", "<=", ">", ">="):
                return f"({self.val(n.left)} {n.op} {self.val(n.right)})"
            if n.op in ("&&", "||", "^^"):
                return f"({self.cond(n.left)} {dict(zip(('&&', '||', '^^'), '&|^'))[n.op]} {self.cond(n.right)})"
        if n.kind == "unary" and n.op == "!":
            return f"(not {self.cond(n.operand)})"
        return f"({self.val(n)} >= 0.5)"

    def name(self, n):
        if n in self.loc:
            return "L_" + n
        if n in self.e.res:
            return repr(float(self.e.res[n][1]))
        if n in CONSTANTS:
            return repr(float(CONSTANTS[n]))
        if n in INSTANCE_VARS:
            return self.inst_get(self.s, n)
        if n in GLOBAL_VARS:
            if n == "argument" or (n.startswith("argument") and n[8:].isdigit()):
                return f"A[{int(n[8:] or 0)}]"
            if n in VIEW_VARS:
                return f"R.views[0].{n[5:]}"
            return f"R.gvar_{n}()"
        if n in self.e.globalvars:
            return f"R.gv_get({n!r}, {self.s})"
        return f"{self.s}.u[{n!r}]"

    def inst_get(self, i, n):
        if n == "alarm":
            return f"float({i}.alarm[0])"
        if n in READONLY_FN:
            return f"R.get_{n}({i})"
        return f"{i}.{n}"

    def owner(self, n):
        """field → ('g',), ('i', інстанс) або ('r', вираз)"""
        ob = n.obj
        if ob.kind == "var" and ob.name not in self.loc:
            if ob.name == "global":
                return ("g",)
            if ob.name == "self":
                return ("i", self.s)
            if ob.name == "other":
                return ("i", self.o)
        return ("r", self.val(ob))

    def field(self, n):
        w = self.owner(n)
        if w[0] == "g":
            return f"G[{n.name!r}]"
        if w[0] == "i":
            return self.inst_get(w[1], n.name) if n.name in INSTANCE_VARS else f"{w[1]}.u[{n.name!r}]"
        one = f"R.one({w[1]}, {self.s}, {self.o})"
        return self.inst_get(one, n.name) if n.name in INSTANCE_VARS else f"{one}.u[{n.name!r}]"

    def idx(self, n):
        i = [f"rnd({self.val(x)})" for x in n.idx]
        return i if len(i) == 2 else ["0", i[0]]

    def index(self, n):
        i, j = self.idx(n)
        b = n.base
        if b.kind == "var":
            if b.name in self.loc:
                return f"aget(LA_{b.name}, L_{b.name}, {i}, {j})"
            if b.name == "argument":
                return f"A[{j}]"
            if b.name in VIEW_VARS:
                return f"R.views[{j}].{b.name[5:]}"
            inst, name = self.s, b.name
        else:
            w = self.owner(b)
            if w[0] == "g":
                return f"uget(G, GA, {b.name!r}, {i}, {j})"
            inst, name = (w[1] if w[0] == "i" else f"R.one({w[1]}, {self.s}, {self.o})"), b.name
        if name == "alarm":
            return f"float({inst}.alarm[{j}])"
        if name in INSTANCE_VARS or name in GLOBAL_VARS:
            return self.name(name)   # x[0] ≡ x
        if b.kind == "var" and name in self.e.globalvars:
            return f"uget(*R.gv_place({name!r}, {inst}), {i}, {j})"
        return f"iget({inst}, {name!r}, {i}, {j})"

    def call(self, n):
        a = [self.val(x) for x in n.args]
        r = self.e.res.get(n.name)
        if r and r[0] == "scripts":
            a += ["0.0"] * (16 - len(a))
            return f"R.script({r[1]}, {self.s}, {self.o}, [{', '.join(a)}])"
        if (n.name.startswith("draw_") and n.name != "draw_set_font") or n.name in NOOP:
            return f"nop({', '.join(a)})"
        if "b_" + n.name not in BUILTINS:
            self.e.missing.add(n.name)
            return f"R.unknown({n.name!r})"
        return f"b_{n.name}({', '.join([self.s, self.o] + a)})"

    # --- оператори
    def block(self, n):
        if n.kind == "block":
            for m in n.body:
                self.stmt(m)
        else:
            self.stmt(n)

    def body(self, n):
        self.ind += 1
        k = len(self.out)
        self.block(n)
        if len(self.out) == k:
            self.put("pass")
        self.ind -= 1

    def stmt(self, n):
        k = n.kind
        if k == "block":
            self.block(n)
        elif k == "assign":
            self.assign(n)
        elif k == "expr_stmt":
            self.put(self.val(n.expr))
        elif k == "if":
            self.put(f"if {self.cond(n.cond)}:")
            self.body(n.then)
            if n.els is not None:
                self.put("else:")
                self.body(n.els)
        elif k == "while":
            self.put(f"while {self.cond(n.cond)}:")
            self.body(n.body)
        elif k == "do_until":
            self.put("while True:")
            self.body(n.body)
            self.put(f"  if {self.cond(n.cond)}: break")
        elif k == "repeat":
            self.put(f"for _ in range(rnd({self.val(n.count)})):")
            self.body(n.body)
        elif k == "for":
            self.stmt(n.init)
            self.put(f"while {self.cond(n.cond)}:")
            self.body(n.body)
            self.ind += 1
            self.stmt(n.step)
            self.ind -= 1
        elif k == "with":
            s, o = self.s, self.o
            i = "s" + self.t()
            self.put(f"for {i} in R.with_({self.val(n.target)}, {s}, {o}):")
            self.s, self.o = i, s
            self.body(n.body)
            self.s, self.o = s, o
        elif k == "switch":
            v, m = self.t(), self.t()
            self.put(f"{v} = {self.val(n.value)}; {m} = False")
            self.put("while True:")
            self.ind += 1
            for c in n.body:
                if c.kind == "case":
                    self.put(f"if not {m} and {v} == {self.val(c.value)}: {m} = True")
                elif c.kind == "default":
                    assert not any(x.kind == "case" for x in n.body[n.body.index(c):]), "default не останній"
                    self.put(f"{m} = True")
                else:
                    self.put(f"if {m}:")
                    self.body(c)
            self.put("break")
            self.ind -= 1
        elif k in ("exit",):
            self.put("return 0.0")
        elif k == "return":
            self.put(f"return {self.val(n.value)}")
        elif k in ("break", "continue"):
            self.put(k)
        elif k == "vardecl":
            pass
        elif k == "globalvardecl":   # інструкція: ім'я стає глобальним з цієї миті (0x52c7c6)
            for x in n.names:
                self.put(f"R.gv_declare({x!r})")
        else:
            raise NotImplementedError(k)

    def assign(self, n):
        t, op = n.target, n.op
        b = t.base if t.kind == "index" else t
        # 0x52b7c4: спершу посилання (об'єкт, індекс), далі права частина, потім читання змінної
        i = j = None
        if t.kind == "index":
            i, j = self.idx(t)
            if not (i.isdigit() and j[4:-1].replace(".", "").isdigit()):
                x, y = self.t(), self.t()
                self.put(f"{x} = {i}; {y} = {j}")
                i, j = x, y
        if b.kind == "field":
            w = self.owner(b)
            name = b.name
            if w[0] == "r":
                x = self.t()
                self.put(f"{x} = {w[1]}")
                v = self.t()
                self.put(f"{v} = {self.val(n.value)}")
                if op not in ("=", ":="):
                    cur = self.read(f"R.one({x}, {self.s}, {self.o})", name, i, j)
                    self.put(f"{v} = {self.combine(op, cur, v)}")
                it = "i" + self.t()
                self.put(f"for {it} in R.targets({x}, {self.s}, {self.o}):")
                self.ind += 1
                self.write(it, name, i, j, v)
                self.ind -= 1
                return
            inst = "g" if w[0] == "g" else w[1]
        else:
            inst, name = self.s, b.name
        plain = b.kind == "var"
        v = self.val(n.value)
        if op not in ("=", ":="):
            x = self.t()
            self.put(f"{x} = {v}")
            v = self.combine(op, self.val(t) if plain and i is None else self.read(inst, name, i, j, plain), x)
        self.write(inst, name, i, j, v, plain)

    @staticmethod
    def combine(op, cur, v):
        o = op[:-1]
        if o == "/":
            return f"gquot({cur}, {v})"
        return f"{cur} {o} {v}" if o in "+-*/" else f"float(rnd({cur}) {o} rnd({v}))"

    def read(self, inst, name, i, j, plain=False):
        if inst == "g":
            return f"G[{name!r}]" if i is None else f"uget(G, GA, {name!r}, {i}, {j})"
        if plain and name in self.loc:
            return f"L_{name}" if i is None else f"aget(LA_{name}, L_{name}, {i}, {j})"
        if plain and name in VIEW_VARS:
            return f"R.views[{j or 0}].{name[5:]}"
        if name == "alarm":
            return f"float({inst}.alarm[{j or 0}])"
        if name in INSTANCE_VARS:
            return self.inst_get(inst, name)
        if plain and name in self.e.globalvars and i is not None:
            return f"uget(*R.gv_place({name!r}, {inst}), {i}, {j})"
        return f"{inst}.u[{name!r}]" if i is None else f"iget({inst}, {name!r}, {i}, {j})"

    def write(self, inst, name, i, j, v, plain=False):
        if inst == "g":
            self.put(f"G[{name!r}] = {v}" if i is None else f"uset(G, GA, {name!r}, {i}, {j}, {v})")
        elif plain and name in self.loc:
            self.put(f"L_{name} = {v}" if i is None else f"LA_{name}[{i}, {j}] = {v}")
        elif plain and name.startswith("argument") and (name == "argument" or name[8:].isdigit()):
            self.put(f"A[{(j or 0) if name == 'argument' else name[8:]}] = {v}")
        elif plain and name in VIEW_VARS:
            self.put(f"R.view_set({j or 0}, {name[5:]!r}, {v})")
        elif name == "alarm":
            self.put(f"{inst}.alarm[{j or 0}] = rnd({v})")
        elif name in PLAIN:
            self.put(f"{inst}.{name} = {v}")
        elif name in INSTANCE_VARS:
            self.put(f"R.set_{name}({inst}, {v})")
        elif plain and name in GLOBAL_VARS:
            self.put(f"R.gset_{name}({v})")
        elif plain and name in self.e.globalvars:
            self.put(f"R.gv_set({name!r}, {inst}, {v})" if i is None else f"uset(*R.gv_place({name!r}, {inst}), {i}, {j}, {v})")
        elif i is None:
            self.put(f"{inst}.u[{name!r}] = {v}")
        else:
            self.put(f"uset({inst}.u, {inst}.ua, {name!r}, {i}, {j}, {v})")


def aget(arr, scalar, i, j):
    if (i, j) in arr:
        return arr[i, j]
    if i == 0 and j == 0:
        return scalar
    raise GMError("Unknown variable or array index out of bounds")


def uget(d, da, name, i, j):   # a ≡ a[0,0]
    if i == 0 and j == 0:
        return d[name]
    try:
        return da[name][i, j]
    except KeyError:
        if Vars.lenient:
            Vars.unset.add(name)
            return 0.0
        raise GMError(f"Unknown variable {name} or array index out of bounds [{i},{j}]") from None


def uset(d, da, name, i, j, v):
    if i == 0 and j == 0:
        d[name] = v
    else:
        d.setdefault(name, 0.0)
        da.setdefault(name, {})[i, j] = v


def iget(inst, name, i, j):
    return uget(inst.u, inst.ua, name, i, j)


def gdiv(a, b):   # 0x52a68a: до нуля
    return float(math.trunc(a / b))


def gquot(a, b):   # x /= y (0x52bab4): результат операції не перевіряється, тож за y = 0 лишається старе x, а код іде далі
    return a / b if b else a


def gmod(a, b):   # 0x52a71e
    return a - math.trunc(a / b) * b


def nop(*a):
    return 0.0


# ---------------------------------------------------------------- модель

class Vars(dict):
    """Змінні інстанса / глобальні. Незадана змінна в раннері — помилка й кінець коду події; у режимі lenient (штучні старти
    в кімнаті, де в грі таке неможливе) — 0 і запис у unset, як у рантаймі PS2."""
    lenient = False
    unset = None

    def __missing__(self, k):
        if not Vars.lenient:
            raise KeyError(k)
        Vars.unset.add(k)
        return 0.0


class Inst:
    __slots__ = ("id", "object_index", "x", "y", "xprevious", "yprevious", "xstart", "ystart", "hspeed", "vspeed", "direction",
                 "speed", "friction", "gravity", "gravity_direction", "path_index", "path_position", "path_positionprevious",
                 "path_speed", "path_scale", "path_orientation", "path_endaction", "path_x", "path_y", "solid", "persistent",
                 "mask_index", "alarm", "visible", "sprite_index", "image_index", "image_speed", "depth", "image_xscale",
                 "image_yscale", "image_angle", "image_alpha", "image_blend", "u", "ua", "dead", "bb", "prec")

    def __init__(self, iid, ob, obj, x, y):   # 0x4acc54
        self.id, self.object_index = float(iid), float(ob)
        self.x = self.xprevious = self.xstart = x
        self.y = self.yprevious = self.ystart = y
        self.hspeed = self.vspeed = self.direction = self.speed = self.friction = self.gravity = 0.0
        self.gravity_direction = 270.0
        self.path_index, self.path_position, self.path_positionprevious = -1.0, 0.0, 0.0
        self.path_speed, self.path_scale, self.path_orientation, self.path_endaction = 0.0, 1.0, 0.0, 0.0
        self.path_x = self.path_y = 0.0
        self.solid, self.persistent, self.visible = float(obj["solid"]), float(obj["persistent"]), float(obj["visible"])
        self.mask_index, self.sprite_index, self.depth = float(obj["mask"]), float(obj["sprite"]), float(obj["depth"])
        self.alarm = [-1] * 12
        self.image_index, self.image_speed, self.image_xscale, self.image_yscale = 0.0, 1.0, 1.0, 1.0
        self.image_angle, self.image_alpha, self.image_blend = 0.0, 1.0, 16777215.0
        self.u, self.ua = Vars(), {}
        self.dead = False
        self.bb = None
        self.prec = False


class View:
    __slots__ = ("visible", "xview", "yview", "wview", "hview", "angle", "xport", "yport", "wport", "hport", "hborder", "vborder",
                 "hspeed", "vspeed", "object")


class Path:   # docs/GM7_RUNNER.md, 7.1–7.2
    def __init__(self):
        self.pts, self.closed, self.nodes, self.length = [], True, [], 0.0

    def rebuild(self):
        p = self.pts + (self.pts[:1] if self.closed else [])
        self.nodes, d = [], 0.0
        for k, (x, y, sp) in enumerate(p):
            if k:
                d += math.sqrt((x - p[k - 1][0]) ** 2 + (y - p[k - 1][1]) ** 2)
            self.nodes.append((x, y, sp, d))
        self.length = d

    def at(self, pos):   # 0x4ab330
        n = self.nodes
        if not n:
            return 0.0, 0.0, 100.0
        if len(n) == 1 or self.length == 0:
            return n[0][:3]
        pos = min(max(pos, 0.0), 1.0)
        if pos == 0:
            return n[0][:3]
        if pos == 1:
            return n[-1][:3]
        d, i = self.length * pos, 0
        while i < len(n) - 2 and d >= n[i + 1][3]:
            i += 1
        a, b = n[i], n[i + 1]
        w = b[3] - a[3]
        if w == 0:
            return a[:3]
        return tuple((b[k] - a[k]) * (d - a[3]) / w + a[k] for k in range(3))


BUILTINS = {}
NOOP = {"surface_set_target", "surface_reset_target", "d3d_set_projection_ortho", "d3d_set_fog", "texture_set_interpolation",
        "sound_loop", "mouse_clear", "screen_refresh", "screen_save", "sprite_save", "surface_save", "sleep",
        "set_automatic_draw", "external_free", "mp_grid_draw", "show_message", "tile_layer_show", "tile_layer_hide",
        "surface_get_texture", "show_error"}


def builtin(f):
    BUILTINS[f.__name__] = f
    return f


class Engine:
    def __init__(self, seed=0, log=None, lenient=False):
        def load(n):
            with open(os.path.join(EXT, n), encoding="utf-8") as f:
                return json.load(f)
        ids = load("ids.json")
        self.res = {}
        for kind in ("objects", "sprites", "sounds", "rooms", "backgrounds", "fonts", "scripts", "timelines", "paths"):
            for k, n in enumerate(ids[kind]):
                if n:
                    self.res.setdefault(n, (kind, k))   # перший за індексом (0x4b1324)
        self.objects = {o["index"]: o for o in load("objects.json")}
        self.sprites = {s["index"]: s for s in load("sprites.json")}
        self.nsprites = self.own_sprites = max(self.sprites) + 1
        self.fonts = load("fonts.json")
        self.sounds = {s["index"]: s for s in load("sounds.json")} if os.path.isfile(os.path.join(EXT, "sounds.json")) else {}
        self.scripts = {}
        self.script_ids = ids["scripts"]
        self.room_names = ids["rooms"]
        rooms = load("rooms.json")
        self.room_order = rooms["room_order"]
        self.room_files = {q["index"]: q["file"] for q in rooms["rooms"]}
        self.room_data = {}
        self.missing = set()
        self.masks = {}
        self.log = log if log is not None else []
        self.seed = seed
        self.G, self.GA = Vars(), {}
        Vars.lenient, Vars.unset = lenient, set()
        self.gv = set()
        self.globalvars = set()
        self.ns = {"R": self, "G": self.G, "GA": self.GA, "rnd": rnd, "gdiv": gdiv, "gquot": gquot, "gmod": gmod, "aget": aget, "uget": uget,
                   "uset": uset, "iget": iget, "nop": nop}
        for k, f in BUILTINS.items():
            self.ns[k] = f.__get__(self)
        self.find_globalvars()
        # події: найближчий предок, що має подію (0x4b3540)
        self.code = {}
        self.events = {}
        for i, o in self.objects.items():
            for e in o["events"]:
                t = EVENT[e["type"]]
                self.events[i, t, e["number"]] = e
        self.parents = {i: self.chain(i) for i in self.objects}
        self.found = {}
        self.having = {}   # (тип, номер) → об'єкти за зростанням
        for t, num in {(t, n) for _, t, n in self.events}:
            self.having[t, num] = [i for i in sorted(self.objects) if self.find_event(i, t, num)]
        # пари колізій (0x53bf80): власник події → ціль, за зростанням індексів
        self.pairs = []
        targets = {n for _, t, n in self.events if t == 4}
        for a in sorted(self.objects):
            for b in sorted(self.objects):
                if any(c in targets and self.find_event(a, 4, c) for c in self.parents[b]):
                    self.pairs.append((a, b))
        self.files = {}
        self.handles = {}
        self.dll = []
        self.songs = {}
        self.pad = {"buttons": 0, "lx": 0, "ly": 0, "rx": 0, "ry": 0, "lt": 0, "rt": 0}
        self.lists, self.grids, self.paths, self.surfaces = [], [], [None], {}
        self.playing = {}
        self.frame = 0
        self.errors = []
        self.main, self.inactive = [], []
        self.room = -1
        self.pending = None
        self.view_now, self.ended = 0, False
        self.current = None   # подія, що виконується: (власник, тип, номер)
        self.font = -1
        self.saved_rooms = {}
        self.room_persist = {}
        self.last_id = load("settings.json")["last_instance_id"]
        self.started = False
        self.auto_id = 0
        self.tiles = []   # (x, y, ширина, висота, глибина, номер) — лише для tile_layer_find / exists / delete (фургон у вітрині)

    # --- код
    def find_globalvars(self):
        def walk(n):
            if n.kind == "globalvardecl":
                self.globalvars.update(n.names)
            for v in n.a.values():
                for m in (v if isinstance(v, list) else [v]):
                    if hasattr(m, "kind"):
                        walk(m)
        for d in ("scripts", "objects"):
            for f in os.listdir(os.path.join(EXT, d)):
                with open(os.path.join(EXT, d, f), encoding="utf-8") as h:
                    src = h.read()
                if "globalvar" in src and d == "scripts":
                    walk(parse(src))

    def compile(self, src, name):
        text = Compiler(self, parse(src)).text("f")
        env = self.ns
        exec(compile(text, name, "exec"), env)
        return env.pop("f")

    def script(self, k, s, o, a):
        f = self.scripts.get(k)
        if f is None:
            n = self.script_ids[k]
            with open(os.path.join(EXT, "scripts", n + ".gml"), encoding="utf-8") as h:
                f = self.scripts[k] = self.compile(h.read(), "script " + n)
        return f(s, o, a)

    def unknown(self, n):
        raise GMError("немає функції " + n)

    def chain(self, i):
        c = []
        while i in self.objects:
            c.append(i)
            i = self.objects[i]["parent"]
        return c

    def find_event(self, ob, t, num):
        k = (ob, t, num)
        if k not in self.found:
            self.found[k] = next((c for c in self.parents[ob] if (c, t, num) in self.events), None) if ob in self.parents else None
            if self.found[k] is None and ob in self.parents:
                self.found[k] = False
        f = self.found[k]
        return False if f is None or f is False else (f, t, num)

    def actions(self, key):
        c = self.code.get(key)
        if c is None:
            c = []
            for a in self.events[key]["actions"]:
                name = f"{self.objects[key[0]]['name']} {self.events[key]['type']} {key[2]}"
                if a["kind"] == 7:
                    c.append(("code", self.compile(a["args"][0], name), a["applies_to"]))
                elif a["fn_name"] == "action_execute_script":
                    args = ", ".join(a["args"][1:6])
                    c.append(("code", self.compile(f"{self.script_ids[int(a['args'][0])]}({args})", name), a["applies_to"]))
                elif a["fn_name"] == "action_if_variable":
                    op = {"0": "==", "1": "<", "2": ">"}[a["args"][2]]
                    c.append(("if", self.compile(f"return ({a['args'][0]}) {op} ({a['args'][1]})", name), a["applies_to"]))
                else:
                    raise NotImplementedError(a)
            self.code[key] = c
        return c

    def guarded(self, f, s, o, where):
        try:
            return f(s, o, [0.0] * 16)
        except (GMError, KeyError, TypeError, ZeroDivisionError, AttributeError) as ex:
            self.errors.append((self.frame, self.room_names[self.room] if self.room >= 0 else "-", where, repr(ex)))
            if self.log is not None:
                self.log.append(self.errors[-1])
            return 0.0

    def event(self, s, o, t, num, ob=None):   # 0x4b37ac: після room_goto жодна подія не запускається
        if self.pending is not None:
            return
        key = self.find_event(int(s.object_index) if ob is None else ob, t, num)
        if not key:
            return
        outer, self.current = self.current, key
        self.run_actions(key, s, o)
        self.current = outer

    def run_actions(self, key, s, o):
        skip = False
        for kind, f, to in self.actions(key):
            if skip:
                skip = False
                continue
            who, oth = (s, o) if to != -2 else (o, s)
            r = self.guarded(f, who, oth, f.__code__.co_filename)
            if kind == "if" and r < 0.5:
                skip = True

    # --- списки (розділ 13.1)
    def rebuild(self):
        self.exact, self.fam = {}, {}
        for i in self.main:
            self.enlist(i)

    def enlist(self, i):
        ob = int(i.object_index)
        self.exact.setdefault(ob, []).append(i)
        for c in self.parents[ob]:
            self.fam.setdefault(c, []).append(i)

    def cleanup(self):   # 0x4b05c0
        if any(i.dead for i in self.main):
            self.main = [i for i in self.main if not i.dead]
            self.rebuild()

    def new_instance(self, ob, x, y, iid):
        i = Inst(iid, ob, self.objects[ob], x, y)
        self.main.append(i)
        self.enlist(i)
        return i

    def create(self, ob, x, y):
        self.last_id += 1
        i = self.new_instance(ob, x, y, self.last_id)
        self.event(i, i, 0, 0)
        return i

    def family(self, ob, s, o):
        """функції з аргументом-об'єктом: інстанси, що ще не знищені"""
        ob = rnd(ob)
        if ob == -1:
            return [s]
        if ob == -2:
            return [o]
        if ob == -3:
            return [i for i in self.main if not i.dead]
        if ob >= 100000:
            return [i for i in self.main if i.id == ob and not i.dead][:1]
        return [i for i in self.fam.get(ob, ()) if not i.dead]

    def with_(self, ob, s, o):   # 0x52c1fc: кількість зафіксовано, знищені пропускаються на місці
        ob = rnd(ob)
        if ob == -1 or ob == -2:
            yield s if ob == -1 else o
            return
        if ob >= 100000:
            yield from [i for i in self.main if i.id == ob and not i.dead][:1]
            return
        for k in range(len(self.main if ob == -3 else self.fam.get(ob, ()))):
            now = self.main if ob == -3 else self.fam.get(ob, ())
            if k < len(now) and not now[k].dead:
                yield now[k]

    def targets(self, ob, s, o):
        return self.family(ob, s, o)

    def one(self, ob, s, o):
        k = rnd(ob)
        if k == -1:
            return s
        if k == -2:
            return o
        for i in (self.main if k == -3 or k >= 100000 else self.fam.get(k, ())):
            if not i.dead and (k < 100000 or i.id == k):
                return i
        if Vars.lenient:
            Vars.unset.add(f"<{self.objects[k]['name'] if k in self.objects else k}>")
            i = Inst(0, 0, self.objects[0], 0.0, 0.0)
            i.direction = i.image_xscale = i.image_yscale = i.image_alpha = i.image_blend = i.image_speed = i.depth = 0.0
            i.sprite_index = i.mask_index = i.object_index = i.visible = i.gravity_direction = i.path_scale = i.path_index = 0.0
            i.alarm = [0] * 12
            return i
        raise GMError(f"Unknown variable: немає інстанса {k}")

    # --- змінні
    def gv_declare(self, n):
        self.gv.add(n)
        self.G.setdefault("\0" + n, 0.0)

    def gv_get(self, n, s):
        return self.G["\0" + n] if n in self.gv else s.u[n]

    def gv_set(self, n, s, v):
        if n in self.gv:
            self.G["\0" + n] = v
        else:
            s.u[n] = v

    def gv_place(self, n, s):
        return (self.G, self.GA, "\0" + n) if n in self.gv else (s.u, s.ua, n)

    def spr(self, k):
        return self.sprites.get(int(k))

    def get_sprite_width(self, i):
        s = self.spr(i.sprite_index)
        return s["width"] * i.image_xscale if s else 0.0

    def get_sprite_height(self, i):
        s = self.spr(i.sprite_index)
        return s["height"] * i.image_yscale if s else 0.0

    def get_sprite_xoffset(self, i):
        s = self.spr(i.sprite_index)
        return s["xorig"] * i.image_xscale if s else 0.0

    def get_sprite_yoffset(self, i):
        s = self.spr(i.sprite_index)
        return s["yorig"] * i.image_yscale if s else 0.0

    def get_image_number(self, i):
        s = self.spr(i.sprite_index)
        return float(len(s["frames"])) if s else 0.0

    def get_bbox_left(self, i): return float(self.bbox(i)[0])
    def get_bbox_top(self, i): return float(self.bbox(i)[1])
    def get_bbox_right(self, i): return float(self.bbox(i)[2])
    def get_bbox_bottom(self, i): return float(self.bbox(i)[3])

    def set_x(self, i, v): i.x = v + 0.0; i.bb = None
    def set_y(self, i, v): i.y = v + 0.0; i.bb = None
    def set_image_xscale(self, i, v): i.image_xscale = v; i.bb = None
    def set_image_yscale(self, i, v): i.image_yscale = v; i.bb = None
    def set_image_angle(self, i, v): i.image_angle = v; i.bb = None
    def set_mask_index(self, i, v): i.mask_index = float(rnd(v)); i.bb = None
    def set_solid(self, i, v): i.solid = 1.0 if rnd(v) > 0.5 else 0.0
    def set_visible(self, i, v): i.visible = 1.0 if rnd(v) > 0.5 else 0.0
    def set_persistent(self, i, v): i.persistent = 1.0 if rnd(v) > 0.5 else 0.0
    def set_image_blend(self, i, v): i.image_blend = float(rnd(v))
    def set_path_index(self, i, v): i.path_index = float(rnd(v))
    def set_path_position(self, i, v): i.path_position = min(max(v, 0.0), 1.0)
    def set_path_endaction(self, i, v): i.path_endaction = float(rnd(v))

    def set_sprite_index(self, i, v):   # 0x4ac900
        i.sprite_index = float(rnd(v))
        s = self.spr(i.sprite_index)
        if (len(s["frames"]) if s else 0) <= math.floor(i.image_index):
            i.image_index = 0.0
        i.bb = None

    def polar(self, i):   # 0x4ac618
        h, v = i.hspeed, i.vspeed
        if h == 0:
            i.direction = 270.0 if v > 0 else 90.0 if v < 0 else 0.0
        else:
            a = math.atan2(v, h) * 180 / PI
            i.direction = -a if a <= 0 else 360 - a
        d = fudge(i.direction)
        i.direction = d - math.floor(d / 360) * 360
        i.speed = fudge(math.sqrt(h * h + v * v))

    def cart(self, i):   # 0x4ac800
        i.hspeed = fudge(math.cos(rad(i.direction)) * i.speed)
        i.vspeed = fudge(math.sin(rad(i.direction)) * -i.speed)

    def set_hspeed(self, i, v):
        if i.hspeed != v:
            i.hspeed = v
            self.polar(i)

    def set_vspeed(self, i, v):
        if i.vspeed != v:
            i.vspeed = v
            self.polar(i)

    def set_speed(self, i, v):
        if i.speed != v:
            i.speed = v
            self.cart(i)

    def set_direction(self, i, v):
        if i.direction != v:
            i.direction = v - math.floor(v / 360) * 360
            self.cart(i)

    def motion(self, i, d, sp):   # 0x4ad780
        i.hspeed += math.cos(rad(d)) * sp
        i.vspeed -= math.sin(rad(d)) * sp
        self.polar(i)

    def gvar_room(self): return float(self.room)
    def gvar_room_width(self): return float(self.width)
    def gvar_room_height(self): return float(self.height)
    def gvar_room_last(self): return float(self.room_order[-1])
    def gvar_room_first(self): return float(self.room_order[0])
    def gvar_room_persistent(self): return float(self.persistent)
    def gvar_working_directory(self): return ""
    def gvar_mouse_x(self): return 0.0
    def gvar_mouse_y(self): return 0.0
    def gvar_keyboard_lastkey(self): return 0.0
    def gvar_view_enabled(self): return float(self.views_on)
    def gvar_view_current(self): return float(self.view_now)
    def gvar_background_showcolor(self): return 1.0
    def gvar_current_time(self): return float(self.frame * 1000 // self.speed)
    def gset_room(self, v): self.pending = ("room", rnd(v))
    def gset_room_persistent(self, v): self.persistent = v >= 0.5
    def gset_view_enabled(self, v): self.views_on = v >= 0.5
    def gset_background_showcolor(self, v): pass

    def view_set(self, k, name, v):
        setattr(self.views[k], name, float(v) if name == "angle" else float(rnd(v)))

    # --- маски й колізії
    def bbox(self, i):   # 0x4ac250
        if i.bb is not None:
            return i.bb
        s = self.spr(i.mask_index if i.mask_index >= 0 else i.sprite_index)
        if not s:
            i.prec = False
            i.bb = (-100000, -100000, -100000, -100000)
            return i.bb
        i.prec = s["precise"] != 0
        x, y, xs, ys, xo, yo = i.x, i.y, i.image_xscale, i.image_yscale, s["xorig"], s["yorig"]
        l, t, r, b = s["bbox_left"], s["bbox_top"], s["bbox_right"], s["bbox_bottom"]
        if i.image_angle == 0:
            L, R = rnd((l - xo) * xs + x), rnd((r - xo + 1) * xs + x - 1)
            T, B = rnd((t - yo) * ys + y), rnd((b - yo + 1) * ys + y - 1)
            i.bb = (min(L, R), min(T, B), max(L, R), max(T, B))
            return i.bb
        l, r = (min(l, r) - xo) * xs, (max(l, r) - xo + 1) * xs - 1
        t, b = (min(t, b) - yo) * ys, (max(t, b) - yo + 1) * ys - 1
        c, n = math.cos(rad(i.image_angle)), math.sin(rad(i.image_angle))
        i.bb = (rnd(min(c * r, c * l) + x + min(n * b, n * t)), rnd(min(c * b, c * t) + y - max(n * r, n * l)),
                rnd(max(c * r, c * l) + x + max(n * b, n * t)), rnd(max(c * b, c * t) + y - min(n * r, n * l)))
        return i.bb

    def mask(self, k, frame):
        """→ (ширина, висота, байти альфи) або None — неточний спрайт (весь кадр)"""
        m = self.masks.get((k, frame))
        if m is None:
            from PIL import Image
            s = self.sprites[k]
            im = Image.open(os.path.join(EXT, "sprites", s["dir"], f"{frame}.png")).convert("RGBA").getchannel("A")
            m = self.masks[k, frame] = im.tobytes()
        return m

    def probe(self, i):
        """функція «піксель (px, py) належить масці інстанса» (0x4a6368) або None"""
        k = int(i.mask_index if i.mask_index >= 0 else i.sprite_index)
        s = self.sprites.get(k)
        if not s or not s["frames"]:
            return None
        w, h, xo, yo, X, Y = s["width"], s["height"], s["xorig"], s["yorig"], rnd(i.x), rnd(i.y)
        data = self.mask(k, math.floor(i.image_index) % len(s["frames"])) if s["precise"] else None
        xs, ys = i.image_xscale, i.image_yscale
        n, c = math.sin(rad(-i.image_angle)), math.cos(rad(-i.image_angle))
        turned = i.image_angle != 0

        def hit(px, py):
            dx, dy = px - X, py - Y
            if turned:
                mx, my = math.floor((dx * c + dy * n) / xs + xo), math.floor((dy * c - dx * n) / ys + yo)
            else:
                mx, my = math.floor(dx / xs + xo), math.floor(dy / ys + yo)
            return 0 <= mx < w and 0 <= my < h and (data is None or data[my * w + mx] != 0)
        return hit

    def coll(self, a, b):   # 0x4ae7c4
        A, B = a.bb or self.bbox(a), b.bb or self.bbox(b)
        if A[2] + 1 <= B[0] or B[2] + 1 <= A[0] or A[3] + 1 <= B[1] or B[3] + 1 <= A[1] or a is b or a.dead or b.dead:
            return False
        if not a.prec and not b.prec:
            return True
        p, q = self.probe(a), self.probe(b)
        if p is None or q is None:
            return False
        ys = range(max(A[1], B[1]), min(A[3], B[3]) + 1)
        return any(p(x, y) and q(x, y) for x in range(max(A[0], B[0]), min(A[2], B[2]) + 1) for y in ys)

    def at(self, i, x, y, f):
        ox, oy, bb = i.x, i.y, i.bb
        i.x, i.y, i.bb = x, y, None
        r = f()
        i.x, i.y, i.bb = ox, oy, bb
        return r

    def free(self, i, x, y):   # 0x4d7d48
        return self.at(i, x, y, lambda: not any(j.solid and self.coll(j, i) for j in self.main))

    def empty(self, i, x, y):   # 0x4d7cb8
        return self.at(i, x, y, lambda: not any(self.coll(j, i) for j in self.main))

    def slide(self, i, d, dist, free, until):   # 0x4d809c (until = False), 0x4d8180 (True)
        n = 1000 if dist <= 0 else rnd(dist)
        dx, dy = math.cos(rad(d)), -math.sin(rad(d))
        if free(i, i.x, i.y) == until:
            return
        for _ in range(n):
            if until:
                self.set_x(i, i.x + dx)
                self.set_y(i, i.y + dy)
                if free(i, i.x, i.y):
                    return
            else:
                if not free(i, i.x + dx, i.y + dy):
                    return
                self.set_x(i, i.x + dx)
                self.set_y(i, i.y + dy)

    def bounce(self, i, free):   # 0x4d84a7
        if not free(i, i.x, i.y):
            self.set_x(i, i.xprevious)
            self.set_y(i, i.yprevious)
        xb, yb = not free(i, i.x + i.hspeed, i.y), not free(i, i.x, i.y + i.vspeed)
        d = not free(i, i.x + i.hspeed, i.y + i.vspeed)
        both = (xb and yb) or (not xb and not yb and d)
        if xb or both:
            self.set_hspeed(i, -i.hspeed)
        if yb or both:
            self.set_vspeed(i, -i.vspeed)

    def in_rect(self, i, x1, y1, x2, y2):   # 0x4adfa0, точно
        A = self.bbox(i)
        if A[2] + 1 <= x1 or A[0] > x2 or A[3] + 1 <= y1 or A[1] > y2 or i.dead:
            return False
        if not i.prec:
            return True
        p = self.probe(i)
        return p is not None and any(p(x, y) for x in range(max(A[0], x1), min(A[2], x2) + 1)
                                     for y in range(max(A[1], y1), min(A[3], y2) + 1))

    def on_line(self, i, x1, y1, x2, y2):   # 0x4ae540, 0x4a6f80
        L, T, R, B = self.bbox(i)
        if R + 1 <= min(x1, x2) or L > max(x1, x2) or B + 1 <= min(y1, y2) or T > max(y1, y2) or i.dead:
            return False
        if x2 < x1:
            x1, y1, x2, y2 = x2, y2, x1, y1
        if L > x1:
            y1 = (L - x1) * (y2 - y1) / (x2 - x1) + y1
            x1 = L
        if R + 1 < x2:
            y2 = (R + 1 - x2) * (y2 - y1) / (x2 - x1) + y2
            x2 = R + 1
        if (T > y1 and T > y2) or (y1 >= B + 1 and y2 >= B + 1):
            return False
        if not i.prec:
            return True
        p = self.probe(i)
        if p is None:
            return False
        x1, y1, x2, y2 = rnd(x1), rnd(y1), rnd(x2), rnd(y2)
        if x1 == x2 or y1 == y2:
            return any(p(x, y) for x in range(max(min(x1, x2), L), min(max(x1, x2), R) + 1)
                       for y in range(max(min(y1, y2), T), min(max(y1, y2), B) + 1))
        if abs(x2 - x1) >= abs(y2 - y1):
            if x2 < x1:
                x1, y1, x2, y2 = x2, y2, x1, y1
            k = (y2 - y1) / (x2 - x1)
            return any(p(x, (x - x1) * k + y1) for x in range(max(x1, L), min(x2, R) + 1))
        if y2 < y1:
            x1, y1, x2, y2 = x2, y2, x1, y1
        k = (x2 - x1) / (y2 - y1)
        return any(p((y - y1) * k + x1, y) for y in range(max(y1, T), min(y2, B) + 1))

    # --- рух
    def path_step(self, i):   # 0x4ada80 (розділ 7.4)
        k = int(i.path_index)
        p = self.paths[k] if 0 <= k < len(self.paths) else None
        if p is None or not p.length > 0 or i.path_speed == 0:
            return False
        a = PI * i.path_orientation / 180
        t = p.at(i.path_position)[2] / (100 * i.path_scale)
        i.path_position = i.path_speed * t / p.length + i.path_position
        end = i.path_position >= 1 or i.path_position <= 0
        if end:
            assert i.path_endaction == 0, "endaction"
            i.path_position, i.path_index = 1.0, -1.0
        x, y, _ = p.at(i.path_position)
        x0, y0, _ = p.at(0.0)
        x, y = x - x0, y - y0
        nx = (math.cos(a) * x + math.sin(a) * y) * i.path_scale + i.path_x
        ny = (math.cos(a) * y - math.sin(a) * x) * i.path_scale + i.path_y
        self.set_hspeed(i, nx - i.x)
        self.set_vspeed(i, ny - i.y)
        self.set_speed(i, 0.0)
        self.set_x(i, nx)
        self.set_y(i, ny)
        return end

    def move(self, i):
        if i.friction != 0:   # 0x4ad7ec
            n = i.speed - i.friction if i.speed > 0 else i.speed + i.friction
            if (i.speed > 0 and n < 0) or (i.speed < 0 and n > 0):
                self.set_speed(i, 0.0)
            elif i.speed != 0:
                self.set_speed(i, n)
        if i.gravity != 0:
            self.motion(i, i.gravity_direction, i.gravity)
        if self.path_step(i):
            self.event(i, i, 7, 8)
        if i.hspeed or i.vspeed:
            i.x += i.hspeed
            i.y += i.vspeed
            i.bb = None

    def each(self, t, num, f=None):   # 0x53cf74: об'єкти за індексом, кількість на старті, знищені — пропуск
        for ob in self.having.get((t, num), ()):
            for k in range(len(self.exact.get(ob, ()))):
                now = self.exact.get(ob, ())
                if k < len(now) and not now[k].dead:
                    f(now[k]) if f else self.event(now[k], now[k], t, num)

    def alarms(self):   # 0x53ce80
        for num in range(12):
            def tick(i, num=num):
                if i.alarm[num] >= 0:
                    i.alarm[num] -= 1
                if i.alarm[num] == 0:
                    self.event(i, i, 2, num)
            self.each(2, num, tick)

    def outside(self, i):   # 0x53d00c
        if self.spr(i.sprite_index) or self.spr(i.mask_index):
            L, T, R, B = self.bbox(i)
        else:
            L = R = i.x
            T = B = i.y
        if R < 0 or L > self.width or B < 0 or T > self.height:
            self.event(i, i, 7, 0)

    def collisions(self):   # 0x53c22c
        def back(i):
            self.set_x(i, i.xprevious)
            self.set_y(i, i.yprevious)
            i.path_position = min(max(i.path_positionprevious, 0.0), 1.0)
        for oa, ob in self.pairs:
            if not self.exact.get(ob):
                continue
            for k in range(len(self.exact.get(oa, ()))):
                la = self.exact.get(oa, ())
                if k >= len(la) or la[k].dead:
                    continue
                a = la[k]
                for m in range(len(self.exact.get(ob, ()))):
                    lb = self.exact.get(ob, ())
                    if m >= len(lb) or not self.coll(a, lb[m]):
                        continue
                    b = lb[m]
                    if a.solid or b.solid:
                        back(a)
                        back(b)
                    self.collide(a, b)
                    self.collide(b, a)
                    if a.solid or b.solid:
                        self.path_step(a)
                        self.path_step(b)
                        for i in (a, b):
                            self.set_x(i, i.x + i.hspeed)
                            self.set_y(i, i.y + i.vspeed)
                        if self.coll(a, b):
                            back(a)
                            back(b)

    def collide(self, a, b):   # подія a з b або найближчим предком b
        for c in self.parents[int(b.object_index)]:
            if self.find_event(int(a.object_index), 4, c):
                return self.event(a, b, 4, c)

    # --- малювання (лише події Draw)
    def draw(self):   # 0x4c0b10
        self.main.sort(key=lambda i: -i.depth)   # 0x4b0534: стабільно, на місці
        for self.view_now in [k for k, v in enumerate(self.views) if v.visible] if self.views_on else [0]:   # кожен вид — усі події Draw
            k = 0
            while k < len(self.main):   # кількість перевіряється щоразу (0x4c08b1)
                i = self.main[k]
                k += 1
                if not i.dead and i.visible:
                    self.event(i, i, 8, 0)
        self.view_now = 0

    # --- кадр (0x540714)
    def step(self):
        self.frame += 1
        self.fps_phase()
        self.transition()

    def fps_phase(self):
        for i in self.main:
            i.xprevious, i.yprevious, i.path_positionprevious = i.x, i.y, i.path_position
        for phase in (lambda: self.each(3, 1), self.alarms, lambda: self.each(3, 0), self.motion_phase, self.collisions,
                      lambda: self.each(3, 2)):
            phase()
            if self.pending is not None:
                return
        self.cleanup()
        self.draw()
        for k in range(len(self.main)):   # 0x540940
            i = self.main[k]
            i.image_index += i.image_speed
            n = self.get_image_number(i)
            if math.floor(i.image_index) >= n:
                i.image_index -= n
                self.event(i, i, 7, 7)

    def motion_phase(self):
        for k in range(len(self.main)):
            self.move(self.main[k])
        self.each(7, 0, self.outside)

    # --- кімнати (0x540048)
    def transition(self):
        if self.pending is not None:   # не більше однієї зміни за кадр (0x540bd7)
            kind, arg = self.pending
            self.pending = None
            if kind == "room":
                self.goto(arg)
            elif kind == "load":
                self.restore(self.files[arg])
            elif kind == "restart":   # 0x540698, 0x5405dc: Room End, Game End, усе з початку; списки й сітки лишаються
                self.cleanup()
                self.general(5)
                self.general(3)
                for d in (self.G, self.GA, self.gv, self.saved_rooms):
                    d.clear()
                self.room, self.started, self.seed = -1, False, 0
                self.paths[1:] = []   # раннер шляхів не звільняє; рушій — так (RAM), номер гра вживає лише як ручку
                self.goto(self.room_order[0])
            elif kind == "end":
                self.ended = True
            else:
                raise NotImplementedError(kind)

    def room_info(self, k):
        if k not in self.room_data:
            with open(os.path.join(EXT, "rooms", self.room_files[k]), encoding="utf-8") as f:
                self.room_data[k] = json.load(f)
        return self.room_data[k]

    def general(self, num):
        for i in list(self.main):
            if not i.dead:
                self.event(i, i, 7, num)

    def goto(self, k):
        carry = []
        if self.room >= 0:
            self.cleanup()
            self.general(5)
            carry = [i for i in self.main if i.persistent and not i.dead]
            if self.persistent:
                self.saved_rooms[self.room] = ([i for i in self.main if not i.persistent and not i.dead], self.inactive, self.views,
                                               self.views_on, True, self.tiles)
        r = self.room_info(k)
        self.room = k
        self.width, self.height, self.speed = r["width"], r["height"], r["speed"]
        old = self.saved_rooms.pop(k, None)
        if old:
            self.main, self.inactive, self.views, self.views_on, self.persistent, self.tiles = old
            self.rebuild()
        else:
            self.persistent = bool(self.room_persist.get(k, r["persistent"]))
            self.views_on = bool(r["views_enabled"])
            self.tiles = [tuple(t[n] for n in ("x", "y", "width", "height", "depth", "id")) for t in r["tiles"]]
            self.views = []
            for v in r["views"]:
                w = View()
                for n in View.__slots__:
                    setattr(w, n, float(v.get(n, v.get({"object": "follow"}.get(n, n), 0)) or 0))
                self.views.append(w)
            self.main, self.inactive = [], []
            self.rebuild()
            for d in r["instances"]:
                self.new_instance(d["object"], float(d["x"]), float(d["y"]), d["id"])
        ids = {i.id for i in carry}
        for i in self.main:
            if i.id in ids:
                i.dead = True
        own = {i.id: i for i in self.main}
        for i in carry:
            self.main.append(i)
            self.enlist(i)
        if not old:
            for d in r["instances"]:   # код створення, потім Create
                i = own[d["id"]]
                if i.dead:
                    continue
                if d["creation_code"].strip():
                    self.guarded(self.compiled(("i", k, d["id"]), d["creation_code"]), i, i, f"creation {d['id']}")
                self.event(i, i, 0, 0)
        if not self.started:
            self.started = True
            self.general(2)
        if not old and r["creation_code"].strip():
            dummy = Inst(0, 0, self.objects[0], 0.0, 0.0)
            self.guarded(self.compiled(("r", k), r["creation_code"]), dummy, dummy, "room code")
        self.general(4)
        if self.pending is None:
            self.draw()

    def compiled(self, key, src):
        if key not in self.code:
            self.code[key] = self.compile(src, str(key))
        return self.code[key]

    def snapshot(self):
        d = {n: getattr(self, n) for n in ("G", "GA", "gv", "room", "width", "height", "speed", "persistent", "main", "inactive",
                                           "views", "views_on", "saved_rooms", "room_persist", "last_id", "tiles")}
        return copy.deepcopy(d)

    def restore(self, snap):
        d = copy.deepcopy(snap)
        for n, v in d.items():
            if n in ("G", "GA"):
                g = getattr(self, n)
                g.clear()
                g.update(v)
            else:
                setattr(self, n, v)
        self.rebuild()

    # --- повний стан рушія для відмотування (бот): усе, крім даних гри й скомпільованого коду
    STATIC = {"res", "objects", "sprites", "fonts", "sounds", "scripts", "script_ids", "room_names", "room_order", "room_files",
              "room_data", "missing", "masks", "log", "globalvars", "ns", "code", "events", "parents", "found", "having", "pairs",
              "own_sprites", "_sf"}

    def freeze(self):
        d = {k: v for k, v in self.__dict__.items() if k not in self.STATIC}
        return pickle.dumps((d, {k: v for k, v in self.sprites.items() if k >= self.own_sprites}), -1)

    def thaw(self, blob):
        d, spr = pickle.loads(blob)
        for n, v in d.items():
            if n in ("G", "GA"):   # на ці словники посилається скомпільований код
                g = getattr(self, n)
                g.clear()
                g.update(v)
            else:
                setattr(self, n, v)
        for k in [k for k in self.sprites if k >= self.own_sprites]:
            del self.sprites[k]
        self.sprites.update(spr)

    def boot(self):
        self.goto(self.room_order[0])

    def random(self):   # 0x4033c0
        self.seed = (self.seed * 0x08088405 + 1) & 0xFFFFFFFF
        return self.seed / 4294967296.0

    def random_int(self, n):   # 0x4033a4
        self.seed = (self.seed * 0x08088405 + 1) & 0xFFFFFFFF
        return (self.seed * n) >> 32


# ---------------------------------------------------------------- вбудовані функції (R — рушій, s, o — self, other)

def pure(name, f):
    def g(R, s, o, *a):
        return f(*a)
    BUILTINS["b_" + name] = g


pure("abs", abs)
pure("floor", lambda v: float(math.floor(v)))
pure("ceil", lambda v: float(math.ceil(v)))
pure("round", lambda v: float(rnd(v)))
pure("frac", lambda v: v - math.trunc(v))
pure("sign", lambda v: 1.0 if v > 0 else -1.0 if v < 0 else 0.0)
pure("sqrt", math.sqrt)
pure("sqr", lambda v: v * v)
pure("sin", math.sin)
pure("ord", lambda s: float(ord(s[0])) if s else 0.0)
pure("chr", lambda v: chr(rnd(v)))
# кут — спершу за модулем 360, як у рушії (D-45): у раннері 80-бітні cos / sin без зведення. Різниця — порядку 1e-15 і видна лише
# там, де результат потрапляє рівно на нічию округлення (відтінок ±1, шар світіння літер)
pure("lengthdir_x", lambda n, d: fudge(math.cos(rad(math.fmod(d, 360))) * n))
pure("lengthdir_y", lambda n, d: fudge(math.sin(rad(math.fmod(d, 360))) * -n))
pure("point_distance", lambda x1, y1, x2, y2: math.sqrt((x2 - x1) * (x2 - x1) + (y2 - y1) * (y2 - y1)))
pure("is_real", lambda v: 0.0 if isinstance(v, str) else 1.0)
pure("string_length", lambda s: float(len(text(s))))
pure("string_upper", lambda s: text(s).upper())
pure("string_lower", lambda s: text(s).lower())
pure("string_copy", lambda s, i, n: text(s)[max(rnd(i), 1) - 1:max(rnd(i), 1) - 1 + max(rnd(n), 0)])
pure("string_replace", lambda s, a, b: s.replace(a, b, 1) if a else s)
pure("string_count", lambda a, s: float(s.count(a)) if a else 0.0)
pure("string_digits", lambda s: "".join(c for c in s if c.isdigit()))
pure("display_mouse_get_x", lambda: 0.0)
pure("display_mouse_get_y", lambda: 0.0)
pure("keyboard_check", lambda k: 0.0)
pure("keyboard_check_direct", lambda k: 0.0)
pure("keyboard_check_pressed", lambda k: 0.0)
pure("mouse_check_button", lambda k: 0.0)
pure("mouse_check_button_pressed", lambda k: 0.0)
pure("window_handle", lambda: 1.0)


@builtin
def b_display_get_width(R, s, o):   # умова прогону, як у рушії: екран = порт виду 0
    return R.views[0].wport if R.views_on else float(R.width)


@builtin
def b_display_get_height(R, s, o):
    return R.views[0].hport if R.views_on else float(R.height)


@builtin
def b_point_direction(R, s, o, x1, y1, x2, y2):   # 0x5535c0
    dx, dy = x2 - x1, y2 - y1
    if dx == 0:
        return 270.0 if dy > 0 else 90.0 if dy < 0 else 0.0
    a = math.atan2(dy, dx) * 180 / PI
    return -a + 0.0 if a <= 0 else 360 - a


@builtin
def b_string(R, s, o, v):   # 0x552d30: ціле — без крапки, інакше 2 знаки
    return v if isinstance(v, str) else str(rnd(v)) if rnd(v) == v else f"{v:.2f}"


@builtin
def b_real(R, s, o, v):
    if not isinstance(v, str):
        return v
    return float(v) if v.strip() else 0.0


@builtin
def b_draw_set_font(R, s, o, f):
    R.font = rnd(f)
    return 0.0


def text(t):
    """аргумент-рядок; число на його місці (незадана змінна у штучному старті) — порожній, як у рушії"""
    if not isinstance(t, str):
        if not Vars.lenient:
            raise GMError("Wrong type of argument")
        return ""
    return t


def text_lines(t):   # 0x54b728: # — новий рядок, \\# — сам знак; кінцевий # рядка не додає
    t = b_string(None, None, None, t) if Vars.lenient else text(t)   # тут рушій число перетворює
    q = t.replace("\\#", "\0").replace("#", "\n").split("\n")
    return [x.replace("\0", "#") for x in (q[:-1] if len(q) > 1 and q[-1] == "" else q)]


@builtin
def b_string_width(R, s, o, t):   # 0x54ba0c: найширший рядок, сума кроків літер; не менше 1
    f = next((f for f in R.fonts if f["index"] == R.font), None)
    if f is None:
        raise GMError("шрифт за замовчуванням")
    return float(max([1] + [sum(f["glyphs"][ord(c)][4] for c in ln if ord(c) < len(f["glyphs"])) for ln in text_lines(t)]))


@builtin
def b_string_height(R, s, o, t):
    f = next((f for f in R.fonts if f["index"] == R.font), None)   # 0x54bad4: рядків · висота першої літери шрифту (0x51d740)
    if f is None:
        raise GMError("шрифт за замовчуванням")
    return float(max(1, len(text_lines(t)) * f["glyphs"][f["range_first"]][3]))


def bits(v, n):
    """дріб → найближче число з n бітами мантиси (x87: вираз — 64, збереження в double — 53)"""
    if v == 0:
        return v
    e = v.numerator.bit_length() - v.denominator.bit_length()
    e -= v < Fraction(2) ** e
    u = Fraction(2) ** (e - n + 1)
    return round(v / u) * u


@functools.lru_cache(None)
def hsv(h, sa, v):   # 0x49be98: кожна операція — у 80 бітах, змінні — double
    def x(q):
        return bits(q, 64)

    def d(q):
        return bits(q, 53)
    h, sa, v = d(x(Fraction(h * 360, 255))), d(x(Fraction(sa, 255))), d(x(Fraction(v, 255)))
    if h == 360:
        h = Fraction(0)
    if sa == 0:
        r = g = b = v
    else:
        h = d(x(h / 60))
        k = math.trunc(h)
        f = d(x(h - k))
        p = d(x(x(1 - sa) * v))
        q = d(x(x(1 - x(sa * f)) * v))
        t = d(x(x(1 - x(x(1 - f) * sa)) * v))
        r, g, b = ((v, t, p), (q, v, p), (p, v, t), (p, q, v), (t, p, v), (v, p, q))[k]
    return float(sum(math.trunc(x(c * 255)) << n for n, c in ((0, r), (8, g), (16, b))))


@builtin
def b_make_color_hsv(R, s, o, h, sa, v):   # 0x554cdc: Round, за модулем 256
    return hsv(rnd(h) % 256, rnd(sa) % 256, rnd(v) % 256)


@builtin
def b_merge_color(R, s, o, c1, c2, a):   # 0x49c148
    c1, c2 = rnd(c1), rnd(c2)
    return float(sum((rnd((c1 >> k & 255) * (1 - a) + (c2 >> k & 255) * a) & 255) << k for k in (0, 8, 16)))


@builtin
def b_random(R, s, o, v):
    return R.random() * v


@builtin
def b_choose(R, s, o, *a):   # 0x552ba4
    return a[R.random_int(len(a))]


# --- інстанси
@builtin
def b_instance_create(R, s, o, x, y, ob):
    return R.create(rnd(ob), x + 0.0, y + 0.0).id


@builtin
def b_instance_destroy(R, s, o):
    R.event(s, s, 1, 0)
    s.dead = True
    return 0.0


@builtin
def b_instance_exists(R, s, o, ob):
    return 1.0 if R.family(ob, s, o) else 0.0


@builtin
def b_instance_number(R, s, o, ob):
    return float(len(R.family(ob, s, o)))


@builtin
def b_instance_find(R, s, o, ob, n):
    f = R.family(ob, s, o)
    return f[rnd(n)].id if 0 <= rnd(n) < len(f) else -4.0


@builtin
def b_instance_nearest(R, s, o, x, y, ob):   # 0x4d7754
    best, d = None, 1e10
    for i in R.family(ob, s, o):
        q = (i.x - x) * (i.x - x) + (i.y - y) * (i.y - y)
        if q < d:
            best, d = i, q
    return best.id if best else -4.0


@builtin
def b_instance_deactivate_all(R, s, o, notme):   # 0x4b061c
    out = [i for i in R.main if not (notme >= 0.5 and i is s)]
    R.main = [i for i in R.main if notme >= 0.5 and i is s]
    R.inactive += out
    R.rebuild()
    return 0.0


@builtin
def b_instance_deactivate_object(R, s, o, ob):
    out = R.family(ob, s, o)
    R.main = [i for i in R.main if i not in out]
    R.inactive += out
    R.rebuild()
    return 0.0


@builtin
def b_instance_activate_all(R, s, o):
    R.main += R.inactive
    R.inactive = []
    R.rebuild()
    return 0.0


@builtin
def b_event_perform(R, s, o, t, n):
    R.event(s, o, rnd(t), rnd(n))
    return 0.0


@builtin
def b_event_inherited(R, s, o):
    ob, t, n = R.current   # 0x568f60: подія предка того об'єкта, чию подію виконано
    if R.objects[ob]["parent"] in R.objects:
        R.event(s, o, t, n, R.objects[ob]["parent"])
    return 0.0


@builtin
def b_object_get_parent(R, s, o, ob):
    q = R.objects.get(rnd(ob))
    return float(q["parent"]) if q else -1.0


@builtin
def b_variable_local_exists(R, s, o, n):
    return 1.0 if n in s.u else 0.0


@builtin
def b_variable_global_exists(R, s, o, n):
    return 1.0 if n in R.G else 0.0


# --- рух і колізії
@builtin
def b_place_meeting(R, s, o, x, y, ob):   # 0x4d7b00
    f = R.family(ob, s, o)
    return R.at(s, x, y, lambda: 1.0 if any(R.coll(i, s) for i in f) else 0.0)


@builtin
def b_place_free(R, s, o, x, y):
    return 1.0 if R.free(s, x, y) else 0.0


@builtin
def b_move_contact_solid(R, s, o, d, n):
    R.slide(s, d, n, R.free, False)
    return 0.0


@builtin
def b_move_contact_all(R, s, o, d, n):
    R.slide(s, d, n, R.empty, False)
    return 0.0


@builtin
def b_move_outside_solid(R, s, o, d, n):
    R.slide(s, d, n, R.free, True)
    return 0.0


@builtin
def b_move_bounce_all(R, s, o, adv):
    R.bounce(s, R.empty)
    return 0.0


@builtin
def b_move_bounce_solid(R, s, o, adv):
    R.bounce(s, R.free)
    return 0.0


@builtin
def b_motion_add(R, s, o, d, sp):
    R.motion(s, d, sp)
    return 0.0


@builtin
def b_collision_line(R, s, o, x1, y1, x2, y2, ob, prec, notme):   # 0x4d72d8
    for i in R.family(ob, s, o):
        if not (notme >= 0.5 and i is s) and R.on_line(i, x1, y1, x2, y2):
            return i.id
    return -4.0


# --- шляхи й сітка
@builtin
def b_path_add(R, s, o):
    R.paths.append(Path())
    return float(len(R.paths) - 1)


@builtin
def b_path_exists(R, s, o, p):
    return 1.0 if 0 <= rnd(p) < len(R.paths) and R.paths[rnd(p)] else 0.0


@builtin
def b_path_get_length(R, s, o, p):
    return R.paths[rnd(p)].length if b_path_exists(R, s, o, p) else -1.0


@builtin
def b_path_set_closed(R, s, o, p, v):
    if b_path_exists(R, s, o, p):
        R.paths[rnd(p)].closed = v >= 0.5
        R.paths[rnd(p)].rebuild()
    return 0.0


@builtin
def b_path_set_kind(R, s, o, p, v):   # діє лише на порожній шлях: mp_grid_path скидає kind (розділ 4)
    return 0.0


@builtin
def b_path_set_precision(R, s, o, p, v):
    return 0.0


@builtin
def b_path_end(R, s, o):
    s.path_index = -1.0
    return 0.0


@builtin
def b_path_start(R, s, o, p, speed, endaction, absolute):   # 0x4ad8ec
    k = rnd(p)
    s.path_index = float(k)
    if k < 0:
        return 0.0
    q = R.paths[k] if k < len(R.paths) else None
    if q is None or not q.length > 0:
        s.path_index = -1.0
        return 0.0
    s.path_speed = speed
    s.path_position = s.path_positionprevious = 1.0 if speed < 0 else 0.0
    s.path_scale, s.path_orientation, s.path_endaction = 1.0, 0.0, float(rnd(endaction))
    if absolute >= 0.5:
        x, y, _ = q.at(s.path_position)
        R.set_x(s, x)
        R.set_y(s, y)
    s.path_x, s.path_y = s.x, s.y
    return 0.0


class Grid:
    def __init__(self, *a):
        self.left, self.top, self.hc, self.vc, self.cw, self.ch = (rnd(v) for v in a)
        self.c = [0] * (self.hc * self.vc)


def tdiv(a, b):
    return int(a / b)


@builtin
def b_mp_grid_create(R, s, o, left, top, hc, vc, cw, ch):
    R.grids.append(Grid(left, top, hc, vc, cw, ch))
    return float(len(R.grids) - 1)


@builtin
def b_mp_grid_add_instances(R, s, o, g, ob, prec):   # розділ 3
    if not 0 <= rnd(g) < len(R.grids):
        return 0.0
    g = R.grids[rnd(g)]
    for i in R.family(ob, s, o):
        L, T, Rt, B = R.bbox(i)
        for x in range(max(tdiv(L - g.left, g.cw), 0), min(tdiv(Rt - g.left, g.cw), g.hc - 1) + 1):
            for y in range(max(tdiv(T - g.top, g.ch), 0), min(tdiv(B - g.top, g.ch), g.vc - 1) + 1):
                k = x * g.vc + y
                if prec < 0.5 or (g.c[k] >= 0 and R.in_rect(i, x * g.cw + g.left, y * g.ch + g.top, (x + 1) * g.cw + g.left - 1,
                                                            (y + 1) * g.ch + g.top - 1)):
                    g.c[k] = -1
    return 0.0


@builtin
def b_mp_grid_path(R, s, o, g, p, xs, ys, xg, yg, diag):   # розділ 4
    if not b_path_exists(R, s, o, p):
        raise GMError("mp_grid_path: немає шляху")
    if not 0 <= rnd(g) < len(R.grids):
        return 0.0
    g, p, diag = R.grids[rnd(g)], R.paths[rnd(p)], diag >= 0.5
    xs, ys, xg, yg = rnd(xs), rnd(ys), rnd(xg), rnd(yg)

    def cell(x, y):
        if not (g.left <= x < g.left + g.hc * g.cw and g.top <= y < g.top + g.vc * g.ch):
            return None
        c = tdiv(x - g.left, g.cw), tdiv(y - g.top, g.ch)
        return c if g.c[c[0] * g.vc + c[1]] >= 0 else None
    a, b = cell(xs, ys), cell(xg, yg)
    if a is None or b is None:
        return 0.0
    d = {a: 1}

    def free(x, y):
        return 0 <= x < g.hc and 0 <= y < g.vc and g.c[x * g.vc + y] == 0 and (x, y) not in d
    q, k, found = [a], 0, False
    while k < len(q):
        x, y = q[k]
        k += 1
        if (x, y) == b:
            found = True
            break
        f = {(i, j): free(x + i, y + j) for i in (-1, 0, 1) for j in (-1, 0, 1) if i or j}
        for i, j in ((-1, 0), (1, 0), (0, -1), (0, 1), (-1, 1), (-1, -1), (1, 1), (1, -1)):
            if f[i, j] and (not (i and j) or (diag and f[0, j] and f[i, 0])):
                d[x + i, y + j] = d[x, y] + 1
                q.append((x + i, y + j))
    if not found:
        return 0.0
    pts, (x, y) = [(float(xg), float(yg), 100.0)], b
    near = ((-1, 0), (1, 0), (0, -1), (0, 1)) + (((-1, 1), (1, 1), (-1, -1), (1, -1)) if diag else ())
    while (x, y) != a:
        for i, j in near:
            if d.get((x + i, y + j)) == d[x, y] - 1:
                x, y = x + i, y + j
                break
        if (x, y) != a:
            pts.append((float(x * g.cw + g.left + g.cw // 2), float(y * g.ch + g.top + g.ch // 2), 100.0))
    pts.append((float(xs), float(ys), 100.0))
    p.pts, p.closed = pts[::-1], False
    p.rebuild()
    return 1.0


# --- списки
@builtin
def b_ds_list_create(R, s, o):
    R.lists.append([])
    return float(len(R.lists) - 1)


def lst(R, k):
    k = rnd(k)
    if not 0 <= k < len(R.lists) or R.lists[k] is None:
        raise GMError("Data structure does not exist.")
    return R.lists[k]


@builtin
def b_ds_list_destroy(R, s, o, k):
    lst(R, k)
    R.lists[rnd(k)] = None
    return 0.0


@builtin
def b_ds_list_clear(R, s, o, k):
    lst(R, k).clear()
    return 0.0


@builtin
def b_ds_list_add(R, s, o, k, v):
    lst(R, k).append(v)
    return 0.0


@builtin
def b_ds_list_size(R, s, o, k):
    return float(len(lst(R, k)))


@builtin
def b_ds_list_delete(R, s, o, k, n):
    if 0 <= rnd(n) < len(lst(R, k)):
        del lst(R, k)[rnd(n)]
    return 0.0


@builtin
def b_ds_list_find_value(R, s, o, k, n):
    q = lst(R, k)
    return q[rnd(n)] if 0 <= rnd(n) < len(q) else 0.0


@builtin
def b_ds_list_sort(R, s, o, k, asc):
    lst(R, k).sort(key=lambda v: (isinstance(v, str), v))
    return 0.0


@builtin
def b_ds_list_shuffle(R, s, o, k):   # 0x57663c
    q = lst(R, k)
    for _ in range(8 * len(q)):
        a = R.random_int(len(q))
        b = R.random_int(len(q))
        q[a], q[b] = q[b], q[a]
    return 0.0


# --- кімнати, збереження
@builtin
def b_room_goto(R, s, o, k):
    R.pending = ("room", rnd(k))
    return 0.0


@builtin
def b_room_goto_next(R, s, o):
    R.pending = ("room", R.room_order[R.room_order.index(R.room) + 1])
    return 0.0


@builtin
def b_room_restart(R, s, o):
    R.pending = ("room", R.room)
    return 0.0


@builtin
def b_game_restart(R, s, o):
    R.pending = ("restart", 0)
    return 0.0


@builtin
def b_game_end(R, s, o):
    R.pending = ("end", 0)
    return 0.0


@builtin
def b_room_next(R, s, o, k):
    n = R.room_order.index(rnd(k)) + 1 if rnd(k) in R.room_order else len(R.room_order)
    return float(R.room_order[n]) if n < len(R.room_order) else -1.0


@builtin
def b_room_previous(R, s, o, k):
    n = R.room_order.index(rnd(k)) - 1 if rnd(k) in R.room_order else -1
    return float(R.room_order[n]) if n >= 0 else -1.0


@builtin
def b_room_exists(R, s, o, k):
    return 1.0 if 0 <= rnd(k) < len(R.room_names) and R.room_names[rnd(k)] else 0.0


@builtin
def b_room_get_name(R, s, o, k):
    return R.room_names[rnd(k)]


@builtin
def b_tile_layer_find(R, s, o, depth, x, y):   # 0x4b0d60: перший у списку
    return next((float(t[5]) for t in R.tiles if t[4] == depth and t[0] <= x < t[0] + t[2] and t[1] <= y < t[1] + t[3]), -1.0)


@builtin
def b_tile_exists(R, s, o, k):
    return 1.0 if any(t[5] == rnd(k) for t in R.tiles) else 0.0


@builtin
def b_tile_delete(R, s, o, k):
    R.tiles = [t for t in R.tiles if t[5] != rnd(k)]
    return 0.0


@builtin
def b_room_set_persistent(R, s, o, k, v):
    R.room_persist[rnd(k)] = v >= 0.5
    return 0.0


@builtin
def b_room_set_view(R, s, o, *a):
    return 0.0


@builtin
def b_game_save(R, s, o, f):
    R.files[key(f)] = R.snapshot()
    return 0.0


@builtin
def b_game_load(R, s, o, f):
    if key(f) in R.files:
        R.pending = ("load", key(f))
    return 0.0


# --- файли
def key(path):
    return path.replace("/", "\\").split("\\")[-1].lower()


@builtin
def b_file_exists(R, s, o, f):
    return 1.0 if key(f) in R.files else 0.0


@builtin
def b_file_delete(R, s, o, f):
    R.files.pop(key(f), None)
    return 0.0


def opened(R, f, mode):
    h = next(k for k in range(1, 99) if k not in R.handles)
    R.handles[h] = [key(f), 0, mode]
    return float(h)


@builtin
def b_file_text_open_write(R, s, o, f):
    R.files[key(f)] = ""
    return opened(R, f, "w")


@builtin
def b_file_text_open_read(R, s, o, f):
    if key(f) not in R.files:
        raise GMError("file does not exist")
    return opened(R, f, "r")


@builtin
def b_file_text_close(R, s, o, h):
    R.handles.pop(rnd(h), None)
    return 0.0


@builtin
def b_file_text_write_string(R, s, o, h, t):
    R.files[R.handles[rnd(h)][0]] += t
    return 0.0


@builtin
def b_file_text_writeln(R, s, o, h):
    R.files[R.handles[rnd(h)][0]] += "\r\n"
    return 0.0


@builtin
def b_file_text_eof(R, s, o, h):
    q = R.handles[rnd(h)]
    return 1.0 if q[1] >= len(R.files[q[0]]) else 0.0


@builtin
def b_file_text_readln(R, s, o, h):
    q = R.handles[rnd(h)]
    n = R.files[q[0]].find("\n", q[1])
    q[1] = len(R.files[q[0]]) if n < 0 else n + 1
    return 0.0


@builtin
def b_file_text_read_string(R, s, o, h):
    q = R.handles[rnd(h)]
    t = R.files[q[0]]
    e = q[1]
    while e < len(t) and t[e] not in "\r\n":
        e += 1
    r, q[1] = t[q[1]:e], e
    return r


@builtin
def b_file_text_read_real(R, s, o, h):
    import re
    q = R.handles[rnd(h)]
    m = re.compile(r"\s*([-+]?\d*\.?\d*)").match(R.files[q[0]], q[1])
    q[1] = m.end()
    return float(m.group(1) or 0)


# --- звук: sound_isplaying чути через 7 кадрів після запуску рівно на довжину файлу (розділ 12)
@builtin
def b_sound_play(R, s, o, k):
    R.playing.setdefault(rnd(k), []).append((R.frame + 7, R.frame + 7 + R.sound_frames(rnd(k))))
    return 0.0


@builtin
def b_sound_stop(R, s, o, k):
    R.playing[rnd(k)] = [(a, min(b, R.frame + 7)) for a, b in R.playing.get(rnd(k), ())]
    return 0.0


@builtin
def b_sound_isplaying(R, s, o, k):
    return 1.0 if any(a <= R.frame < b for a, b in R.playing.get(rnd(k), ())) else 0.0


def sound_frames(R, k):
    import wave
    n = R.res_name("sounds", k)
    p = os.path.join(EXT, "sounds", n + ".wav")
    with wave.open(p) as w:
        return math.ceil(w.getnframes() * 60 / w.getframerate())


Engine.sound_frames = lambda self, k: self._sf.setdefault(k, sound_frames(self, k)) if hasattr(self, "_sf") else \
    (setattr(self, "_sf", {}), self.sound_frames(k))[1]
Engine.res_name = lambda self, kind, k: next(n for n, v in self.res.items() if v == (kind, k))


@builtin
def b_sound_exists(R, s, o, k):
    return 1.0


@builtin
def b_sound_get_name(R, s, o, k):
    return R.res_name("sounds", rnd(k))


@builtin
def b_sound_replace(R, s, o, *a):
    return 0.0


# --- спрайти, поверхні, тайли
@builtin
def b_sprite_exists(R, s, o, k):
    return 1.0 if rnd(k) in R.sprites else 0.0


@builtin
def b_sprite_get_number(R, s, o, k):
    return float(len(R.sprites[rnd(k)]["frames"]))


@builtin
def b_sprite_get_width(R, s, o, k):
    return float(R.sprites[rnd(k)]["width"])


@builtin
def b_sprite_get_height(R, s, o, k):
    return float(R.sprites[rnd(k)]["height"])


@builtin
def b_sprite_get_name(R, s, o, k):
    return R.sprites[rnd(k)]["name"]


def add_sprite(R, w, h):
    k = R.nsprites   # новий слот у кінці (0x4a8988)
    R.nsprites += 1
    R.sprites[k] = {"width": rnd(w), "height": rnd(h), "bbox_left": 0, "bbox_right": rnd(w) - 1, "bbox_top": 0,
                    "bbox_bottom": rnd(h) - 1, "precise": 0, "xorig": 0, "yorig": 0, "frames": [{}], "name": "", "index": k}
    return float(k)


@builtin
def b_sprite_create_from_surface(R, s, o, sf, x, y, w, h, *a):
    return add_sprite(R, w, h)


@builtin
def b_sprite_add(R, s, o, *a):
    return add_sprite(R, 1, 1)


@builtin
def b_sprite_delete(R, s, o, k):
    if rnd(k) >= R.own_sprites or not Vars.lenient:   # незадана global.sprite = 0: ресурс у рушії не видаляється
        R.sprites.pop(rnd(k), None)
    return 0.0


@builtin
def b_screen_redraw(R, s, o):   # 0x554a10 → 0x4c0b10: уся кімната, тобто й події Draw
    R.draw()
    return 0.0


@builtin
def b_surface_create(R, s, o, w, h):
    k = next(k for k in range(len(R.surfaces) + 1) if k not in R.surfaces)   # перше вільне місце (0x4a28e4)
    R.surfaces[k] = (rnd(w), rnd(h))
    return float(k)


@builtin
def b_surface_exists(R, s, o, k):
    return 1.0 if rnd(k) in R.surfaces else 0.0


@builtin
def b_surface_free(R, s, o, k):
    R.surfaces.pop(rnd(k), None)
    return 0.0


@builtin
def b_surface_get_width(R, s, o, k):
    return float(R.surfaces.get(rnd(k), (0, 0))[0])


@builtin
def b_surface_get_height(R, s, o, k):
    return float(R.surfaces.get(rnd(k), (0, 0))[1])


# --- DLL
@builtin
def b_external_define(R, s, o, dll, name, *a):
    d = (key(dll).split(".")[0], name, rnd(a[1]) == 1)
    if d not in R.dll:
        R.dll.append(d)
    return float(R.dll.index(d) + 1)


PAD = {"leftThumbX": "lx", "leftThumbY": "ly", "rightThumbX": "rx", "rightThumbY": "ry", "leftTrigger": "lt", "rightTrigger": "rt",
       "getButtonState": "buttons"}


@builtin
def b_external_call(R, s, o, h, *a):
    dll, name, text = R.dll[rnd(h) - 1]
    if dll == "gmxinput":
        if name == "checkButton":
            return 1.0 if R.pad["buttons"] & rnd(a[1]) else 0.0
        if name in PAD:
            return float(R.pad[PAD[name]])
        return 1.0
    if dll == "bgm":
        return bgm(R, name, a)
    return "" if text else 1.0


def bgm(R, name, a):   # розділ 12: кожен Load — новий потік
    if name.startswith("bgm_Load"):
        k = next(k for k in range(1, 64) if k not in R.songs)
        R.songs[k] = [a[0], False]
        return float(k)
    k = None
    if a:
        k = next((q for q, v in R.songs.items() if v[0] == a[0]), 0) if isinstance(a[0], str) else rnd(a[0])
    if name.startswith("bgm_Play"):
        if k in R.songs:
            R.songs[k][1] = True
        return 1.0 if k in R.songs else 0.0
    if name.startswith("bgm_IsPlaying"):
        return 1.0 if k in R.songs and R.songs[k][1] else 0.0
    if name.startswith("bgm_IsLoaded"):
        return 1.0 if k in R.songs else 0.0
    if name.startswith("bgm_VolIsFading"):
        return 0.0
    if name.startswith(("bgm_Stop", "bgm_Pause")) and k in R.songs:
        R.songs[k][1] = False
    if name.startswith("bgm_Unpause") and k in R.songs:
        R.songs[k][1] = True
    if name.startswith("bgm_Unload"):
        R.songs.pop(k, None)
    return "" if name == "bgm_Error" else 1.0


def main():
    n = int(sys.argv[1])
    e = Engine()
    e.files.update({"steamoff": "", "xbox": ""})
    e.boot()
    rows = []
    if len(sys.argv) > 2 and not sys.argv[2].startswith("--"):
        with open(sys.argv[2], encoding="utf-8") as f:
            rows = [[int(v) for v in ln.split()] for ln in f]
    jumps = {int(a.split(":")[0]): a.split(":")[1] for a in sys.argv if ":" in a}
    room = None
    for k in range(n):
        if k < len(rows):
            e.pad = dict(zip(("buttons", "lx", "ly", "rx", "ry", "lt", "rt"), rows[k]))
        if k in jumps:
            e.pending = ("room", e.res[jumps[k]][1])
            e.transition()
        if e.room != room:
            room = e.room
            print(f"кадр {k}: {e.room_names[room]}, інстансів {len(e.main)}")
        e.step()
    print("помилок", len(e.errors), *e.errors[:20], sep="\n  ")
    print("немає функцій:", sorted(e.missing))


if __name__ == "__main__":
    main()
