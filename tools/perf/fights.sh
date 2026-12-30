#!/usr/bin/env bash
# fights.sh A.elf B.elf — три бої abab.sh (rmHouse4Right, метро, Overdose) по одному прогону кожної збірки, ≈ 8 хв.
# SCENES="house od4" — лише ці. Швидка перевірка, що зміна не сповільнила інших сцен; для прийняття дрібних змін (< 0.1 мс) — повний abab.sh.
set -euo pipefail
cd "$(dirname "$0")/../.."
[ $# = 2 ] || { sed -n 2,3p "$0"; exit 2; }
for s in ${SCENES:-house metro od4}; do
    case $s in
        od4) until='stat f=4740'; args="--goto 340:rmApartment2Entrance --replay od4.rec --ff 3400 --slow 16000 --hash-every 60" ;;
        metro) until='stat f=2580'; args="--replay alley_hobo.rec --goto 900:rmTrainstationEntrance --hash-every 60" ;;
        house) until='stat f=1260'; args="--autoA 20 --goto 340:#59 --carry 400:#57 --hash-every 60" ;;
    esac
    k=0
    for e in "$1" "$2"; do
        k=$((k + 1))
        cp -u tools/scenarios/od4.rec tools/scenarios/alley_hobo.rec "$(dirname "$e")/"
        rm -f "build/ps2link/ft_${s}_$k.log"
        tools/run_ps2link.sh --elf "$e" --seconds 300 --until "$until" --reset-after --log "build/ps2link/ft_${s}_$k.log" --args "$args" > "build/ps2link/ft_${s}_$k.txt" 2>&1 || true
        [ -s "build/ps2link/ft_${s}_$k.log" ] || { echo "$s: запуск $e не вдався:" >&2; tail -n 2 "build/ps2link/ft_${s}_$k.txt" >&2; exit 1; }
        sleep 7
    done
    python3 -I - $s <<'P'
import re, sys
s = sys.argv[1]


def rd(k):
    h, w, f = {}, {}, {}
    for ln in open(f"build/ps2link/ft_{s}_{k}.log", errors="replace"):
        for rx, d, g in ((r"shash f=(\d+) h=(\w+)", h, str), (r"stat f=(\d+) ee_avg=(\d+)", w, int), (r"gs f=(\d+) fps10=(\d+)", f, int)):
            m = re.search(rx, ln)
            if m:
                d[int(m[1])] = g(m[2])
    return h, w, f


a, b = rd(1), rd(2)
lo = {"house": 480, "metro": 1020, "od4": 3480}[s]
k = [x for x in a[1] if x in b[1] and x in a[2] and x in b[2] and x >= lo]
hk = [x for x in a[0] if x in b[0]]
if not k:
    sys.exit(f"{s}: немає спільних вікон — див. build/ps2link/ft_{s}_*.log")
av = lambda d: sum(d[x] for x in k) / len(k)
print(f"{s}: ee {av(a[1]) / 1000:.2f} → {av(b[1]) / 1000:.2f} мс; найгірше вікно {max(a[1][x] for x in k) / 1000:.2f} → {max(b[1][x] for x in k) / 1000:.2f};"
      f" fps {av(a[2]) / 10:.1f} → {av(b[2]) / 10:.1f} (найменший {min(a[2][x] for x in k) / 10:.1f} → {min(b[2][x] for x in k) / 10:.1f});"
      f" хешів {len(hk)}, розбіжностей {sum(a[0][x] != b[0][x] for x in hk)}", flush=True)
P
done
