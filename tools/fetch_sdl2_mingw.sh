#!/bin/bash
# Завантажує офіційний архів SDL2 для mingw (libsdl-org, GitHub) у build/third_party/ і перевіряє SHA-256.
# Потрібен для Makefile.win (нативна Windows-збірка hm_sdl.exe). Повторний запуск нічого не робить.
set -euo pipefail
cd "$(dirname "$0")/.."
VER=2.30.12
SHA=dddafbf0705a8cbe1f97c69680886ce147ed4d38f1d04e03523681298e081b0f
DL=build/third_party/sdl2_dl
DST=build/third_party/sdl2
ARC=$DL/SDL2-devel-$VER-mingw.tar.gz
if [ -f "$DST/SDL2-$VER/x86_64-w64-mingw32/lib/libSDL2.dll.a" ]; then exit 0; fi
mkdir -p "$DL" "$DST"
[ -f "$ARC" ] || curl -fL -o "$ARC" "https://github.com/libsdl-org/SDL/releases/download/release-$VER/SDL2-devel-$VER-mingw.tar.gz"
echo "$SHA  $ARC" | sha256sum -c -
tar -xzf "$ARC" -C "$DST"
echo "[fetch_sdl2] SDL2 $VER → $DST/SDL2-$VER"
