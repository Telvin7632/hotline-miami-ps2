#!/usr/bin/env bash
# abab.sh — ABAB двох ELF на справжній PS2 (PS2Link) на трьох сценах: бій Overdose (od4), метро, rmHouse4Right.
#
#   tools/perf/abab.sh ТЕГ A.elf B.elf [СЦЕНА…]     — шляхи до ELF (збірки DEBUG=1); сцени: od4 metro house (типово всі)
#
# Журнали — build/ps2link/ТЕГ_СЦЕНА_{A1,B1,A2,B2}.log, зведення — tools/perf/abcmp.py ТЕГ. Прогін усіх сцен ≈ 40 хв.
set -euo pipefail
cd "$(dirname "$0")/../.."
[ $# -ge 3 ] || { sed -n 2,7p "$0"; exit 2; }
tag=$1 A=$2 B=$3
shift 3
scenes=("$@")
[ ${#scenes[@]} -gt 0 ] || scenes=(od4 metro house)
for e in "$A" "$B"; do
    [ -f "$e" ] || { echo "немає $e" >&2; exit 1; }
    # host: читає файли з теки ELF, тож записи вводу мають лежати поруч
    cp -u tools/scenarios/od4.rec tools/scenarios/alley_hobo.rec "$(dirname "$e")/"
done
for scene in "${scenes[@]}"; do
    case "$scene" in
        od4)   until='stat f=4740'; args="--goto 340:rmApartment2Entrance --replay od4.rec --ff 3400 --slow 16000 --hash-every 60" ;;
        metro) until='stat f=2580'; args="--replay alley_hobo.rec --goto 900:rmTrainstationEntrance --hash-every 60" ;;
        house) until='stat f=1260'; args="--autoA 20 --goto 340:#59 --carry 400:#57 --hash-every 60" ;;
        *) echo "невідома сцена: $scene" >&2; exit 2 ;;
    esac
    for r in A1 B1 A2 B2; do
        e=$A; [ "${r:0:1}" = B ] && e=$B
        tools/run_ps2link.sh --elf "$e" --seconds 400 --until "$until" --reset-after \
            --log "build/ps2link/${tag}_${scene}_$r.log" --args "$args" || echo "== ${scene} $r: код $?" >&2
        sleep 8   # без паузи наступний прогін не стартує
    done
done
python3 -I tools/perf/abcmp.py "$tag"
