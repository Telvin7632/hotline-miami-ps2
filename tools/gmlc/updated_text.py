"""Тексти режиму Updated (D-73): підказки зі значками кнопок PlayStation замість назв кнопок Xbox у тексті.

Рядки — з копії користувача під час збірки: рядки GML (build/extracted) і англійська локалізація ПК-порту
(build/extracted/wad_strings_en.json, extract_all --wad). У git — лише правила зіставлення й таблиця
«плейсхолдер порту → гліф PS» (нижче). Результат — {літерал GML: рядок із гліфами} для таблиці
альтернативних рядків, які рантайм видає в розкладці PS.

Правила (усе перевіряється; невідповідність — помилка генерації, а не мовчазний пропуск):
  1. Пари «геймпад / клавіатура» в GML: `if global.xbox=1 V="X" else V="Y"` (і `if global.xbox=0 V=… else V="X"`).
     Рядок порту для X — єдиний рядок локалізації з плейсхолдером / гліфом, що збігається з X після заміни
     позначень кнопок ([…], %…%, гліфи) на один маркер.
  2. Туторіал (scrGetMessage, `room=rmTutorial`, гілка `global.xbox=1`): рядки порту для геймпада йдуть у
     тому ж порядку; блок знаходиться за першим рядком і вирівнюється позиційно. Перевірки: ≥ 90 % рядків
     збігаються дослівно або відрізняються лише плейсхолдером / гліфом, а одразу після блоку стоїть перший рядок
     клавіатурної гілки GML. Решту рядків порт переформулював (напр. про стіки) — береться формулювання порту.
"""

import json
import os
import re

# Значки PS: гліфи шрифтів порту (коди 1–31). Відповідність дій — зі скріншотів PS-версії від автора
# (2026-11-09): «R1 TO PUNCH / SHOOT», «× BUTTON TO FINISH», «L1 TO GRAB», «L2 TO LOOK», «R3/R2 TO LOCK ON».
GLYPH_CROSS, GLYPH_L1, GLYPH_L2, GLYPH_R1, GLYPH_R2, GLYPH_R3 = 2, 14, 15, 26, 27, 28
GLYPH_CIRCLE, GLYPH_LSTICK, GLYPH_START = 1, 16, 23   # екран CONTROLS (updated_menu.py); правий стік — той самий гліф, що й R3
PS_EXPANSION = {
    "%ATTACK_CONTROL%": chr(GLYPH_R1),
    "%THROW_CONTROL%": chr(GLYPH_L1),
    "%AIM_CONTROL%": chr(GLYPH_L2),
    "%LOCK_CONTROL%": chr(GLYPH_R3) + "/" + chr(GLYPH_R2),
    chr(8): chr(GLYPH_CROSS),            # гліф A (Xbox) у рядках порту → ×
}
GLYPHS_USED = (GLYPH_CROSS, GLYPH_L1, GLYPH_L2, GLYPH_R1, GLYPH_R2, GLYPH_R3)

_TOKEN = re.compile(r"\[[^\]]*\]|%[A-Z_]+%|[\x01-\x08\x0b\x0c\x0e-\x1f\x7f-\x9f]")


class UpdatedTextError(RuntimeError):
    pass


def _gamepad_form(s: str) -> bool:
    return bool(re.search(r"%[A-Z_]+%|[\x01-\x08\x0b\x0c\x0e-\x1f\x7f-\x9f]", s))


def _norm(s: str) -> str:
    return _TOKEN.sub("§", s).upper().strip()


def expand_ps(s: str) -> str:
    for k, v in PS_EXPANSION.items():
        s = s.replace(k, v)
    left = re.findall(r"%[A-Z_]+%|[\x01\x03-\x07\x0b\x0c\x10-\x19\x1d-\x1f\x7f-\x9f]", s)
    if left:
        raise UpdatedTextError(f"тексти Updated: невідомі позначення кнопок {left!r} у рядку порту")
    return s


def _pairs(sources: dict) -> list:
    """(рядок для геймпада в GML) із пар xbox / клавіатура."""
    out = []
    for src in sources.values():
        for m in re.finditer(r'if global\.xbox=1 (\w+)="([^"]*)" else \1="([^"]*)"', src):
            out.append(m.group(2))
        for m in re.finditer(r'if global\.xbox=0 (\w+)=[^\n]*? else \1="([^"]*)"', src):
            out.append(m.group(2))
    return out


def _block(src: str, start: int) -> str:
    """Тіло блоку {…}, що починається з першої '{' після start (лапки GML враховуються)."""
    i = src.index("{", start)
    depth, q = 0, None
    for j in range(i, len(src)):
        c = src[j]
        if q:
            if c == q:
                q = None
        elif c in "\"'":
            q = c
        elif c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return src[i + 1:j]
    raise UpdatedTextError("тексти Updated: незакритий блок у scrGetMessage")


def _tutorial_lines(get_message: str, keyboard: bool = False) -> list:
    m = re.search(r"if room=rmTutorial \{", get_message)
    if not m:
        raise UpdatedTextError("тексти Updated: у scrGetMessage немає блоку rmTutorial")
    tut = _block(get_message, m.start())
    x = re.search(r"if global\.xbox=1 \{", tut)
    if not x:
        raise UpdatedTextError("тексти Updated: у блоці rmTutorial немає гілки global.xbox=1")
    body = _block(tut, x.start())
    if keyboard:   # гілка else одразу після блоку xbox
        rest = tut[tut.index(body, x.start()) + len(body) + 1:]
        e = re.match(r"\s*else\s*\{", rest)
        if not e:
            raise UpdatedTextError("тексти Updated: у блоці rmTutorial немає гілки else")
        body = _block(rest, 0)
    return re.findall(r'line[12]\[\d+\]="([^"]*)"', body)


def build(extracted: str) -> dict:
    """{літерал GML: рядок для розкладки PS}. Порожньо, якщо локалізацію порту не витягнуто."""
    p = os.path.join(extracted, "wad_strings_en.json")
    if not os.path.exists(p):
        return {}
    with open(p, encoding="utf-8") as f:
        wad = {int(k): v for k, v in json.load(f).items()}
    sources = {}
    for sub in ("scripts", "objects"):
        d = os.path.join(extracted, sub)
        for fn in sorted(os.listdir(d)):
            if fn.endswith(".gml") and "French" not in fn:
                with open(os.path.join(d, fn), encoding="utf-8") as f:
                    sources[fn[:-4]] = f.read()
    out = {}
    # 1. пари геймпад / клавіатура
    for g in _pairs(sources):
        cands = [k for k, w in wad.items() if _gamepad_form(w) and _norm(w) == _norm(g)]
        if len(cands) != 1:
            raise UpdatedTextError(f"тексти Updated: для рядка геймпада {g!r} знайдено {len(cands)} рядків порту")
        out[g] = expand_ps(wad[cands[0]])
    # 2. туторіал — позиційне вирівнювання
    lines = _tutorial_lines(sources["scrGetMessage"])
    starts = [k for k, w in sorted(wad.items()) if w == lines[0]]
    if not starts:
        raise UpdatedTextError("тексти Updated: перший рядок туторіалу не знайдено в локалізації порту")
    j0 = starts[0]
    block = [wad.get(j0 + i) for i in range(len(lines))]
    if any(w is None for w in block):
        raise UpdatedTextError("тексти Updated: блок туторіалу в локалізації порту коротший за GML")
    good = sum(1 for g, w in zip(lines, block) if w == g or _gamepad_form(w))
    if good * 10 < len(lines) * 9:
        raise UpdatedTextError(f"тексти Updated: туторіал вирівнюється лише на {good}/{len(lines)}")
    kb = _tutorial_lines(sources["scrGetMessage"], keyboard=True)
    if not kb or wad.get(j0 + len(lines)) != kb[0]:
        raise UpdatedTextError("тексти Updated: після блоку туторіалу немає клавіатурної гілки")
    for g, w in zip(lines, block):
        if w == g:
            continue
        if g in out and out[g] != expand_ps(w):
            raise UpdatedTextError(f"тексти Updated: суперечливі заміни для рядка {g!r}")
        out[g] = expand_ps(w)
    return out
