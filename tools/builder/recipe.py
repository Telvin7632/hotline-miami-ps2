"""Рецепт збірки ELF для збирача (R9.1): ті самі команди, що виконує make -f Makefile.ps2, без другої копії правил.

    python3 -I tools/builder/recipe.py ФАЙЛ.json      — потрібні build/game (make gen) і PS2SDK

make -n -B друкує всі команди; тут вони розкладаються на три частини: compile — незалежні (кожна — ланцюжок «gcc, objcopy»), link — по
черзі, dirs — теки. Шляхи до тулчейна замінено на {TC}. Модуль IOP береться готовий (hmsnd.irx: лише наш код), пакування звуку й
образ — кроки самого збирача.
"""
import json
import os
import re
import shlex
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = "build/ps2"
SKIP = ("mkdir", "ln", "for", "make", "printf", "cat", "rm", "iopfixup", "mipsel-none-elf-gcc", "mipsel-none-elf-strip",
        "mips64r5900el-ps2-elf-size")


def commands(text, tc):
    """[argv] усіх рядків make -n; невідома команда — помилка: рецепт мусить охоплювати весь Makefile"""
    out = []
    for line in text.replace("\\\n", " ").split("\n"):
        line = line.strip()
        if not line or re.match(r"make(\[\d+\])?: ", line):
            continue
        a = shlex.split(line)
        if a[0] in SKIP:
            continue
        if not a[0].startswith("mips64r5900el-ps2-elf-") and a[:2] != ["python3", "-I"]:
            raise SystemExit(f"recipe: невідома команда: {line[:200]}")
        out.append([x.replace(tc, "{TC}") for x in a])
    return out


def build(text, tc):
    compile_, link, dirs, by_out = [], [], set(), {}
    for a in commands(text, tc):
        if a[0] == "python3":
            if a[2] == "tools/gmlc/pack_mc_icon.py":
                continue   # дані гри: крок збирача
            link.append(a)
            continue
        if a[0].endswith("-objcopy"):
            by_out[a[-1]].append(a)
            continue
        dst = a[a.index("-o") + 1]
        dirs.add(os.path.dirname(dst))
        if "-c" in a or "-r" in a:
            by_out[dst] = [a]
            compile_.append(by_out[dst])
        else:
            link.append(a)
    kinds = [a[2] if a[0] == "python3" else "ld" for a in link]
    if kinds != ["tools/ps2_linkfile.py", "ld", "tools/pack_elf.py"]:
        raise SystemExit(f"recipe: неочікуваний порядок компонування: {kinds}")
    return {"out": OUT, "dirs": sorted(dirs), "compile": compile_, "link": link}


def generate():
    tc = os.environ.get("PS2DEV", "/usr/local/ps2dev")
    env = dict(os.environ, PS2DEV=tc, PS2SDK=tc + "/ps2sdk", GSKIT=tc + "/gsKit", PATH=f"{os.environ['PATH']}:{tc}/bin:{tc}/ee/bin")
    r = subprocess.run(["make", "-n", "-B", "-f", "Makefile.ps2", "OUT=" + OUT, "packed"], cwd=ROOT, env=env, capture_output=True, text=True)
    if r.returncode:
        raise SystemExit("recipe: make -n: " + r.stderr[-2000:])
    return build(r.stdout, tc)


if __name__ == "__main__":
    rec = generate()
    with open(sys.argv[1], "w", encoding="utf-8", newline="\n") as f:
        json.dump(rec, f, indent=0)
    print(f"[recipe] {sys.argv[1]}: компіляцій {len(rec['compile'])}, компонування {len(rec['link'])}")
