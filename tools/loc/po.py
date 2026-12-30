"""Файл перекладу lang/uk.po (R8.2): msgid — ключ рядка гри, а не англійський текст (його в git немає навмисно: D-44).

Ключ — FNV-1a (32 біти, 8 шістнадцяткових цифр) від рядка-сегмента: великими літерами, без крайніх пробілів; у складених рядках кожна група
цифр і текст у лапках — «{}». Та сама функція — у src/gm/lang.c. Переклад: «{}» — підставити по черзі, «#» — новий рядок, «{R1}» тощо — кнопка.
"""
import re

BUTTONS = {"X": 2, "O": 1, "L1": 14, "L2": 15, "LS": 16, "START": 23, "R1": 26, "R2": 27, "R3": 28}   # гліфи порту (updated_text.py)
HOLE = "\x03"   # місце підстановки в таблиці гри (коди 3–13 у текстах гри не вживаються)


def show(s):
    """рядок гри → вигляд для людини"""
    for n, c in BUTTONS.items():
        s = s.replace(chr(c), "{%s}" % n)
    return s.replace(HOLE, "{}")


def unshow(s):
    for n, c in BUTTONS.items():
        s = s.replace("{%s}" % n, chr(c))
    return s.replace("{}", HOLE)


def upper(s):
    """лише ASCII — як lang.c"""
    return "".join(chr(ord(c) - 32) if "a" <= c <= "z" else c for c in s)


def key(seg):
    h = 0x811C9DC5
    for b in upper(seg.strip(" ")).encode("latin-1"):
        h = (h ^ b) * 0x01000193 & 0xFFFFFFFF
    return "%08x" % h


def normalise(seg):
    """цифри й текст у лапках → HOLE"""
    return re.sub(r'"[^"]+"', '"%s"' % HOLE, re.sub(r"[0-9]+", HOLE, seg))


def _quote(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"'


def _unquote(s):
    if len(s) < 2 or s[0] != '"' or s[-1] != '"':
        raise ValueError(f"po: немає лапок: {s!r}")
    return re.sub(r"\\(.)", lambda m: {"n": "\n"}.get(m[1], m[1]), s[1:-1])


HEAD = """# Український переклад Hotline Miami (R8). msgid — ключ рядка гри, англійського тексту тут немає навмисно.
# Правити в редакторі: python3 -I tools/loc/build_editor.py → build/loc/editor.html
msgid ""
msgstr "Language: uk\\nContent-Type: text/plain; charset=UTF-8\\n"
"""


def dump(tr, where=None):
    """{ключ: переклад} → текст; where — {ключ: де в грі}, порядок — як у where, решта за абеткою"""
    order = [k for k in (where or {}) if tr.get(k)] + sorted(k for k in tr if tr[k] and k not in (where or {}))
    out = [HEAD]
    for k in order:
        ref = (where or {}).get(k)
        out.append((f"#: {ref}\n" if ref else "") + f"msgid {_quote(k)}\nmsgstr {_quote(tr[k])}\n")
    return "\n".join(out)


def load(text):
    tr, k, field, buf = {}, None, None, ""

    def flush():
        nonlocal buf
        if field == "msgstr" and k:
            if not re.fullmatch(r"[0-9a-f]{8}", k):
                raise ValueError(f"po: msgid {k!r} — не ключ")
            if k in tr:
                raise ValueError(f"po: ключ {k} двічі")
            if buf:
                tr[k] = buf
        buf = ""
    for ln, line in enumerate(text.splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        m = re.match(r"(msgid|msgstr)\s+(.*)", line)
        try:
            if m:
                if m[1] == "msgid":
                    flush()
                    field, k = "msgid", _unquote(m[2])
                else:
                    field, buf = "msgstr", _unquote(m[2])
            elif field == "msgstr":
                buf += _unquote(line)
            elif field == "msgid":
                k += _unquote(line)
            else:
                raise ValueError(f"po: {line!r}")
        except ValueError as e:
            raise ValueError(f"рядок {ln}: {e}") from None
    flush()
    return tr
