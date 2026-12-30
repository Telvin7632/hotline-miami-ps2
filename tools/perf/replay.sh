#!/usr/bin/env bash
# replay.sh — короткий запис автора на справжній PS2: середній ee_avg і fps вікон та збіг хешів стану з грою автора.
#
#   tools/perf/replay.sh [-e "ключі гри"] A.elf [B.elf …]      — ELF збірок DEBUG=1, по черзі; той самий ELF двічі — повтор
#   REC=disco2 FF=4500 F0=4560 F1=5580 MODE=3                  — запис із build/ps2link/rec, перемотування, вікна, режим екрана
#   VER="18 19"                                                — номер HMREC для кожного ELF по черзі (копія запису): той самий ввід із
#                                                                живою семантикою збірки, а не з тодішньою; хеші з грою автора тоді не
#                                                                збігаються. Спершу перевірити на ПК, що гра з обома номерами однакова
#
# Типово — бій на танцполі диско (rmHouse3Basement), ≈ 80 с на прогін. Напр. профіль: -e "--sample 4900-5300", кадри
# з відеопам'яті: -e "--vshots 4560-5460/100:vA_"; fps без журналу, як у release: -e "--quiet 4560-5580". Журнали — build/ps2link/rp_ЗАПИС_НОМЕР_ELF.log.
set -euo pipefail
cd "$(dirname "$0")/../.."
extra=""
if [ "${1:-}" = -e ]; then extra=$2; shift 2; fi
[ $# -ge 1 ] || { sed -n 2,12p "$0"; exit 2; }
REC=${REC:-disco2} FF=${FF:-4500} F0=${F0:-4560} F1=${F1:-5580} MODE=${MODE:-3}
src=build/ps2link/rec n=0
read -r -a vers <<< "${VER:-}"
[ ${#vers[@]} = 0 ] || [ ${#vers[@]} = $# ] || { echo "VER: ${#vers[@]} номерів на $# ELF" >&2; exit 2; }
for elf in "$@"; do
    n=$((n + 1)); name=$(basename "$elf" .elf); dir=$(dirname "$elf"); ver=${vers[n - 1]:-}
    log=build/ps2link/rp_${REC}${ver:+v$ver}_${n}_$name.log
    # host: — тека ELF; збереження — початкове (гра з --replay його не пише, але копія свіжа щоразу)
    cp "$src/$REC.rec" "$dir/rp.rec"; cp "$src/$REC.start.dat" "$dir/rp.dat"
    if [ -n "$ver" ]; then sed -i "1s/^HMREC [0-9]*/HMREC $ver/" "$dir/rp.rec"; fi
    for x in vol ach; do if [ -f "$src/$REC.start.dat.$x" ]; then cp "$src/$REC.start.dat.$x" "$dir/rp.dat.$x"; fi; done
    rm -f "$log"
    tools/run_ps2link.sh --elf "$elf" --seconds 300 --until "stat f=($F1|$((F1 + 60)))" --log "$log" \
        --args "--mode $MODE --replay rp.rec --save rp.dat --ff $FF --hash-every 60 $extra" > "${log%.log}.txt" 2>&1 || true
    [ -s "$log" ] || { echo "$name: запуск не вдався:" >&2; tail -n 2 "${log%.log}.txt" >&2; exit 1; }
    python3 -I - "$name" "$log" "$src/$REC.log" "$F0" "$F1" <<'P'
import re, sys
name, log, ref, f0, f1 = *sys.argv[1:4], int(sys.argv[4]), int(sys.argv[5])


def rd(p):
    h, ee, fps = {}, {}, {}
    for ln in open(p, errors="replace"):
        for rx, d, g in ((r"shash f=(\d+) h=(\w+)", h, str), (r"stat f=(\d+) ee_avg=(\d+)", ee, int), (r"gs f=(\d+) fps10=(\d+)", fps, int)):
            m = re.search(rx, ln)
            if m:
                d[int(m[1])] = g(m[2])
    return h, ee, fps


rh, _, _ = rd(ref)
h, ee, fps = rd(log)
common = [f for f in h if f in rh]
bad = sorted(f for f in common if h[f] != rh[f])
w = [v for f, v in ee.items() if f0 <= f <= f1]
q = [v / 10 for f, v in fps.items() if f0 <= f <= f1 and v]
if not w:
    sys.exit(f"{name}: вікон {f0}-{f1} немає — див. {log}")
qt = re.findall(r"quiet f=(\S+) fps10=(\d+) ee_avg=(\d+) ee_max=(\d+)", open(log, errors="replace").read())
for win, f10, avg, top in qt:   # -e "--quiet F0-F1": без журналу, як у release
    print(f"{name}: тихо {win}: ee {int(avg) / 1000:.3f} мс, найдовший кадр {int(top) / 1000:.1f}, fps {int(f10) / 10:.1f}")
if qt:
    sys.exit()
print(f"{name}: ee {sum(w) / len(w) / 1000:.3f} мс (вікон {len(w)}, {min(w)}…{max(w)} мкс); fps {len(q) / sum(1 / x for x in q):.1f}"
      f" ({min(q):.1f}…{max(q):.1f}); хешів {len(common)}, розбіжностей {len(bad)}{' з кадру %d' % bad[0] if bad else ''}")
P
    sleep 6
done
