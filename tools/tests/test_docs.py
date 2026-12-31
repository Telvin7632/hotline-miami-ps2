"""Документи двома мовами: docs/X.md (українською) і docs/en/X.md (англійською), tools/*/README.uk.md і README.md — той самий зміст.

Порівнюється те, що не залежить від мови: рівні заголовків, рядки таблиць і пунктів, блоки команд, числа, назви в `…`, посилання.
Файли й тести, названі в документах, мають існувати."""
import os
import re
import subprocess
import unittest
from collections import Counter

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CYR = re.compile("[А-Яа-яІіЇїЄєҐґ]")


def read(path):
    with open(os.path.join(ROOT, path), encoding="utf-8") as f:
        return f.read()


def pairs():
    """[(українською, англійською)] — шляхи від кореня"""
    names = {n for n in os.listdir(os.path.join(ROOT, "docs")) if n.endswith(".md") and not n.startswith("NEXT_")}   # NEXT_* — нотатки розробника
    names |= {n for n in os.listdir(os.path.join(ROOT, "docs", "en")) if n.endswith(".md")}
    return [(f"docs/{n}", f"docs/en/{n}") for n in sorted(names)] + [(f"tools/{d}/README.uk.md", f"tools/{d}/README.md") for d in ("perf", "scenarios")]


def split(text):
    """(проза, блоки ```…```)"""
    parts = re.split(r"^```.*$", text, flags=re.M)
    return "\n".join(parts[::2]), parts[1::2]


def numbers(text):
    """Числа без розділювачів тисяч: 78 000 і 78,000 — те саме"""
    text = re.sub(r"0x(?:ADDRESS|[А-Я]+)", "", text)
    text = re.sub(r"(?<=\d)[ \u00a0,](?=\d{3}(?!\d))", "", text)
    return Counter(re.findall(r"0x[0-9a-fA-F]+|\d+(?:\.\d+)?", text))


def code(text):
    """Назви в `…` без кирилиці (слова-підстановки перекладаються)"""
    return Counter(c for c in re.findall(r"`([^`\n]+)`", text) if not CYR.search(c))


def commands(block):
    """Команди без приміток після # і без рядків зі словами-підстановками"""
    lines = (re.sub(r"(^|\s)#.*", "", line).rstrip() for line in block.splitlines())
    return [line for line in lines if line and not CYR.search(line)]


def shape(prose):
    out = []
    for line in prose.splitlines():
        m = re.match(r"(#+) |(\s*)([*-]|\d+\.) |(\|)", line)
        if m:
            out.append(m.group(1) or (m.group(4) and f"|{line.count('|')}") or f"{len(m.group(2))}{m.group(3)[-1]}")
    return out


class TestDocs(unittest.TestCase):
    maxDiff = None

    def test_every_document_has_both_languages(self):
        self.assertEqual([p for pair in pairs() for p in pair if not os.path.isfile(os.path.join(ROOT, p))], [])

    def test_same_content(self):
        for n, m in pairs():
            (uk, ub), (en, eb) = split(read(n)), split(read(m))
            with self.subTest(f"{n}: заголовки, пункти, таблиці"):
                self.assertEqual(shape(uk), shape(en))
            with self.subTest(f"{n}: числа"):
                a, b = numbers(uk), numbers(en)
                self.assertEqual((dict(a - b), dict(b - a)), ({}, {}), "зліва — лише українською, справа — лише англійською")
            with self.subTest(f"{n}: назви"):
                a, b = code(uk), code(en)
                translated = sum(1 for c in re.findall(r"`([^`\n]+)`", uk) if CYR.search(c))
                self.assertEqual(dict(a - b), {}, f"немає англійською; лише там: {dict(b - a)}")
                self.assertEqual(sum((b - a).values()), translated, dict(b - a))
            with self.subTest(f"{n}: команди"):
                self.assertEqual(len(ub), len(eb))
                for x, y in zip(ub, eb):
                    cy = [k for k in commands(y)]
                    self.assertEqual([k for k in commands(x) if k not in cy], [])

    def test_english_is_english(self):
        for _, m in pairs():
            text = re.sub(r'"[^"\n]*"|\[Українською\]', "", read(m))   # цитати з перекладу гри — кирилицею
            self.assertEqual([line[:120] for line in text.splitlines() if CYR.search(line)], [], m)

    def test_named_files_exist(self):
        tracked = subprocess.run(["git", "ls-files", "-co", "--exclude-standard"], cwd=ROOT, capture_output=True, text=True).stdout.split("\n")
        if len(tracked) < 2:
            self.skipTest("не git")
        base = {os.path.basename(t) for t in tracked}
        bad = []
        for n, _ in pairs():
            for c in code(read(n)):
                m = re.match(r"((?:src|tools|docs|lang)/[\w./-]+\.(?:py|c|h|sh|txt|md|po|cs)|test_\w+\.py)\b", c)
                if m and not (m.group(1) in tracked or m.group(1) in base):
                    bad.append(f"{n}: {c}")
        self.assertEqual(bad, [])


if __name__ == "__main__":
    unittest.main()
