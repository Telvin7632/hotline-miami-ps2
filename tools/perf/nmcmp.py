#!/usr/bin/env python3
"""Зсуви символів між двома ELF PS2: python3 -I tools/perf/nmcmp.py СТАРИЙ.elf НОВИЙ.elf

Гарячий код (до _hm_hot_end) не має зсуватися зовсім; решта групується за величиною зсуву, «4К» — зсув кратний 4 КБ
(ті самі набори D-кешу). Код виходу: 0 — жоден гарячий символ не зсунуто, 1 — зсунуто.
"""
import collections
import os
import subprocess
import sys

NM = os.environ.get("EE_NM", "/usr/local/ps2dev/ee/bin/mips64r5900el-ps2-elf-nm")


def symbols(elf):
    """{символ: (адреса, тип)}; однойменні static — перший"""
    out = {}
    for ln in subprocess.run([NM, "-n", elf], capture_output=True, text=True, check=True).stdout.splitlines():
        p = ln.split()
        if len(p) == 3:
            out.setdefault(p[2], (int(p[0], 16), p[1]))
    return out


def main(argv):
    if len(argv) != 3:
        print(__doc__.strip())
        return 2
    a, b = symbols(argv[1]), symbols(argv[2])
    end = a["_hm_hot_end"][0]
    for n in ("_hm_hot_end", "__CTOR_LIST__", "_end"):
        print(f"{n}: {a[n][0]:#x} → {b[n][0]:#x}")
    # нижче 0x100000 ELF нічого не завантажує: це мітки LTO в нерозміщених секціях
    moved = [(n, a[n][0], b[n][0]) for n in a if n in b and a[n][0] != b[n][0] and 0x100000 <= a[n][0] < end]
    print(f"гарячих зсунуто: {len(moved)}" + "".join(f"\n  {n} {x:#x} → {y:#x}" for n, x, y in moved[:15]))
    groups = collections.defaultdict(list)
    for n in a:
        if n in b and a[n][0] >= end and a[n][0] != b[n][0]:
            groups[a[n][1].lower(), b[n][0] - a[n][0]].append(n)
    for (t, d), names in sorted(groups.items(), key=lambda kv: -len(kv[1]))[:20]:
        print(f"  {t} {d:+#x}{' 4К' if d % 0x1000 == 0 else ''}: {len(names)} символів ({', '.join(names[:4])})")
    return 1 if moved else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
