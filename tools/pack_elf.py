#!/usr/bin/env python3
"""Стиснути ELF гри (R9): python3 -I tools/pack_elf.py ГРА.elf ЗАПАКОВАНА.elf [--base 0x1800000]

З флешки (USB 1.1, ≈ 0.95 МБ/с) завантаження — це передусім розмір ELF. Результат — звичайний ELF: розпакувальник (tools/ps2pack: стиснутий образ
і код, що кладе гру на її місце й передає їй керування). Адреса розпакувальника мусить бути вища за кінець гри з .bss — інакше помилка тут, а не
зависання на консолі. Потрібен той самий тулчейн, що й для збірки (PS2SDK).
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
RAM_END = 0x02000000


def load_image(path):
    """(адреса, байти, кінець разом із .bss, точка входу) єдиного сегмента PT_LOAD"""
    with open(path, "rb") as f:
        d = f.read()
    if d[:7] != b"\x7fELF\x01\x01\x01":
        raise SystemExit(f"pack_elf: {path} — не 32-бітний little-endian ELF")
    entry, phoff = struct.unpack_from("<II", d, 24)
    phsize, phnum = struct.unpack_from("<HH", d, 42)
    segs = []
    for k in range(phnum):
        kind, off, va, _, fsz, msz = struct.unpack_from("<IIIIII", d, phoff + k * phsize)
        if kind == 1 and fsz:
            segs.append((va, d[off:off + fsz], va + msz))
    if len(segs) != 1 or len(segs[0][1]) == 0:
        raise SystemExit(f"pack_elf: {path} — сегментів PT_LOAD {len(segs)}, очікувався один")
    return (*segs[0], entry)


def deflate(data):
    c = zlib.compressobj(9, zlib.DEFLATED, -zlib.MAX_WBITS, 9)
    return c.compress(data) + c.flush()


def pack(src, dst, base):
    va, image, end, entry = load_image(src)
    if end > base:
        raise SystemExit(f"pack_elf: гра до 0x{end:x} перекриває розпакувальник (0x{base:x})")
    z = deflate(image)
    sdk = os.environ.get("PS2SDK", "/usr/local/ps2dev/ps2sdk")
    dev = os.environ.get("PS2DEV", "/usr/local/ps2dev")
    cc = shutil.which("mips64r5900el-ps2-elf-gcc") or os.path.join(dev, "ee/bin/mips64r5900el-ps2-elf-gcc")
    stub = os.path.join(HERE, "ps2pack")
    with tempfile.TemporaryDirectory() as tmp:
        for name, data in (("data.z", z), ("info.bin", struct.pack("<4I", len(z), va, len(image), entry))):
            with open(os.path.join(tmp, name), "wb") as f:
                f.write(data)
        out = os.path.join(tmp, "out.elf")
        subprocess.run([cc, "-D_EE", "-G0", "-O2", "-Wall", "-std=gnu99", "-nostartfiles", "-s", f"-I{sdk}/ports/include", f"-Wa,-I{tmp}",
                        "-T" + os.path.join(stub, "stub.ld"), f"-Wl,--defsym=PK_BASE=0x{base:x}", "-Wl,-zmax-page-size=128",
                        os.path.join(stub, "start.S"), os.path.join(stub, "stub.c"), f"-L{sdk}/ports/lib", f"-L{sdk}/ee/lib", "-lz", "-lc", "-lkernel",
                        "-o", out], check=True)
        top = load_image(out)[2]
        if top > RAM_END - 0x20000:
            raise SystemExit(f"pack_elf: розпакувальник закінчується на 0x{top:x} — не лишається місця до кінця RAM")
        shutil.copyfile(out, dst)
    return len(image), os.path.getsize(dst)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("src")
    ap.add_argument("dst")
    ap.add_argument("--base", type=lambda s: int(s, 0), default=0x1800000)
    a = ap.parse_args()
    n, m = pack(a.src, a.dst, a.base)
    print(f"[pack_elf] {a.dst}: {n} → {m} байтів ({100 * m // n} %)")


if __name__ == "__main__":
    sys.exit(main())
