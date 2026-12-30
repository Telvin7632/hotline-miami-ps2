"""Скрипт компонування PS2 з закріпленим розміщенням гарячого коду (R1.9.1).

Бере стандартний linkfile ps2sdk і вставляє на початок .text гарячі функції зі списку (src/platform/ps2/hot_funcs.txt;
об'єкти рантайму й платформи збираються з -ffunction-sections), а після них — вирівнювання на 8 КБ (шлях кешу
інструкцій EE). Використання: python3 -I tools/ps2_linkfile.py LINKFILE_PS2SDK HOT_LIST ВИХІД

Рядок списку — «ім'я» або «ім'я резерв» (резерв — шістнадцяткове число байтів): функція займає рівно резерв (решта —
заповнення), тож зміна її розміру не зсуває наступних гарячих функцій. Функція, більша за резерв, — помилка
компонування (лічильник розміщення не рухається назад). Резерв «0xD/0xR» — різний для збірок: D з ключем --debug
(DEBUG=1, код з HM_DEBUG більший), R — без нього; так обидві збірки зберігають свій розклад (R1.9.2).
Використання з ключем: python3 -I tools/ps2_linkfile.py [--debug] LINKFILE_PS2SDK HOT_LIST ВИХІД

Кінець .text вирівнюється на DATA_PHASE за модулем 4 КБ (шлях кешу даних EE: 8 КБ, 2 шляхи): .data / .bss і купа за
ними (інстанси) лягають на ті самі набори кешу незалежно від розміру коду. Без цього ріст коду на 3.7 КБ (R1.9.4,
soft_surf.c) зсунув дані на 0xe80 — логіка в ігрових вікнах rmHouse4Right +0.3–0.4 мс на консолі. Значення — фаза
коміту 958b9e2 (__CTOR_LIST__ = 0x454130), на якій виміряно R1.9.2–R1.9.4.

Холодний порядок runtime.o (R1.9.2, необов'язково): --cold СПИСОК --cold-obj шлях/runtime.o --cold-order "a.o b.o …"
(об'єкти рантайму в порядку компонування).
runtime.c компілюється без межі бюджету вбудовування (рішення закріплені в коді), але GCC видає його функції в
порядку, що залежить від рішень про вбудовування, — будь-яка правка переставляла холодні (зокрема теплі, поза
hot_funcs.txt) функції й зсувала весь код після runtime.o. СПИСОК (src/platform/ps2/cold_runtime.txt, генерує
tools/ps2_coldlist.py з еталонного ELF) задає порядок і резерви «ім'я 0xD/0xR» холодних секцій runtime.o: блок стоїть
там, де runtime.o у порядку вхідних файлів (після секцій об'єктів, що в --cold-order стоять перед ним), кожна функція
займає рівно резерв. Функцію,
якої немає в runtime.o або яка більша за резерв, скрипт переносить у кінець .text (на її місці — порожньо) і пише
попередження; секції runtime.o поза списком — теж у кінець. Розміри секцій читаються з заголовків ELF-об'єкта.
--cold-tail "x.o …" — секції .text.* цих об'єктів (новий код рантайму, напр. objgrid.o) — у самому кінці .text, після
бібліотек: інакше вони зсували б холодний (і теплий) код платформи, що йде за ними в порядку компонування.
--pins СПИСОК --pins-order "main_ps2.o plat_gs.o …" (R1.9.2, 2026-12-19) — розклад рушія не залежить від розміру коду гри
(build/game/*.o): src/platform/ps2/layout_pins.txt задає фази (адреса mod 8 КБ — набори I-кешу; .bss — mod 4 КБ, D-кеш).
Нова константа чи ріст коду гри (накладка hud_anchor.py: +8 КБ) зсували код, константи float і .bss рушія — бій +0.18…+0.27 мс
на консолі за тієї самої логіки. Константи рушія (.rodata.hm_cst: Makefile.ps2 перейменовує .rodata.cst4, щоб компонувальник
не зливав їх із константами гри) і решта його .rodata — на початку .rodata, окремо від гри.
--lib-tail "libz.a:x.c.o …" — .text цих об'єктів бібліотек (нові залежності, напр. deflate з libz) — теж у самому кінці: інакше
вони зсувають решту бібліотек (memcpy, floorf, gsKit).
--rodata-tail "x.o …" — .rodata цих об'єктів рушія (новий код, напр. звук R7) — не на початку .rodata з рештою рушія, а за даними гри:
інакше вона зсуває сталі й таблиці малювання.
Секції .text_tail.* (макрос HM_TAIL у src/gm/hm_tail.h) — так само, але для окремих функцій у наявних файлах.
"""
import struct
import re
import sys

DATA_PHASE = 0x130


def read_hot(path, debug=False):
    """[(ім'я, резерв або None)]"""
    names = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.split("#", 1)[0].strip()
            if line:
                at = re.fullmatch(r"@(0x[0-9A-Fa-f]+)(?:/(0x[0-9A-Fa-f]+))?", line)
                if at:   # «@0xЗМІЩЕННЯ»: наступна функція — з адреси, що дає це зміщення в межах 8 КБ (набори I-кешу);
                    # «@0xD/0xR» — різне для збірок, як резерв
                    off = int(at.group(1) if (debug or not at.group(2)) else at.group(2), 16)
                    if off >= 0x2000 or off % 8:
                        raise SystemExit(f"{path}: зміщення має бути < 0x2000 і кратне 8: {line!r}")
                    names.append(("@", off))
                    continue
                m = re.fullmatch(r"([A-Za-z_][A-Za-z0-9_]*(?:\.[A-Za-z0-9_]+)*)(?:\s+(0x[0-9A-Fa-f]+)(?:/(0x[0-9A-Fa-f]+))?)?", line)
                if not m or ("." in m.group(1) and m.group(2)):   # клон (ім'я.constprop.0) — лише для порядку, без резерву
                    raise SystemExit(f"{path}: неправильний рядок: {line!r}")
                res = m.group(2) if (debug or not m.group(3)) else m.group(3)
                names.append((m.group(1), int(res, 16) if res else None))
    fn = [n for n, _ in names if n != "@"]
    if len(set(fn)) != len(fn):
        raise SystemExit(f"{path}: повтори в списку")
    return names


def make(linkfile_text, names):
    marker = re.search(r"^([ \t]*)\*\(\.text\)[ \t]*$", linkfile_text, re.M)
    if not marker:
        raise SystemExit("linkfile: рядок *(.text) не знайдено")
    ind = marker.group(1)
    hot = [f"{ind}_hm_hot_start = . ;"]
    for n, reserve in names:
        if n == "@":
            # .text починається з 0x100000 (кратне 8 КБ), тож зміщення від початку секції mod 0x2000 = адреса mod 0x2000
            hot.append(f"{ind}. = . + (({reserve:#x} - .) & 0x1FFF);   /* набори I-кешу (hot_funcs.txt: @{reserve:#x}) */")
            continue
        if reserve is None:
            hot.append(f"{ind}*(.text.{n} .text.{n}.*)")
        else:
            hot += [f"{ind}_hm_r_{n} = . ;", f"{ind}*(.text.{n} .text.{n}.*)",
                    f"{ind}. = _hm_r_{n} + {reserve:#x};   /* резерв (hot_funcs.txt) */"]
    hot += [f"{ind}_hm_hot_end = . ;", f"{ind}. = ALIGN(0x2000);   /* решта коду — з тієї самої позиції щодо кешу */"]
    text = linkfile_text[:marker.start()] + "\n".join(hot) + "\n" + linkfile_text[marker.start():]
    end = re.search(r"^([ \t]*)QUAD\(0\)[ \t]*\n([ \t]*)\}[ \t]*:text", text, re.M)
    if not end:
        raise SystemExit("linkfile: кінець .text (QUAD(0) і } :text) не знайдено")
    pad = f"{end.group(1)}. = ALIGN(0x1000) + {DATA_PHASE:#x};   /* фаза даних щодо кешу даних EE (ps2_linkfile.py) */\n"
    # вставка — на початку рядка з «}» (end.start(2)): так само, якщо після QUAD(0) є пробіли (аудит 2026-12-16, P2.3)
    return text[:end.start(2)] + pad + text[end.start(2):]


def read_cold(path, debug=False):
    """[(ім'я, резерв)] холодного списку: «ім'я 0xD/0xR» або «ім'я 0xРЕЗЕРВ»"""
    out = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            m = re.fullmatch(r"([A-Za-z_][A-Za-z0-9_.$]*)\s+(0x[0-9A-Fa-f]+)(?:/(0x[0-9A-Fa-f]+))?", line)
            if not m:
                raise SystemExit(f"{path}: неправильний рядок: {line!r}")
            res = m.group(2) if (debug or not m.group(3)) else m.group(3)
            out.append((m.group(1), int(res, 16)))
    if len({n for n, _ in out}) != len(out):
        raise SystemExit(f"{path}: повтори в списку")
    return out


def text_sections(path):
    """{ім'я після .text.: розмір} секцій .text.* ELF32 little-endian об'єкта"""
    with open(path, "rb") as f:
        d = f.read()
    if d[:4] != b"\x7fELF" or d[4] != 1 or d[5] != 1:
        raise SystemExit(f"{path}: очікується ELF32 little-endian")
    shoff, = struct.unpack_from("<I", d, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", d, 0x2E)
    sh = [struct.unpack_from("<IIIIIIIIII", d, shoff + k * shentsize) for k in range(shnum)]
    stroff = sh[shstrndx][4]
    out = {}
    for name_off, _t, _fl, _a, _o, size, *_ in sh:
        end = d.index(b"\0", stroff + name_off)
        name = d[stroff + name_off:end].decode("ascii", "replace")
        if name.startswith(".text."):
            out[name[6:]] = size
    return out


def make_cold(text, cold, secs, obj, before, hot_names=(), tail=()):
    """Вставляє блок холодних функцій obj замість *(.text.*); повертає (текст, попередження)"""
    marker = re.search(r"^([ \t]*)\*\(\.text\.\*\)[ \t]*\n", text, re.M)
    if not marker:
        raise SystemExit("linkfile: рядок *(.text.*) не знайдено")
    ind = marker.group(1)
    warn = []
    lines = [f"{ind}*{b}(.text.*)" for b in before]
    lines.append(f"{ind}_hm_cold_start = . ;   /* холодний порядок {obj} (ps2_linkfile.py --cold) */")
    placed = set()
    for k, (n, res) in enumerate(cold):
        if n not in secs:
            warn.append(f"холодний список: {n} немає в {obj} — місце {res:#x} порожнє")
            lines.append(f"{ind}. = . + {res:#x};   /* {n}: немає */")
        elif secs[n] > res:
            warn.append(f"холодний список: {n} {secs[n]:#x} > резерв {res:#x} — у кінці .text, місце порожнє")
            lines.append(f"{ind}. = . + {res:#x};   /* {n}: більша за резерв, у кінці */")
        else:
            placed.add(n)
            lines += [f"{ind}_hm_c{k} = . ; *{obj}(.text.{n})", f"{ind}. = _hm_c{k} + {res:#x};"]
    lines.append(f"{ind}_hm_cold_end = . ;")
    for n in sorted(secs):
        hot = re.sub(r"\.(constprop|part|isra|cold)\.\d+$", "", n)
        if n not in placed and n not in hot_names and hot not in hot_names and not any(n == c for c, _ in cold):
            warn.append(f"холодний список: {n} ({secs[n]:#x}) немає в списку — у кінці .text")
    excl = " ".join(f"*{o}" for o in (obj,) + tuple(tail))
    lines += [f"{ind}*(EXCLUDE_FILE({excl}) .text.*)", f"{ind}*(.text.*)   /* решта {obj}" +
              (f" і {' '.join(tail)}" if tail else "") + " — у кінці */",
              f"{ind}*(.text_tail.*)   /* HM_TAIL: окремі нові функції наявних об'єктів (hm_tail.h) */"]
    return text[:marker.start()] + "\n".join(lines) + "\n" + text[marker.end():], warn


def read_pins(path, debug=False):
    """{ім'я: фаза}: «lib 0xD/0xR» (код бібліотек після гри), «x.o 0x…» (початок .text.* об'єкта), «rodata 0x…», «bss 0x…»,
    необов'язково «heap 0x…» (початок купи, _end) і «tab1 0x…» … «tab3 0x…» (таблиці гри .rodata.hm_tabN: спрайти, об'єкти, події)"""
    out = {}
    for n, v in read_cold(path, debug):
        out[n] = v
    if not {"lib", "bss", "rodata"} <= set(out):
        raise SystemExit(f"{path}: потрібні lib, rodata і bss")
    return out


GAME = "*/build/game/*.o"


def make_pins(text, pins, rt_order, plat_order, tail=(), lib_tail=(), ro_tail=()):
    """Закріплює фази коду й даних рушія (після make і make_cold). lib_tail — об'єкти бібліотек, чий .text іде в самий кінець;
    ro_tail — об'єкти рушія, чия .rodata лишається після гри."""
    def once(rx, what):
        m = list(re.finditer(rx, text, re.M))
        if len(m) != 1:
            raise SystemExit(f"linkfile: {what}: {len(m)} збігів")
        return m[0]
    m = once(r"^([ \t]*)\*\(\.text\)[ \t]*\n", "*(.text)")
    i = m.group(1)
    text = (text[:m.start()] + f"{i}*crt0.o(.text) *crti.o(.text) *crtbegin.o(.text)\n{i}{GAME}(.text)\n"
            f"{i}. = . + (({pins['lib']:#x} - .) & 0x1FFF);   /* фаза: бібліотеки й рушій не залежать від розміру гри */\n"
            + (f"{i}*(EXCLUDE_FILE({' '.join('*' + o for o in lib_tail)}) .text)\n" if lib_tail else f"{i}*(.text)\n")
            + text[m.end():])
    if lib_tail:
        m = once(r"^([ \t]*)\*\(\.text_tail\.\*\).*\n", "*(.text_tail.*)")
        text = text[:m.end()] + "".join(f"{m.group(1)}*{o}(.text)\n" for o in lib_tail) + text[m.end():]
    objs = [o for o in pins if o not in ("lib", "bss", "rodata", "heap") and not o.startswith("tab")]
    order = [o for o in rt_order + plat_order if o not in tail]
    bad = [o for o in objs if o not in order]
    if bad:
        raise SystemExit(f"pins: немає серед об'єктів рушія: {bad}")
    m = once(r"^([ \t]*)\*\(EXCLUDE_FILE\([^)]*\) \.text\.\*\)[ \t]*\n", "решта .text.* (--cold)")
    i = m.group(1)
    lines = []
    for o in order[order.index("runtime.o") + 1:]:
        if o in pins:
            lines.append(f"{i}. = . + (({pins[o]:#x} - .) & 0x1FFF);")
        lines.append(f"{i}*/{o}(.text.*)")
    text = text[:m.start()] + "\n".join(lines) + "\n" + text[m.start():]
    m = once(r"^([ \t]*)\*\(\.rodata\)[ \t]*\n", "*(.rodata)")
    i = m.group(1)
    hot = ["plat_gs.o", "draw.o", "runtime.o"]
    first = [f"{i}*/{o}(.rodata.hm_cst)" for o in hot] + [f"{i}*(.rodata.hm_cst)"]
    first += [f"{i}*/{o}(.rodata .rodata.*)" for o in rt_order + plat_order if o not in ro_tail]
    first.append(f"{i}. = ALIGN(0x1000);")
    for t in sorted(o for o in pins if o.startswith("tab")):   # решта даних гри (тексти, шрифти, кімнати) їх не зсуває
        # «.» усередині секції рахується від її початку, а він сам має фазу rodata
        first.append(f"{i}. = . + (({(pins[t] - pins['rodata']) & 0xFFF:#x} - .) & 0xFFF); *(.rodata.hm_{t})")
    text = text[:m.start()] + "\n".join(first) + "\n" + text[m.start():]
    m = once(r"^([ \t]*)\.rodata ALIGN\(128\):", ".rodata")
    text = text[:m.start()] + f"{m.group(1)}.rodata (ALIGN(0x1000) + {pins['rodata']:#x}):" + text[m.end():]
    if "heap" in pins:
        m = once(r"^([ \t]*)_end = \. ?;", "_end")
        text = text[:m.start()] + f"{m.group(1)}. = . + (({pins['heap']:#x} - .) & 0xFFF);\n" + text[m.start():]
    m = once(r"^([ \t]*)\.sbss ALIGN\(128\) :", ".sbss")
    return text[:m.start()] + f"{m.group(1)}.sbss (ALIGN(0x1000) + {pins['bss']:#x}) :" + text[m.end():]


def main(argv):
    argv = list(argv)
    debug = "--debug" in argv
    if debug:
        argv.remove("--debug")
    opt = {}
    tail = ()
    if "--cold-tail" in argv:
        k = argv.index("--cold-tail")
        tail = tuple(argv[k + 1].split())
        del argv[k:k + 2]
    lib_tail = ()
    if "--lib-tail" in argv:
        k = argv.index("--lib-tail")
        lib_tail = tuple(argv[k + 1].split())
        del argv[k:k + 2]
    ro_tail = ()
    if "--rodata-tail" in argv:
        k = argv.index("--rodata-tail")
        ro_tail = tuple(argv[k + 1].split())
        del argv[k:k + 2]
    pins = order2 = None
    if "--pins" in argv:
        k = argv.index("--pins")
        pins = read_pins(argv[k + 1], debug)
        del argv[k:k + 2]
        k = argv.index("--pins-order")
        order2 = argv[k + 1].split()
        del argv[k:k + 2]
    for key in ("--cold", "--cold-obj", "--cold-order"):
        if key in argv:
            k = argv.index(key)
            opt[key] = argv[k + 1]
            del argv[k:k + 2]
    if len(argv) != 3 or (opt and len(opt) != 3):
        raise SystemExit(__doc__)
    with open(argv[0], encoding="utf-8") as f:
        text = f.read()
    hot = read_hot(argv[1], debug)
    body = make(text, hot)
    src = argv[0] + " і " + argv[1]
    if opt:
        obj = opt["--cold-obj"]
        name, order = obj.rsplit("/", 1)[-1], opt["--cold-order"].split()
        if name not in order:
            raise SystemExit(f"--cold-order: немає {name}")
        body, warn = make_cold(body, read_cold(opt["--cold"], debug), text_sections(obj), name,
                               [o for o in order[:order.index(name)] if o not in tail], {n for n, _ in hot if n != "@"},
                               tail)
        for w in warn:
            print("ps2_linkfile: " + w, file=sys.stderr)
        src += " і " + opt["--cold"]
        if pins:
            body = make_pins(body, pins, order, order2, tail, lib_tail, ro_tail)
    out = "/* АВТОГЕН tools/ps2_linkfile.py з " + src + (" (--debug)" if debug else "") + " */\n" + body
    with open(argv[2], "w", encoding="utf-8", newline="\n") as f:
        f.write(out)


if __name__ == "__main__":
    main(sys.argv[1:])
