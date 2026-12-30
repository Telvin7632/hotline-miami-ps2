"""Генератор холодного списку runtime.o (src/platform/ps2/cold_runtime.txt) з еталонних ELF (R1.9.2).

Порядок і місце холодних функцій runtime.o беруться з еталонної збірки (DEBUG і release): блок runtime.o — від першої
його функції після _hm_hot_end до першої функції наступного об'єкта; місце функції = адреса наступного символу −
її адреса (з вирівнюванням). Результат — рядки «ім'я 0xD/0xR» для tools/ps2_linkfile.py --cold.

Використання (з PATH, де є mips64r5900el-ps2-elf-nm):
  python3 -I tools/ps2_coldlist.py ELF_D RUNTIME_O_D NEXT_O_D ELF_R RUNTIME_O_R NEXT_O_R ВИХІД [ПІДПИС]
NEXT_O — наступний за runtime.o об'єкт у порядку компонування (src/gm/builtins.o).
"""
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ps2_linkfile import text_sections  # noqa: E402

NM = "mips64r5900el-ps2-elf-nm"


def text_symbols(elf):
    """[(адреса, ім'я)] функцій за зростанням адреси і адреса _hm_hot_end"""
    out = subprocess.run([NM, "-n", elf], capture_output=True, text=True, check=True).stdout
    syms, hot_end = [], None
    for line in out.splitlines():
        p = line.split()
        if len(p) == 3 and p[2] == "_hm_hot_end":
            hot_end = int(p[0], 16)
        elif len(p) == 3 and p[1] in "tT":
            syms.append((int(p[0], 16), p[2]))
    if hot_end is None:
        raise SystemExit(f"{elf}: немає _hm_hot_end")
    return syms, hot_end


def cold_block(elf, obj, nxt):
    """[(ім'я, місце)] холодного блоку obj в elf"""
    secs, nsecs = text_sections(obj), text_sections(nxt)
    syms, hot_end = text_symbols(elf)
    cold = [s for s in syms if s[0] >= hot_end]
    start = next((i for i, (_, n) in enumerate(cold) if n in secs), None)
    if start is None:
        raise SystemExit(f"{elf}: функцій {obj} після _hm_hot_end не знайдено")
    block = []
    i = start
    while i < len(cold) and not (cold[i][1] in nsecs and cold[i][1] not in secs):
        if cold[i][1] not in secs:
            raise SystemExit(f"{elf}: {cold[i][1]} посеред блоку {obj}, але не його секція")
        block.append(cold[i])
        i += 1
    if i == len(cold):
        raise SystemExit(f"{elf}: кінець блоку {obj} (перша функція {nxt}) не знайдено")
    ends = [a for a, _ in block[1:]] + [cold[i][0]]
    return [(n, e - a) for (a, n), e in zip(block, ends)]


def main(argv):
    if len(argv) not in (7, 8):
        raise SystemExit(__doc__)
    d = cold_block(*argv[0:3])
    r = cold_block(*argv[3:6])
    if [n for n, _ in d] != [n for n, _ in r]:
        raise SystemExit("порядок холодних функцій DEBUG і release різний — список «0xD/0xR» неможливий")
    note = argv[7] if len(argv) == 8 else ""
    with open(argv[6], "w", encoding="utf-8") as f:
        f.write("# Холодний порядок runtime.o (tools/ps2_linkfile.py --cold): «ім'я 0xDEBUG/0xRELEASE» — місце функції.\n"
                "# АВТОГЕН tools/ps2_coldlist.py" + (f" з {note}" if note else "") + "; вручну не редагувати — перегенерувати.\n")
        for (n, rd), (_, rr) in zip(d, r):
            f.write(f"{n} {rd:#x}/{rr:#x}\n")
    print(f"ps2_coldlist: {len(d)} функцій, блок {sum(x for _, x in d):#x}/{sum(x for _, x in r):#x} байтів")


if __name__ == "__main__":
    main(sys.argv[1:])
