#!/bin/bash
# Набір кадрів hm_gssim для перевірки «оптимізація без зміни картинки» (docs/TOOLS.md, розділ 2).
# Використання: tools/scenarios/gssim_shots.sh БІНАРНИК КАТАЛОГ
#   базові кадри: зібрати HEAD (git stash; make -f Makefile.pc build/pc/hm_gssim; cp ...; git stash pop),
#   зняти обидва набори й порівняти: for f in A/*.ppm; do cmp -s $f B/${f##*/} || echo $f; done
# Бій (туторіал, сценарій tutorial_combat.txt, кадри одразу після штампів крові 1170/1822/2097), він же з --late
# і --rtz, метро 690, кімната сну 1400, заставки й меню 100/250/600. Запуски паралельні (~5 хв).
# Код виходу: 1 — якийсь запуск завершився з помилкою або знімків не 21.
# EXTRA="ключі" — додати до кожного запуску (напр. EXTRA="--kick-kb 16": черга частинами, R1.9.1 (б)).
BIN=$(realpath "$1"); O=$(realpath -m "$2"); mkdir -p "$O"
cd "$(dirname "$0")/../.." || exit 1
C=$(cat tools/scenarios/tutorial_combat.txt)
sh() { local pre=$1; shift; local a=""; for f in "$@"; do a="$a --shot $f:$O/${pre}_$f.ppm"; done; echo "$a"; }
"$BIN" 2401 --autoA 20 --layout ps --quiet --press "$C" $EXTRA $(sh combat 950 1170 1300 1800 1822 2097 2100 2400) > "$O/combat.log" 2>&1 &
"$BIN" 2401 --autoA 20 --layout ps --quiet --late --press "$C" $EXTRA $(sh late 1170 1822 2097 2400) > "$O/late.log" 2>&1 &
"$BIN" 2401 --autoA 20 --layout ps --quiet --rtz --press "$C" $EXTRA $(sh rtz 1170 1822 2097 2400) > "$O/rtz.log" 2>&1 &
"$BIN" 691 --autoA 20 --quiet --goto 340:rmTrainstationEntrance $EXTRA $(sh metro 690) > "$O/metro.log" 2>&1 &
"$BIN" 1401 --press LY=32767@360-560 --autoA 30 --quiet --goto 340:rmDream1 $EXTRA $(sh dream 1400) > "$O/dream.log" 2>&1 &
"$BIN" 601 --quiet $EXTRA $(sh intro 100 250 600) > "$O/intro.log" 2>&1 &
rc=0
for p in $(jobs -p); do wait "$p" || rc=1; done
n=$(ls "$O"/*.ppm | wc -l)
echo "$n"
[ "$rc" = 0 ] && [ "$n" = 21 ] || { echo "gssim_shots: невдалий запуск або знімків не 21 (журнали — $O/*.log)" >&2; exit 1; }
