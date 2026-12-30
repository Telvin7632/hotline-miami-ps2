#!/usr/bin/env bash
# build_all.sh — повна збірка нового рушія з чистої копії гри одним викликом (R1.8.4):
#   extract_all (build/extracted) → make gen (build/game) → тести gm7dec → PC (hm_headless, hm_sdl, hm_gssim) →
#   тести tools/tests і gmlc → PS2 (build/ps2/hm_engine.elf) → nmcheck (немає double-хелперів).
#
#   tools/build_all.sh [--clean] [--exe ШЛЯХ] [--wad КАТАЛОГ] [--no-ps2] [--jobs N]
#
#   --clean   спершу видалити похідні каталоги (build/extracted, build/game і те, що видаляє clean кожного Makefile;
#             записи .rec зберігаються в build/ps2link/rec); знімки build/shots та інше в build/ не чіпаються
#   --exe     HotlineMiami_Original.exe (типово raw_dump/HotlineMiami_Original.exe — копія користувача, поза git)
#   --wad     каталог WAD-порту (типово raw_dump/wad_assets/GL; якщо його немає — без звірки з WAD)
#   --no-ps2  без PS2-збірки (немає PS2SDK)
# Будь-який невдалий крок зупиняє скрипт з ненульовим кодом.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
EXE="raw_dump/HotlineMiami_Original.exe"
WAD="raw_dump/wad_assets/GL"
CLEAN=0
PS2=1
JOBS="$(nproc 2>/dev/null || echo 4)"
while [ $# -gt 0 ]; do
    case "$1" in
        --clean) CLEAN=1 ;;
        --exe) EXE="$2"; shift ;;
        --wad) WAD="$2"; shift ;;
        --no-ps2) PS2=0 ;;
        --jobs) JOBS="$2"; shift ;;
        *) echo "невідомий ключ: $1" >&2; exit 2 ;;
    esac
    shift
done

step() { printf '\n=== %s\n' "$*"; }

[ -f "$EXE" ] || { echo "немає $EXE (потрібна власна копія гри, «bring your own copy»)" >&2; exit 1; }
# тести gm7dec читають exe / WAD зі змінних HM_EXE / HM_WAD (інакше — raw_dump/…, і без нього тести пропускаються)
export HM_EXE="$(cd "$(dirname "$EXE")" && pwd)/$(basename "$EXE")"
[ -e "$WAD" ] && export HM_WAD="$(cd "$(dirname "$WAD")" && pwd)/$(basename "$WAD")"

if [ "$CLEAN" = 1 ]; then
    step "очищення похідних каталогів"
    rm -rf build/extracted build/game
    make -f Makefile.pc clean
    make -f Makefile.win clean
    make -f Makefile.ps2 clean
fi

step "1/6 канонічні дані з exe → build/extracted"
if [ -e "$WAD" ]; then
    python3 -I tools/gm7dec/extract_all.py "$EXE" --wad "$WAD"
else
    echo "(WAD-порту немає: $WAD — без звірки)"
    python3 -I tools/gm7dec/extract_all.py "$EXE"
fi

step "2/6 транспіляція й дані рантайму → build/game"
make -f Makefile.pc gen

step "3/6 тести tools/gm7dec"
python3 -I -m unittest discover -s tools/gm7dec/tests 2>&1 | tee build/gm7dec_tests.log
# пропущені тести (немає exe / WAD) — не «пройдено»: з exe пропускається лише звірка з WAD, коли його немає
if grep -q "skipped" build/gm7dec_tests.log && [ -e "$WAD" ]; then echo "тести gm7dec пропущено" >&2; exit 1; fi

step "4/6 PC-збірка"
make -f Makefile.pc -j"$JOBS"

step "5/6 тести tools/tests і tools/gmlc (зокрема виконання, димовий, усі кімнати)"
# після ПК-збірки: test_trim_rec запускає build/pc/hm_headless
python3 -I -m unittest discover -s tools/tests
python3 -I -m unittest discover -s tools/gmlc/tests

if [ "$PS2" = 1 ]; then
    step "6/6 PS2-збірка і перевірка на double"
    : "${PS2DEV:=/usr/local/ps2dev}"
    export PS2DEV PS2SDK="${PS2SDK:-$PS2DEV/ps2sdk}" GSKIT="${GSKIT:-$PS2DEV/gsKit}"
    export PATH="$PATH:$PS2DEV/bin:$PS2DEV/ee/bin"
    make -f Makefile.ps2 -j"$JOBS"
    make -f Makefile.ps2 nmcheck
else
    step "6/6 PS2 пропущено (--no-ps2)"
fi

step "готово"
ls -la build/pc/hm_headless build/pc/hm_sdl build/pc/hm_gssim
[ "$PS2" = 1 ] && ls -la build/ps2/hm_engine.elf
exit 0
