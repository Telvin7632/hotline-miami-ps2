"""Шифрування GameMaker 6/7: таблиця перестановки байтів, згенерована з seed.

Алгоритм генерації (перевірено на HotlineMiami_Original.exe):
    a = 6 + seed % 250, b = seed // 250
    table = [0..255]; для i у 1..10000: j = (i*a + b) % 254 + 1; swap(table[j], table[j+1])

Застосування в Hotline Miami:
  * зовнішній шар (увесь потік ігрових даних): seed зберігається у файлі,
    plain[k] = (rev[enc[k]] - k) & 0xFF, де k — абсолютний зсув у розпакованому блоці;
  * внутрішній шар (тіло кожного скрипта після zlib): фіксований seed 12345,
    enc = table[plain] (без позиційного зсуву).
"""

SCRIPT_SEED = 12345


def swap_table(seed: int) -> bytes:
    a = 6 + seed % 250
    b = seed // 250
    t = list(range(256))
    for i in range(1, 10001):
        j = (i * a + b) % 254 + 1
        t[j], t[j + 1] = t[j + 1], t[j]
    return bytes(t)


def reverse_table(table: bytes) -> bytes:
    rev = bytearray(256)
    for i, v in enumerate(table):
        rev[v] = i
    return bytes(rev)


def decrypt_positional(data: bytes, start: int, seed: int) -> bytes:
    """plain[k] = (rev[data[start+k]] - (start+k)) & 0xFF для k у [0, len-start)."""
    rev = reverse_table(swap_table(seed))
    body = data[start:].translate(rev)
    out = bytearray(len(body))
    # Віднімання позиції періодичне з кроком 256 — обробляємо 256 зрізів через translate.
    for r in range(256):
        shift = (start + r) & 0xFF
        sub = bytes(((x - shift) & 0xFF) for x in range(256))
        out[r::256] = body[r::256].translate(sub)
    return bytes(out)


_SCRIPT_DEC = reverse_table(swap_table(SCRIPT_SEED))


def decode_script_body(raw: bytes) -> bytes:
    """Тіло скрипта після zlib: 4 байти довжини + код, усе під підстановкою seed 12345."""
    plain = raw.translate(_SCRIPT_DEC)
    n = int.from_bytes(plain[:4], "little")
    code = plain[4:]
    if n != len(code):
        raise ValueError(f"script length mismatch: header {n}, actual {len(code)}")
    return code
