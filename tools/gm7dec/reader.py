"""Послідовний читач little-endian потоку GameMaker."""

import struct
import zlib

TEXT_ENCODING = "cp1252"  # Windows-гра; рядки GML у файлі — однобайтові


class FormatError(Exception):
    pass


class Reader:
    def __init__(self, data: bytes, pos: int = 0):
        self.data = data
        self.pos = pos

    def i32(self) -> int:
        if self.pos + 4 > len(self.data):
            raise FormatError(f"read past end at {self.pos}")
        v = struct.unpack_from("<i", self.data, self.pos)[0]
        self.pos += 4
        return v

    def u32(self) -> int:
        v = struct.unpack_from("<I", self.data, self.pos)[0]
        self.pos += 4
        return v

    def f64(self) -> float:
        v = struct.unpack_from("<d", self.data, self.pos)[0]
        self.pos += 8
        return v

    def ints(self, n: int) -> list:
        v = list(struct.unpack_from(f"<{n}i", self.data, self.pos))
        self.pos += 4 * n
        return v

    def blob(self) -> bytes:
        n = self.i32()
        if n < 0 or self.pos + n > len(self.data):
            raise FormatError(f"bad blob length {n} at {self.pos - 4}")
        v = self.data[self.pos:self.pos + n]
        self.pos += n
        return v

    def zblob(self) -> bytes:
        return zlib.decompress(self.blob())

    def str(self) -> str:
        return self.blob().decode(TEXT_ENCODING, errors="replace")

    def expect(self, value: int, what: str) -> None:
        got = self.i32()
        if got != value:
            raise FormatError(f"{what}: expected {value}, got {got} at {self.pos - 4}")
