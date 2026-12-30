#!/bin/bash
# Хеші повного стану гри (hm_headless --hash) на еталонних сценаріях — перевірка «поведінка не змінилась»
# (docs/ARCHITECTURE.md, розділ 4). Використання: tools/scenarios/state_hashes.sh [БІНАРНИК] (типово build/pc/hm_headless).
# Еталон — tools/scenarios/state_hashes.txt (x86_64, glibc; рядки «сценарій хеш»): код виходу 1 — є розбіжність. Хеш мав
# змінитися (нова логіка) — пояснити причину в коміті й оновити еталон: state_hashes.sh > tools/scenarios/state_hashes.txt.
# Порівняння з іншою збіркою — git worktree + make -f Makefile.pc OUT=… і її hm_headless аргументом.
# Сценарії: бій туторіалу, вбивство в метро, нижній поверх метро без вводу, відтворення запису автора, три найважчі
# кімнати R1.9.2 (маршрути входу — tools/all_rooms.py: chains()).
cd "$(dirname "$0")/../.." || exit 1
E=${1:-build/pc/hm_headless}
C=$(cat tools/scenarios/tutorial_combat.txt)
M=$(cat tools/scenarios/metro_kill.txt)
REF=tools/scenarios/state_hashes.txt
OUT=$(mktemp)
trap 'rm -f "$OUT"' EXIT
h() { local name=$1; shift; printf '%-22s %s\n' "$name" "$("$E" "$@" 2>&1 | grep -o 'state-hash frames [0-9-]*: [0-9a-f]*' | sed 's/.*: //')" | tee -a "$OUT"; }
h tutorial_combat   2401 --quiet --autoA 20 --layout ps --press "$C" --hash 0-2400
h metro_kill        1501 --quiet --goto 340:rmTrainstationEntrance --press "$M" --hash 0-1500
h downstairs        1501 --quiet --autoA 20 --goto 340:rmTrainstationEntrance --gset drawscore=0 --gset myscore=0 \
                         --gset combo=0 --carry 420:rmTrainstationDownstairs --hash 0-1500
h alley_hobo_rec    4301 --quiet --replay tools/scenarios/alley_hobo.rec --goto 900:rmTrainstationEntrance --hash 0-4300
h rmPoliceHQFloor3  1421 --quiet --autoA 20 --goto 340:#52 --carry 400:#54 --carry 520:#56 --hash 0-1420
h rmHouse4Right     1301 --quiet --autoA 20 --goto 340:#59 --carry 400:#57 --hash 0-1300
h rmHouse3Basement  1301 --quiet --autoA 20 --goto 340:#33 --carry 400:#36 --hash 0-1300
if [ -f "$REF" ] && ! diff "$REF" "$OUT" >&2; then echo "state_hashes: розбіжність з $REF" >&2; exit 1; fi
