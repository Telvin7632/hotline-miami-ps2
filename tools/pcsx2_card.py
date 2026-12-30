#!/usr/bin/env python3
"""Порожня відформатована карта пам'яті 8 МБ для PCSX2 (D-91): python3 -I tools/pcsx2_card.py КАРТА.ps2 [--list]

Для перевірки збережень у тестовому профілі tools/run_pcsx2.sh: гра карт не форматує, а нова карта PCSX2 — невідформатована.
Наявний файл не змінюється. --list — теки й файли карти (читання FAT, як у консолі), --get ШЛЯХ — вміст файла в stdout.

Формат: сторінка — 512 байтів і 16 службових (ECC по 3 байти на кожні 128), кластер — 2 сторінки; суперблок, таблиця таблиць FAT
у кластері 8, FAT у 9…40, дані — з 41-го.
"""
import os
import struct
import sys

PAGE, SPARE, PAGES = 512, 16, 16384
CLUSTERS, DATA, LAST = PAGES // 2, 41, 8135
FREE, END = 0x7FFFFFFF, 0xFFFFFFFF


def ecc(chunk: bytes) -> bytes:
    col, l0, l1 = 0x77, 0x7F, 0x7F
    for i, b in enumerate(chunk):
        for bit, m in enumerate((0x55, 0x33, 0x0F, 0x00, 0xAA, 0xCC, 0xF0)):
            col ^= (bin(b & m).count("1") & 1) << bit
        if bin(b).count("1") & 1:
            l0 ^= ~i
            l1 ^= i
    return bytes((col, l0 & 0x7F, l1 & 0x7F))


def blank() -> bytes:
    card = [None] * CLUSTERS   # None — стертий кластер
    sup = b"Sony PS2 Memory Card Format 1.2.0.0".ljust(40, b"\0")
    sup += struct.pack("<HHHHIIIIII", PAGE, 2, 16, 0xFF00, CLUSTERS, DATA, LAST, 0, 1023, 1022)
    sup = sup.ljust(0x50, b"\0") + struct.pack("<32I", 8, *[0] * 31) + struct.pack("<32i", *[-1] * 32) + bytes((2, 0x2B))
    card[0] = sup.ljust(1024, b"\0")
    card[8] = struct.pack("<256I", *range(9, 41), *[END] * 224)
    fat = [END] + [FREE] * (LAST - 1) + [END] * (32 * 256 - LAST)
    for k in range(32):
        card[9 + k] = struct.pack("<256I", *fat[k * 256:k * 256 + 256])
    t = bytes((0, 0, 0, 0, 1, 1)) + struct.pack("<H", 2026)
    entry = lambda mode, n, name: (struct.pack("<HHI", mode, 0, n) + t + bytes(8) + t + bytes(32) + name).ljust(512, b"\0")
    card[DATA] = entry(0x8427, 2, b".") + entry(0xA426, 0, b"..")
    out = bytearray()
    for c in card:
        for p in range(2):
            if c is None:
                out += b"\xff" * (PAGE + SPARE)
                continue
            d = c[p * PAGE:(p + 1) * PAGE]
            out += d + b"".join(ecc(d[k:k + 128]) for k in range(0, PAGE, 128)) + bytes(4)
    return bytes(out)


class Card:
    def __init__(self, raw: bytes):
        self.raw = raw

    def cluster(self, n: int) -> bytes:
        at = n * 2 * (PAGE + SPARE)
        return self.raw[at:at + PAGE] + self.raw[at + PAGE + SPARE:at + 2 * PAGE + SPARE]

    def chain(self, n: int) -> bytes:
        out = b""
        while True:
            out += self.cluster(DATA + n)
            v, = struct.unpack_from("<I", self.cluster(9 + n // 256), n % 256 * 4)
            if v == END:
                return out
            n = v & 0x7FFFFFFF

    def files(self, n=0, count=None, path=""):
        d = self.chain(n)
        count = struct.unpack_from("<I", d, 4)[0] if count is None else count
        for k in range(2, count):
            mode, _, size = struct.unpack_from("<HHI", d, k * 512)
            first, = struct.unpack_from("<I", d, k * 512 + 16)
            name = path + "/" + d[k * 512 + 64:k * 512 + 96].split(b"\0")[0].decode("latin-1")
            if not mode & 0x8000:
                continue
            if mode & 0x20:
                yield name, None
                yield from self.files(first, size, name)
            else:
                yield name, self.chain(first)[:size] if size else b""


def main(argv) -> int:
    if not argv:
        raise SystemExit(__doc__)
    if not os.path.exists(argv[0]):
        with open(argv[0], "wb") as f:
            f.write(blank())
        print("[pcsx2_card] створено", argv[0])
    if len(argv) > 1:
        with open(argv[0], "rb") as f:
            files = list(Card(f.read()).files())
        if argv[1] == "--get":
            sys.stdout.buffer.write(dict(files)[argv[2]])
        else:
            for name, d in files:
                print("тека " if d is None else "%6d" % len(d), name)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
