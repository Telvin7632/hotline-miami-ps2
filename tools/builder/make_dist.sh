#!/usr/bin/env bash
# make_dist.sh — скласти збирач для Windows (R9.1): build/builder/HotlinePS2Builder/ і .zip. Запускати у WSL.
#
#   tools/builder/make_dist.sh [--stage]      --stage — лише теки engine і toolchain, без .exe (перевірка через python Windows)
#
# Потрібно: build/game (make -f Makefile.pc gen), PS2SDK, x86_64-w64-mingw32-gcc, python Windows 3.14 (WIN_PY). Тулчейн і DLL — завантажені
# файли з контрольними сумами (make_dist.py: PINNED), тека — HM_BUILDER_DL (типово D:\ps2\hm_builder). У збирачі немає файлів гри.
set -euo pipefail
cd "$(dirname "$0")/../.."
WIN_PY=${WIN_PY:-/mnt/c/Users/$(cmd.exe /c 'echo %USERNAME%' 2>/dev/null | tr -d '\r')/AppData/Local/Programs/Python/Python314/python.exe}
base=${HM_BUILDER_DL:-/mnt/d/ps2/hm_builder}
stage=$base/stage/HotlinePS2Builder
[ -f build/game/objects_0.c ] || { echo "build/game is missing: make -f Makefile.pc gen" >&2; exit 1; }
rm -rf "$stage"
mkdir -p "$stage/engine/bin"
# лише файли з git, без тестів і того, що збирачу не потрібне
git ls-files tools/gm7dec tools/gmlc tools/audio tools/ps2pack tools/loc tools/pack_elf.py tools/make_iso.py tools/ps2_linkfile.py tools/unpack_wad.py tools/opl_art.py tools/repo_art.py \
    src/gm src/platform/ps2 src/platform/snd src/platform/pc lang |
    grep -vE '/tests/|/__pycache__/|^tools/gmlc/ref|^tools/loc/(build_editor|editor_template|pseudo|check|screens)|^tools/audio/win/' |
    tar -cf - -T - | tar -xf - -C "$stage/engine"
python3 -I tools/builder/recipe.py "$stage/engine/recipe.json"
python3 -I tools/builder/guides.py "$stage"
cp LICENSE THIRD_PARTY.md "$stage/"
x86_64-w64-mingw32-gcc -O2 -Wall -static -s -o "$stage/engine/bin/hm_audio.exe" tools/audio/hm_audio.c -lm
cp build/ps2_iop/hmsnd.irx "$stage/engine/bin/"
cp -r tools/builder "$base/stage/builder.new" && rm -rf "$base/stage/builder" && mv "$base/stage/builder.new" "$base/stage/builder"
(cd "$base" && "$WIN_PY" -X utf8 -I stage/builder/make_dist.py "$@")
