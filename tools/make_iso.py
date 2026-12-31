#!/usr/bin/env python3
"""Образ диска PS2 (R9): python3 -I tools/make_iso.py [--elf ELF] [--game ТЕКА] [--out ФАЙЛ.iso] [--no-music] [--list ФАЙЛ.iso]

ISO 9660 рівня 1 (імена 8.3), сектор 2048 байтів, без сторонніх програм — для OPL, PCSX2 і запису на DVD. Усередині: SYSTEM.CNF,
гра (HMPS_000.01), SFX.BIN, ART.BIN і MUSIC\\*.HMS. Імена файлів — за тими самими правилами, що dev_join у src/platform/snd/dev_path.h
(рівність перевіряє tools/tests/test_dev_path.py). Дати в образі сталі: з тих самих файлів виходить той самий образ.
"""
import argparse
import os
import struct
import sys

SEC = 2048
BOOT = "HMPS_000.01"
SYSTEM_CNF = f"BOOT2 = cdrom0:\\{BOOT};1\r\nVER = 1.00\r\nVMODE = NTSC\r\n".encode()
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def iso_name(rel):
    """«music/ANewMorning.hms» → «MUSIC\\ANEWMORN.HMS;1» — як dev_join на диску"""
    parts = []
    for p in rel.split("/"):
        base, dot, ext = p.partition(".")
        parts.append(base[:8].upper() + dot + ext[:3].upper())
    return "\\".join(parts) + ";1"


def both16(v):
    return struct.pack("<H", v) + struct.pack(">H", v)


def both32(v):
    return struct.pack("<I", v) + struct.pack(">I", v)


def record(name, lba, size, is_dir):
    n = len(name)
    ln = 33 + n + (n % 2 == 0)
    r = bytes([ln, 0]) + both32(lba) + both32(size) + bytes([112, 1, 1, 0, 0, 0, 0, 2 if is_dir else 0, 0, 0]) + both16(1) + bytes([n]) + name
    return r.ljust(ln, b"\0")


def directory(own, parent, entries):
    """записи теки: «.», «..», далі за абеткою; запис не перетинає межі сектора. Розмір теки — фактична довжина, а не ціле число секторів,
    як на дисках ігор: PCSX2 за полем розміру кореневої теки (рівно 2048 — CD) визначає тип диска, а CD далі ≈ 700 МБ не читає"""
    out = record(b"\0", own[0], own[1], True) + record(b"\1", parent[0], parent[1], True)
    for name, lba, size, is_dir in sorted(entries):
        r = record(name.encode("ascii"), lba, size, is_dir)
        if out and len(out) % SEC + len(r) > SEC:
            out = out.ljust((len(out) + SEC - 1) // SEC * SEC, b"\0")
        out += r
    return out + bytes(2 if len(out) % SEC == 0 else 0)   # ніколи не рівно сектор


def path_table(dirs, big):
    e = ">" if big else "<"
    out = b""
    for name, lba, parent in dirs:
        out += bytes([len(name), 0]) + struct.pack(e + "IH", lba, parent) + name + (b"\0" if len(name) % 2 else b"")
    return out


def build(out, elf, data, songs):
    """data — файли поруч із грою (sfx.bin, art.bin), songs — пісні; імена на диску — з імен файлів"""
    top = [("SYSTEM.CNF;1", SYSTEM_CNF), (BOOT + ";1", elf)] + [(iso_name(os.path.basename(p)), p) for p in data]
    mus = [(iso_name("music/" + os.path.basename(p)).split("\\")[1], p) for p in sorted(songs)]
    names = [n for n, _ in mus]
    if len(set(names)) != len(names):
        raise SystemExit(f"make_iso: equal 8.3 names: {sorted(n for n in set(names) if names.count(n) > 1)}")
    lba_pt_l, lba_pt_m, lba_root = 257, 258, 261   # як на DVD ігор: з таблицями в секторах 18–20 ROM-драйвер DVD файлів не знаходить (PCSX2, BIOS 2.00)

    def size_of(src):
        return len(src) if isinstance(src, bytes) else os.path.getsize(src)

    # розмір теки не залежить від номерів секторів — спершу рахуємо його з нулями
    root_sz = len(directory((0, 0), (0, 0), [(n, 0, 0, False) for n, _ in top] + ([("MUSIC", 0, 0, True)] if mus else [])))
    mus_sz = len(directory((0, 0), (0, 0), [(n, 0, 0, False) for n in names])) if mus else 0
    lba_mus = lba_root + (root_sz + SEC - 1) // SEC
    lba = lba_mus + (mus_sz + SEC - 1) // SEC
    files, place = [], {}
    for key, src in [(("", n), s) for n, s in top] + [(("M", n), s) for n, s in mus]:
        sz = size_of(src)
        place[key] = (lba, sz)
        files.append((lba, src, sz))
        lba += (sz + SEC - 1) // SEC
    total = (lba + 15) // 16 * 16   # DVD читається блоками по 16 секторів
    root_e = [(n, *place["", n], False) for n, _ in top] + ([("MUSIC", lba_mus, mus_sz, True)] if mus else [])
    dirs = [(b"\0", lba_root, 1)] + ([(b"MUSIC", lba_mus, 1)] if mus else [])
    pt_l, pt_m = path_table(dirs, False), path_table(dirs, True)
    date = b"2012102300000000\0"   # вихід гри; стала дата — образ відтворюваний
    pvd = b"\1CD001\1\0" + b"PLAYSTATION".ljust(32) + b"HOTLINE_PS2".ljust(32) + bytes(8) + both32(total) + bytes(32) + both16(1) + both16(1) + both16(SEC)
    pvd += both32(len(pt_l)) + struct.pack("<II", lba_pt_l, 0) + struct.pack(">II", lba_pt_m, 0) + record(b"\0", lba_root, root_sz, True)
    pvd += b" " * 128 * 3 + b"PLAYSTATION".ljust(128) + b" " * 37 * 3 + date * 2 + (b"0" * 16 + b"\0") * 2 + b"\1\0"
    with open(out, "wb") as f:
        def put(sec, data):
            f.seek(sec * SEC)
            f.write(data)
        put(16, pvd.ljust(SEC, b"\0"))
        put(17, (b"\xffCD001\1").ljust(SEC, b"\0"))
        put(lba_pt_l, pt_l)
        put(lba_pt_m, pt_m)
        put(lba_root, directory((lba_root, root_sz), (lba_root, root_sz), root_e))
        if mus:
            put(lba_mus, directory((lba_mus, mus_sz), (lba_root, root_sz), [(n, *place["M", n], False) for n in names]))
        for at, src, sz in files:
            f.seek(at * SEC)
            if isinstance(src, bytes):
                f.write(src)
            else:
                with open(src, "rb") as g:
                    left = sz
                    while left:
                        d = g.read(min(left, 1 << 20))
                        if not d:
                            raise SystemExit(f"make_iso: {src} changed while it was being copied")
                        f.write(d)
                        left -= len(d)
        f.truncate(total * SEC)
    return total * SEC


def read_dir(f, lba, size):
    f.seek(lba * SEC)
    d, p, out = f.read(size), 0, []
    while p + 33 < size:
        ln = d[p]
        if ln == 0:
            p = (p // SEC + 1) * SEC
            continue
        n = d[p + 33:p + 33 + d[p + 32]]
        if n not in (b"\0", b"\1"):
            out.append((n.decode("ascii"), *struct.unpack_from("<I4xI", d, p + 2), bool(d[p + 25] & 2)))
        p += ln
    return out


def listing(path):
    """{шлях: (сектор, розмір)} — читає образ незалежно від build()"""
    out = {}
    with open(path, "rb") as f:
        f.seek(16 * SEC)
        pvd = f.read(SEC)
        if pvd[1:6] != b"CD001":
            raise SystemExit(f"{path}: not ISO 9660")
        lba, size = struct.unpack_from("<I4xI", pvd, 156 + 2)
        for name, at, sz, is_dir in read_dir(f, lba, size):
            if is_dir:
                for n2, a2, s2, _ in read_dir(f, at, sz):
                    out[f"{name}\\{n2}"] = (a2, s2)
            else:
                out[name] = (at, sz)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--elf", default=os.path.join(ROOT, "build/ps2/hm_packed.elf"),
                    help="the compressed release by default (make packed); art.bin must come from the same build")
    ap.add_argument("--game", default=os.path.join(ROOT, "build/game"), help="folder with sfx.bin, art.bin and music/")
    ap.add_argument("--out", default=os.path.join(ROOT, "build/hotline_ps2.iso"))
    ap.add_argument("--no-music", action="store_true", help="without music (a small image for checks)")
    ap.add_argument("--list", metavar="ISO")
    a = ap.parse_args()
    if a.list:
        for n, (lba, sz) in sorted(listing(a.list).items(), key=lambda x: x[1]):
            print(f"{lba:8} {sz:11} {n}")
        return 0
    mdir = os.path.join(a.game, "music")
    songs = [] if a.no_music or not os.path.isdir(mdir) else [os.path.join(mdir, n) for n in os.listdir(mdir) if n.endswith(".hms")]
    if not songs and not a.no_music:
        print("make_iso: there is no music, the image will be without it", file=sys.stderr)
    n = build(a.out, a.elf, [os.path.join(a.game, n) for n in ("sfx.bin", "art.bin")], songs)
    print(f"{a.out}: {n / 1048576:.1f} MB, songs {len(songs)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
