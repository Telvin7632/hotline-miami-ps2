#!/bin/bash
# Нативний hm_sdl.exe у Windows (геймпад через SDL напряму): збірка Makefile.win, копія exe, SDL2.dll і даних
# build/game (textures.bin, masks.bin, sfx.bin, music/) у D:\ps2\hm_pc (каталог автора для PS2-інструментів) і запуск звідти.
#   tools/run_win.sh --scale 0.75 --layout ps --goto 900:rmTrainstationEntrance --record rec1.txt
# Запис (--record) лягає в D:\ps2\hm_pc; для --replay у WSL: /mnt/d/ps2/hm_pc/rec1.txt.
set -euo pipefail
cd "$(dirname "$0")/.."
make -f Makefile.win -j"$(nproc)"
DST=${HM_WIN_DIR:-/mnt/d/ps2/hm_pc}
mkdir -p "$DST/build/game"
cp -u build/win/hm_sdl.exe build/win/SDL2.dll "$DST/"
cp -u build/game/textures.bin build/game/masks.bin build/game/sfx.bin "$DST/build/game/"
if [ -d build/game/music ]; then mkdir -p "$DST/build/game/music"; cp -u build/game/music/*.hms "$DST/build/game/music/"; fi
cd "$DST"
exec ./hm_sdl.exe "$@"
