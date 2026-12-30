#!/usr/bin/env python3
"""Образ флешки для PCSX2 (USB → Mass Storage Device): python3 -I tools/make_usb_img.py ФАЙЛ.img ТЕКА_НА_ФЛЕШЦІ=ТЕКА_ПК …

MBR з одним розділом FAT32, довгі імена. Лише для перевірок запуску з USB в емуляторі (tools/run_pcsx2.sh --usb); справжню флешку готує
tools/copy_usb.sh. Файли лежать підряд, як після копіювання на порожню флешку. Приклад: … hm_usb.img HM=build/usb
"""
import os
import struct
import sys

SEC, SPC, PART = 512, 64, 2048   # кластер 32 КБ, розділ — з 1 МБ
CL = SEC * SPC


def lfn_sum(short):
    s = 0
    for b in short:
        s = ((s & 1) << 7) + (s >> 1) + b & 0xFF
    return s


def entries(name, idx, first, size, attr):
    """записи теки: довге ім'я + коротке «ІМ'Я~N» (унікальне за номером у теці)"""
    stem, _, ext = name.rpartition(".") if "." in name else (name, "", "")
    clean = "".join(c for c in stem.upper() if c.isalnum())
    short = (clean[:4] + "~" + format(idx, "03d")).ljust(8)[:8].encode() + ext.upper()[:3].ljust(3).encode()
    if name.upper() == name and len(stem) <= 8 and len(ext) <= 3:
        short = stem.ljust(8).encode() + ext.ljust(3).encode()
    u = name.encode("utf-16-le")
    u += b"\0\0" if len(name) % 13 else b""
    u = u.ljust((len(u) + 25) // 26 * 26, b"\xff")
    n, out = len(u) // 26, b""
    for k in range(n, 0, -1):
        c = u[(k - 1) * 26:k * 26]
        out += bytes([k | (0x40 if k == n else 0)]) + c[:10] + bytes([0x0F, 0, lfn_sum(short)]) + c[10:22] + b"\0\0" + c[22:]
    return out + short + bytes([attr]) + bytes(8) + struct.pack("<HHHHI", first >> 16, 0, 0x4000 | 33, first & 0xFFFF, size)


def main(argv):
    if len(argv) < 3 or any("=" not in a for a in argv[2:]):
        print(__doc__.strip())
        return 2
    tree = {"": {}}   # тека → {ім'я: файл на ПК або None для теки}
    for a in argv[2:]:
        dst, src = a.split("=", 1)
        parts = [p for p in dst.split("/") if p]
        for r, _, fs in os.walk(src, followlinks=True):
            rel = os.path.relpath(r, src)
            p = parts + ([] if rel == "." else rel.split(os.sep))
            for k in range(len(p)):
                tree.setdefault("/".join(p[:k]), {})[p[k]] = None
            tree.setdefault("/".join(p), {}).update({f: os.path.join(r, f) for f in sorted(fs)})
    fat, nxt, first = [0x0FFFFFF8, 0x0FFFFFFF], 2, {}

    def alloc(size):
        nonlocal nxt
        n = max(1, (size + CL - 1) // CL)
        at = nxt
        fat.extend(list(range(at + 1, at + n)) + [0x0FFFFFFF])
        nxt += n
        return at

    for d in sorted(tree):   # корінь — кластер 2
        first[d] = alloc((sum((len(n) + 12) // 13 + 1 for n in tree[d]) + 3) * 32)
    where = {f: alloc(os.path.getsize(f)) for d in sorted(tree) for f in tree[d].values() if f}
    clusters = max(nxt + 1024, 66000)   # менше 65 525 кластерів — це вже FAT16
    fat_sec = (clusters + 2) * 4 // SEC + 1
    total = 32 + 2 * fat_sec + clusters * SPC
    data = (PART + 32 + 2 * fat_sec) * SEC
    with open(argv[1], "wb") as f:
        f.truncate((PART + total) * SEC)
        mbr = bytes(446) + bytes([0, 0xFE, 0xFF, 0xFF, 0x0C, 0xFE, 0xFF, 0xFF]) + struct.pack("<II", PART, total) + bytes(48) + b"\x55\xaa"
        bpb = b"\xeb\x58\x90MSDOS5.0" + struct.pack("<HBHBHHBHHHII", SEC, SPC, 32, 2, 0, 0, 0xF8, 0, 63, 255, PART, total)
        bpb += struct.pack("<IHHIHH", fat_sec, 0, 0, 2, 1, 6) + bytes(12) + bytes([0x80, 0, 0x29]) + b"HMPS" + b"HM         FAT32   "
        bpb = bpb.ljust(510, b"\0") + b"\x55\xaa"
        info = b"RRaA" + bytes(480) + b"rrAa" + struct.pack("<II", clusters - nxt + 2, nxt) + bytes(12) + b"\0\0\x55\xaa"
        for at, d in ((0, mbr), (PART, bpb), (PART + 1, info), (PART + 6, bpb)):
            f.seek(at * SEC)
            f.write(d)
        for k in range(2):
            f.seek((PART + 32 + k * fat_sec) * SEC)
            f.write(struct.pack(f"<{len(fat)}I", *fat))
        for d in sorted(tree):
            out = b""
            if d:
                up = d.rpartition("/")[0]
                for nm, cl in ((b".", first[d]), (b"..", first[up] if up else 0)):
                    out += nm.ljust(11) + b"\x10" + bytes(8) + struct.pack("<HHHHI", cl >> 16, 0, 0x4000 | 33, cl & 0xFFFF, 0)
            for i, (nm, src) in enumerate(sorted(tree[d].items())):
                sub = f"{d}/{nm}" if d else nm
                out += entries(nm, i, where[src], os.path.getsize(src), 0x20) if src else entries(nm, i, first[sub], 0, 0x10)
            f.seek(data + (first[d] - 2) * CL)
            f.write(out)
        for src, cl in where.items():
            f.seek(data + (cl - 2) * CL)
            with open(src, "rb") as g:
                while True:
                    b = g.read(1 << 20)
                    if not b:
                        break
                    f.write(b)
    print(f"{argv[1]}: {(PART + total) * SEC / 1048576:.0f} МБ, файлів {len(where)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
