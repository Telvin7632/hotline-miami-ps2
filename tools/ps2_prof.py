#!/usr/bin/env python3
"""ps2_prof.py — звести зразки семплювального профайлера EE (рядки [samp] з журналу PCSX2) до функцій.

    python3 -I tools/ps2_prof.py LOG ELF [--top N] [--addr ФУНКЦІЯ] [--lines ФУНКЦІЯ|all]

LOG — журнал PCSX2 (tools/run_pcsx2.sh: $PROFILE/logs/hm_engine.log), ELF — той самий налагоджувальний ELF
(build/ps2_debug/hm_engine.elf). Збірка: рушій з ключем --sample F0-F1 (src/platform/ps2/sampler.c).
Адреси поза .text ELF (ядро, BIOS) — окремим рядком. --addr: розподіл зразків усередині функції (за адресою,
для objdump -d). --lines: розподіл зразків за рядками коду (addr2line; налагоджувальна збірка має -g для src/);
«all» — за рядками всього рантайму й платформи, з ім'ям функції.
"""
import bisect
import os
import re
import subprocess
import sys


def read_samples(log_path):
    """Останній блок [samp] … [samp] end → {адреса: кількість}."""
    blocks, cur = [], None
    with open(log_path, 'rb') as f:
        for raw in f:
            line = raw.decode('ascii', 'replace')
            if '[samp] total=' in line:
                cur = {}
                continue
            if cur is None or '[samp]' not in line:
                continue
            if '[samp] end' in line:
                blocks.append(cur)
                cur = None
                continue
            for a, n in re.findall(r' ([0-9a-f]+):([0-9a-f]+)', line.split('[samp]', 1)[1]):
                cur[int(a, 16)] = cur.get(int(a, 16), 0) + int(n, 16)
    if not blocks:
        sys.exit('у журналі немає завершеного блоку [samp]')
    return blocks[-1]


def read_symbols(elf):
    nm = os.environ.get('EE_NM', 'mips64r5900el-ps2-elf-nm')
    out = subprocess.run([nm, '-n', '--defined-only', elf], check=True, capture_output=True, text=True).stdout
    addrs, names = [], []
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[1] in 'tTwW':
            addrs.append(int(parts[0], 16))
            names.append(parts[2])
    return addrs, names


def main(argv):
    args = [a for a in argv if not a.startswith('--')]
    top = 40
    focus = None
    if '--top' in argv:
        top = int(argv[argv.index('--top') + 1])
        args.remove(str(top))
    if '--addr' in argv:
        focus = argv[argv.index('--addr') + 1]
        args.remove(focus)
    lines_fn = None
    if '--lines' in argv:
        lines_fn = argv[argv.index('--lines') + 1]
        args.remove(lines_fn)
    if len(args) != 2:
        sys.exit(__doc__)
    samples = read_samples(args[0])
    addrs, names = read_symbols(args[1])
    text_end = addrs[-1] + 0x10000 if addrs else 0
    per_fn, inside = {}, {}
    total = sum(samples.values())
    for a, n in samples.items():
        if a < addrs[0] or a > text_end:
            key = 'kernel/BIOS (адреса поза .text)'
        else:
            key = names[bisect.bisect_right(addrs, a) - 1]
        per_fn[key] = per_fn.get(key, 0) + n
        if focus and key == focus:
            inside[a] = inside.get(a, 0) + n
    print(f'зразків: {total}')
    acc = 0
    for name, n in sorted(per_fn.items(), key=lambda kv: -kv[1])[:top]:
        acc += n
        print(f'{100.0 * n / total:6.2f}%  {100.0 * acc / total:6.2f}%  {n:7d}  {name}')
    if focus:
        print(f'\n{focus}: зразки за адресами')
        for a, n in sorted(inside.items()):
            print(f'  {a:08x}  {n}')
    if lines_fn:
        sel = {}
        for a, n in samples.items():
            if a < addrs[0] or a > text_end:
                continue
            fn = names[bisect.bisect_right(addrs, a) - 1]
            if lines_fn == 'all' or fn == lines_fn:
                sel[a] = (fn, n)
        a2l = os.environ.get('EE_ADDR2LINE', 'mips64r5900el-ps2-elf-addr2line')
        keys = sorted(sel)
        # без адрес addr2line читає їх зі stdin і чекає вічно (аудит 2026-12-16, P2.3)
        out = subprocess.run([a2l, '-e', args[1]] + [hex(a) for a in keys], check=True, capture_output=True,
                             text=True, stdin=subprocess.DEVNULL).stdout.splitlines() if keys else []
        if not keys:
            print(f'--lines {lines_fn}: no samples in this function')
        per_line = {}
        for a, loc in zip(keys, out):
            fn, n = sel[a]
            loc = loc.split(' (')[0]
            loc = loc.replace(os.getcwd() + '/', '')
            key = loc if lines_fn != 'all' else f'{loc}  [{fn}]'
            per_line[key] = per_line.get(key, 0) + n
        print(f'\nрядки ({lines_fn}):')
        for k, n in sorted(per_line.items(), key=lambda kv: -kv[1])[:top]:
            print(f'{100.0 * n / total:6.2f}%  {n:6d}  {k}')


if __name__ == '__main__':
    main(sys.argv[1:])
