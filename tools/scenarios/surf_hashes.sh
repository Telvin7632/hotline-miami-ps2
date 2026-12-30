#!/bin/bash
# Хеші програмних поверхонь (hm_gssim --soft-surf --surf-hash) на маршрутах із запіканням підлоги (scrSurfaceTiles),
# рестартом кімнати й штампами крові (бій туторіалу) — перевірка «оптимізація soft_surf без зміни вмісту».
# Використання: tools/scenarios/surf_hashes.sh БІНАРНИК_hm_gssim > файл; порівнювати з виводом базової збірки (diff).
# Код виходу: 1 — якийсь запуск завершився з помилкою або без рядків surfhash (порожній вивід двох збірок «збігся» б).
cd "$(dirname "$0")/../.." || exit 1
E=$(realpath "$1")
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
h() { local name=$1; shift; "$E" "$@" --soft-surf --quiet > "$T/$name.log" 2>&1 || echo "$name: код $?" >> "$T/failed"; }
h 1_house4right 700 --autoA 20 --goto 340:rmHouse4Middle --carry 400:#57 --surf-hash 330-700 &
h 2_metro       700 --autoA 20 --goto 340:rmTrainstationEntrance --surf-hash 330-700 &
h 3_police      700 --autoA 20 --goto 340:rmPoliceHQFloor1 --carry 400:#54 --carry 520:#56 --surf-hash 330-700 &
h 4_basement    700 --autoA 20 --goto 340:rmHouse3Downstairs --carry 400:#36 --surf-hash 330-700 &
h 5_tut_combat 2401 --autoA 20 --layout ps --press "$(cat tools/scenarios/tutorial_combat.txt)" --surf-hash 330-2400 &
wait
for f in "$T"/*.log; do
    n=$(basename "$f" .log)
    grep -aq 'surfhash' "$f" || echo "$n: немає рядків surfhash" >> "$T/failed"
    grep -a 'surfhash' "$f" | sed "s/^/$n /"
done
if [ -f "$T/failed" ]; then cat "$T/failed" >&2; exit 1; fi
