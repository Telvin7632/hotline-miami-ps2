#!/usr/bin/env python3
"""Адреса вбудованої функції GML у раннері GM 7.0 (HotlineMiami_Original.exe) — для реверсу (docs/GM7_RUNNER.md).

    python3 -I tools/gm7dec/find_builtin.py raw_dump/HotlineMiami_Original.exe path_add mp_grid_path ...

Таблиця реєстрації: `push прапорець; mov edx, <функція>; mov ecx, <аргументів>; mov eax, <рядок-назва>; call`.
Назва — рядок Delphi (refcount −1, довжина, текст, 0). Шукається адреса тексту як операнд `mov eax, imm32` (B8),
перед ним — `mov edx, imm32` (BA, адреса функції) і `mov ecx, imm32` (B9, кількість аргументів). Друкуються лише
адреси й числа з exe користувача.
"""

import struct
import sys

CODE_VA, CODE_OFF, CODE_END = 0x401000, 0x400, 0x585000   # секція CODE (docs/GM7_RUNNER.md, розділ 1)


def va(off):
    return off - CODE_OFF + CODE_VA


def operand(win, opcode, fmt, ok):
    """Операнд imm32 останньої інструкції opcode у win, для якого ok(значення); None — немає."""
    for k in range(len(win) - 5, -1, -1):
        if win[k] == opcode:
            v = struct.unpack_from(fmt, win, k + 1)[0]
            if ok(v):
                return v
    return None


def find(data, name):
    nb = name.encode()
    out = []
    pat = b"\xff\xff\xff\xff" + struct.pack("<I", len(nb)) + nb + b"\x00"
    i = data.find(pat)
    while i >= 0:
        sva = va(i + 8)
        ref = b"\xb8" + struct.pack("<I", sva)
        j = data.find(ref)
        while j >= 0:
            win = data[max(0, j - 16):j]
            # BA / B9 трапляються і всередині операндів: береться найближчий перед B8, чий операнд уміщується у вікно
            # і має сенс — адреса функції в CODE, кількість аргументів −1…16
            fn = operand(win, 0xBA, "<I", lambda v: CODE_VA <= v < CODE_END)
            argc = operand(win, 0xB9, "<i", lambda v: -1 <= v <= 16)
            out.append((sva, va(j), fn, argc))
            j = data.find(ref, j + 1)
        i = data.find(pat, i + 1)
    return out


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    with open(sys.argv[1], "rb") as f:
        data = f.read()
    for name in sys.argv[2:]:
        hits = find(data, name)
        if not hits:
            print(f"{name}: not found")
        for sva, ref, fn, argc in hits:
            print(f"{name}: str@{sva:#x} ref@{ref:#x} fn={fn and hex(fn)} argc={argc}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
