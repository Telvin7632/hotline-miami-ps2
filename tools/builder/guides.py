"""Посібники гравця docs/user/GUIDE.*.md → GUIDE.*.txt для Блокнота (UTF-8 з BOM, CRLF, без позначок Markdown): python3 -I tools/builder/guides.py ТЕКА"""
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def plain(md):
    out = []
    for line in md.splitlines():
        m = re.match(r"(#+) (.*)", line)
        if m:
            title = m.group(2)
            out += [title, ("=" if len(m.group(1)) == 1 else "-") * len(title)]
        else:
            out.append(re.sub(r"\*\*(.+?)\*\*|`(.+?)`", lambda k: k.group(1) or k.group(2), line))
    return "\r\n".join(out) + "\r\n"


def main(dst):
    for p in sorted(glob.glob(os.path.join(ROOT, "docs", "user", "GUIDE.*.md"))):
        with open(p, encoding="utf-8") as f:
            text = plain(f.read())
        with open(os.path.join(dst, os.path.basename(p)[:-3] + ".txt"), "w", encoding="utf-8-sig", newline="") as f:
            f.write(text)


if __name__ == "__main__":
    main(sys.argv[1])
