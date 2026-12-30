"""Виведення типів для транспілятора: де значення GML напевно число (не рядок).

Гратка двох значень: NUM (0) — число завжди; ANY (1) — може бути рядком. Аналіз усієї програми, без урахування
порядку виконання: змінна — NUM, якщо кожен вираз, який їй присвоює будь-який код гри, — NUM. Початкове значення
всіх змінних — NUM; ітерації лише піднімають до ANY, доки щось змінюється (найменша нерухома точка).

Чому «не присвоєно» — теж число: gm_iget / gm_gget для такої змінної повідомляють помилку й повертають 0.
Змінна з масивом (a[i] і a) має один тип. Імена, які є і в інстансів, і в глобальних, з'єднуються: obj.name з
obj = global пише в глобальну (runtime.c: global_id_for_inst_var).

Рантайм сам пише лише числа (gm_gset для hm_updated; решта — вбудовані змінні), крім налагоджувального --gset.
"""

import re

from gmlc.check_all import walk
from gmlc.gm7_builtins import CONSTANTS, GLOBAL_VARS, INSTANCE_VARS

NUM, ANY = 0, 1

ARG_RE = re.compile(r"^argument(\d{1,2})$")

# Вбудовані функції, що можуть повернути рядок. Решта повертає лише число — це звіряє з кодом рантайму
# tools/gmlc/tests/test_typeinfer.py (кожна функція поза списком повертає gm_num / GM_UNDEF).
STRING_BUILTINS = {
    "chr", "string", "string_copy", "string_digits", "string_lower", "string_replace", "string_upper",
    "room_get_name", "sprite_get_name", "sound_get_name", "file_text_read_string", "external_call",
    "external_define", "hm_anchor_text", "hm_fit_text", "hm_level_song", "hm_line", "hm_two", "hm_pick", "hm_wrap_to", "hm_lang_name",
}
# Повертає один зі своїх аргументів: тип — з'єднання їхніх типів
JOIN_BUILTINS = {"choose", "hm_rows"}
# Повертає елемент списку: тип — з'єднання всього, що гра додає в списки
LIST_GET = {"ds_list_find_value"}
LIST_PUT = {"ds_list_add"}
# Вбудовані глобальні, які бувають рядком
STRING_GLOBALS = {"room_caption", "caption_score", "caption_lives", "caption_health", "keyboard_lastchar",
                  "keyboard_string", "error_last", "working_directory", "program_directory", "temp_directory",
                  "transition_kind", "argument"}

NUM_OPS = {"-", "/", "div", "mod", "<", "<=", "==", "!=", ">=", ">", "&&", "||", "^^", "&", "|", "^", "<<", ">>"}


class Types:
    """Результат аналізу; ключі — імена змінних GML."""

    def __init__(self, scripts, resources, globalvars):
        self.scripts, self.res, self.globalvars = scripts, resources, globalvars
        self.inst, self.glob = {}, {}
        self.args = {}      # (скрипт, номер) → тип
        self.ret = {}       # скрипт → тип
        self.local = {}     # (одиниця, ім'я) → тип
        self.list_item = NUM
        self.dirty = False

    def raise_to(self, table, key, t):
        if t == ANY and table.get(key, NUM) != ANY:
            table[key] = ANY
            self.dirty = True

    # --- класифікація — та сама, що FnEmitter.classify
    def kind(self, name, unit):
        if name in unit.locals:
            return "local"
        m = ARG_RE.match(name)
        if m and int(m.group(1)) < 16:
            return "arg"
        if name in self.res:
            return "resource"
        if name in CONSTANTS:
            return "const"
        if name in INSTANCE_VARS:
            return "inst"
        if name in GLOBAL_VARS or name in self.globalvars:
            return "glob"
        return "inst"

    def var(self, name, unit):
        if name == "argument":
            return ANY
        k = self.kind(name, unit)
        if k == "local":
            return self.local.get((unit.key, name), NUM)
        if k == "arg":
            return self.arg(unit, int(ARG_RE.match(name).group(1)))
        if k in ("resource", "const"):
            return NUM
        if k == "inst":
            return self.inst_type(name)
        return self.glob_type(name)

    def arg(self, unit, n):
        """argumentN у скрипті — з'єднання з усіх викликів; поза скриптом argc = 0 або невідомо — ANY."""
        return self.args.get((unit.script, n), NUM) if unit.script else ANY

    def inst_type(self, name):
        return NUM if name in INSTANCE_VARS else self.inst.get(name, NUM)

    def glob_type(self, name):
        if name in GLOBAL_VARS:
            return ANY if name in STRING_GLOBALS else NUM
        return self.glob.get(name, NUM)

    def is_global_obj(self, n):
        return n.kind == "var" and n.name == "global"

    def expr(self, n, unit):
        k = n.kind
        if k == "num":
            return NUM
        if k == "str":
            return ANY
        if k == "var":
            return self.var(n.name, unit)
        if k == "binary":
            if n.op in NUM_OPS:
                return NUM
            a, b = self.expr(n.left, unit), self.expr(n.right, unit)
            if n.op == "+":      # рядок лише з двох рядків; інакше число або помилка типу (0)
                return a & b
            if n.op == "*":      # число * рядок — повтор рядка
                return b
            return ANY
        if k == "unary":
            return NUM           # gm_neg / gm_not / gm_bnot рядка — помилка типу (0)
        if k == "call":
            return self.call(n, unit)
        if k == "field":
            return self.glob_type(n.name) if self.is_global_obj(n.obj) else self.inst_type(n.name)
        if k == "index":
            b = n.base
            if b.kind == "var":
                return self.var(b.name, unit)
            if b.kind == "field":
                return self.expr(b, unit)
        return ANY

    def call(self, n, unit):
        if n.name in self.scripts:
            return self.ret.get(n.name, NUM)
        if n.name in STRING_BUILTINS:
            return ANY
        if n.name in JOIN_BUILTINS:
            return max([self.expr(a, unit) for a in n.args], default=NUM)
        if n.name in LIST_GET:
            return self.list_item
        return NUM

    # --- збирання присвоєнь
    def visit(self, unit):
        for x in walk(unit.ast):
            if x.kind == "assign":
                self.assign(x, unit)
            elif x.kind == "call":
                self.call_site(x, unit)
            elif x.kind == "return" and unit.script:
                self.raise_to(self.ret, unit.script, self.expr(x.value, unit))

    def assign(self, x, unit):
        t = self.expr(x.value, unit)
        base = x.target.base if x.target.kind == "index" else x.target
        if x.op in ("+=", "*="):
            cur = self.expr(base, unit)
            t = (cur & t) if x.op == "+=" else t
        elif x.op != "=":
            t = NUM
        if base.kind == "field":
            if self.is_global_obj(base.obj):
                self.raise_to(self.glob, base.name, t)
            else:
                self.raise_to(self.inst, base.name, t)
            return
        name = base.name
        if name == "argument":
            for i in range(16):
                self.raise_to(self.args, (unit.script, i), t)
            return
        k = self.kind(name, unit)
        if k == "local":
            self.raise_to(self.local, (unit.key, name), t)
        elif k == "arg":
            self.raise_to(self.args, (unit.script, int(ARG_RE.match(name).group(1))), t)
        elif k == "glob":
            self.raise_to(self.glob, name, t)
            if name in self.globalvars:   # до виконання globalvar — змінна інстанса
                self.raise_to(self.inst, name, t)
        elif k == "inst":
            self.raise_to(self.inst, name, t)

    def call_site(self, x, unit):
        if x.name in self.scripts:
            for i, a in enumerate(x.args):
                self.raise_to(self.args, (x.name, i), self.expr(a, unit))
        elif x.name in LIST_PUT:
            for a in x.args[1:]:
                if self.expr(a, unit) == ANY and self.list_item != ANY:
                    self.list_item, self.dirty = ANY, True
        elif x.name == "script_execute":
            raise ValueError(f"{unit.key}: script_execute — аргументи скриптів невідомі, аналіз типів їх не враховує")

    def join_shared_names(self):
        for name in set(self.inst) | set(self.glob):
            if max(self.inst.get(name, NUM), self.glob.get(name, NUM)) == ANY:
                self.raise_to(self.inst, name, ANY)
                self.raise_to(self.glob, name, ANY)


class Unit:
    """Фрагмент коду однієї функції C (скрипт, дія події, код створення). locals — імена var-змінних, які транспілятор
    уже бачив у цій функції (дії події йдуть одна за одною, і var з пізнішої дії попередню не стосується)."""

    def __init__(self, key, ast, script, local_names):
        self.key, self.ast, self.script, self.locals = key, ast, script, local_names


def infer(units, scripts, resources, globalvars):
    t = Types(set(scripts), resources, globalvars)
    while True:
        t.dirty = False
        for u in units:
            t.visit(u)
        t.join_shared_names()
        if not t.dirty:
            return t
