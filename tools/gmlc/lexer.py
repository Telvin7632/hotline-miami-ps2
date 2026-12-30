"""Лексер GML (GameMaker 7).

Особливості діалекту:
  * рядки в "..." або '...', без escape-послідовностей, можуть містити переноси рядків;
  * числа: десяткові (у т.ч. `.5`), шістнадцяткові `$FF`;
  * коментарі `//` до кінця рядка та `/* ... */` (незакритий коментар триває до кінця коду);
  * слова-оператори: and, or, xor, not, div, mod.
"""

from dataclasses import dataclass

KEYWORDS = {
    "if", "then", "else", "while", "do", "until", "for", "repeat", "with", "switch",
    "case", "default", "break", "continue", "exit", "return", "var", "globalvar",
    "begin", "end",
}
WORD_OPS = {"and": "&&", "or": "||", "xor": "^^", "not": "!", "div": "div", "mod": "mod"}

# Від найдовших до найкоротших.
SYMBOLS = [
    "<<=", ">>=",
    "&&", "||", "^^", "==", "!=", "<>", "<=", ">=", "<<", ">>",
    ":=", "+=", "-=", "*=", "/=", "|=", "&=", "^=",
    "{", "}", "(", ")", "[", "]", ",", ";", ":", ".",
    "+", "-", "*", "/", "%", "<", ">", "=", "!", "~", "&", "|", "^",
]


class LexError(Exception):
    pass


@dataclass
class Tok:
    kind: str    # num, str, id, kw, op, eof
    value: object
    line: int
    pos: int


def tokenize(src: str) -> list:
    toks = []
    i, n, line = 0, len(src), 1
    while i < n:
        c = src[i]
        if c == "\n":
            line += 1
            i += 1
            continue
        if c in " \t\r\f\v":
            i += 1
            continue
        if src.startswith("//", i):
            j = src.find("\n", i)
            i = n if j < 0 else j
            continue
        if src.startswith("/*", i):
            j = src.find("*/", i + 2)
            end = n if j < 0 else j + 2
            line += src.count("\n", i, end)
            i = end
            continue
        start = i
        if c == '"' or c == "'":
            j = src.find(c, i + 1)
            if j < 0:
                raise LexError(f"line {line}: unterminated string")
            s = src[i + 1:j]
            toks.append(Tok("str", s, line, start))
            line += s.count("\n")
            i = j + 1
            continue
        if c.isdigit() or (c == "." and i + 1 < n and src[i + 1].isdigit()):
            j = i
            while j < n and (src[j].isdigit() or src[j] == "."):
                j += 1
            text = src[i:j]
            if text.count(".") > 1:
                raise LexError(f"line {line}: bad number {text!r}")
            toks.append(Tok("num", float(text), line, start))
            i = j
            continue
        if c == "$":
            j = i + 1
            while j < n and src[j] in "0123456789abcdefABCDEF":
                j += 1
            if j == i + 1:
                raise LexError(f"line {line}: bad hex literal")
            toks.append(Tok("num", float(int(src[i + 1:j], 16)), line, start))
            i = j
            continue
        if c.isalpha() or c == "_":
            j = i
            while j < n and (src[j].isalnum() or src[j] == "_"):
                j += 1
            word = src[i:j]
            if word in WORD_OPS:
                toks.append(Tok("op", WORD_OPS[word], line, start))
            elif word in KEYWORDS:
                toks.append(Tok("kw", word, line, start))
            else:
                toks.append(Tok("id", word, line, start))
            i = j
            continue
        for sym in SYMBOLS:
            if src.startswith(sym, i):
                toks.append(Tok("op", sym, line, start))
                i += len(sym)
                break
        else:
            raise LexError(f"line {line}: unexpected character {c!r}")
    toks.append(Tok("eof", None, line, n))
    return toks
