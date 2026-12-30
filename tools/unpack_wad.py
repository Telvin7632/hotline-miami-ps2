import struct
import os
import sys

def unpack_wad(wad_path, out_dir):
    with open(wad_path, 'rb') as f:
        # Перші 4 байти — зміщення даних, наступні 4 байти — кількість файлів
        data_offset, file_count = struct.unpack('<II', f.read(8))
        print(f"Початок даних: {data_offset} байт | Файлів у WAD: {file_count}")

        entries = []
        for _ in range(file_count):
            name_len = struct.unpack('<I', f.read(4))[0]
            name = f.read(name_len).decode('utf-8', errors='replace')
            size, offset = struct.unpack('<II', f.read(8))
            entries.append((name, size, offset))

        root = os.path.realpath(out_dir)
        for name, size, offset in entries:
            # шлях із WAD — лише всередині out_dir: «\\» як роздільник, без абсолютних і «..» (аудит 2026-12-16, P2.3)
            rel = os.path.normpath(name.replace('\\', '/').lstrip('/'))
            full_path = os.path.realpath(os.path.join(root, rel))
            if rel.startswith('..') or os.path.commonpath([root, full_path]) != root:
                print(f"пропущено небезпечний шлях: {name!r}")
                continue
            os.makedirs(os.path.dirname(full_path), exist_ok=True)
            f.seek(data_offset + offset)
            with open(full_path, 'wb') as out_f:
                out_f.write(f.read(size))

    print(f"Успішно розпаковано {file_count} файлів у: {out_dir}")

if __name__ == '__main__':
    if len(sys.argv) < 2:
        print("Використання: python3 tools/unpack_wad.py <шлях_до_HotlineMiami_GL.wad>")
        sys.exit(1)
    unpack_wad(sys.argv[1], "raw_dump/wad_assets")