#!/usr/bin/env python3
"""Заглушки вбудованих функцій для Windows-збірки (Makefile.win).

    python3 -I tools/win_stubs.py build/game/gm_builtin_stubs.c build/win/gm_builtin_stubs_win.c ОБ'ЄКТИ_РАНТАЙМУ...

build/game/gm_builtin_stubs.c (tools/gmlc/pack_data.py) містить слабкі (weak) заглушки всіх вбудованих функцій GML;
у ELF визначення з рантайму (src/gm) їх перекриває. У PE/COFF (mingw) слабкий символ з окремого об'єкта не
підхоплюється, тож для Windows пишеться копія лише з тими заглушками, яких рантайм не визначає (за nm об'єктів
рантайму), і без атрибута weak.
"""

import re
import subprocess
import sys

NM = "x86_64-w64-mingw32-nm"
STUB = re.compile(r"GMValue (gmb_\w+)\(")


def main(argv):
    if len(argv) < 4:
        print(__doc__, file=sys.stderr)
        return 2
    src, dst, objs = argv[1], argv[2], argv[3:]
    out = subprocess.run([NM, "--defined-only", *objs], capture_output=True, text=True, check=True).stdout
    defined = {p[2] for p in (ln.split() for ln in out.splitlines()) if len(p) == 3 and p[1] == "T"
               and p[2].startswith("gmb_")}
    kept = dropped = 0
    lines = []
    with open(src, encoding="utf-8") as f:
        for ln in f:
            m = STUB.search(ln)
            if m:
                if m.group(1) in defined:
                    dropped += 1
                    continue
                ln = ln.replace("__attribute__((weak)) ", "", 1)
                kept += 1
            lines.append(ln)
    with open(dst, "w", encoding="utf-8") as f:
        f.writelines(lines)
    print(f"[win_stubs] заглушок {kept}, визначено рантаймом {dropped} (усього gmb_ у рантаймі: {len(defined)})")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
