#!/usr/bin/env bash
# run_ps2link.sh — зібрати рушій і запустити на справжній PS2 через PS2Link (мережа), журнал консолі — у файл.
#
#   tools/run_ps2link.sh                        — збірка DEBUG=1, запуск, 60 с журналу
#   tools/run_ps2link.sh --crt                  — збірка CRT=1 (240p, D-78)
#   tools/run_ps2link.sh --release              — збірка без HM_DEBUG (аргументи рушій тоді ігнорує)
#   tools/run_ps2link.sh --seconds N            — скільки секунд тримати ps2client і збирати журнал (з завантаженням ELF)
#   tools/run_ps2link.sh --args "--goto 340:rmTutorial --gsprof"
#                                               — аргументи рушію (разом ≤ 256 байтів і ≤ 15 штук; розбирає лише DEBUG=1)
#   tools/run_ps2link.sh --no-build             — без збірки
#   tools/run_ps2link.sh --log файл             — журнал (типово build/ps2link/hm_engine.log)
#   tools/run_ps2link.sh --reset-after          — після збору журналу повернути консоль у PS2Link (типово гра лишається)
#   tools/run_ps2link.sh --elf шлях.elf         — запустити готовий ELF (без збірки; напр. стара збірка з git worktree для порівняння)
#   tools/run_ps2link.sh --card                 — дозволити карту пам'яті: без ключів гри (і release, який їх ігнорує) гра читає й пише карту
#                                                 автора, тому без --args або з --release скрипт вимагає --card
#   --args "--record ім'я.rec --hash-every 60"   — запис вводу консолі (R1.9.6); після прогону копія — build/ps2link/rec/
#   --args "--save play.dat"                  — збереження гри (маски, рівні) у файлі теки ELF; з --record початкова копія —
#                                                 build/ps2link/rec/ЗАПИС.start.dat
#   --until ШАБЛОН                              — зупинити ps2client, щойно в журналі з'явився рядок із ШАБЛОНОМ (grep -E),
#                                                 не чекаючи --seconds (напр. --until '\[shot\] all done' після --vshot(s))
#   Гру завершено з меню (EXIT GAME, рядок «[ps2] quit done») — консоль сама повертається у PS2Link, прогін закінчується.
#
# Схема мережі й підводні камені — docs/TOOLS.md, розділ 4. Коротко: PS2 — $PS2_IP (192.168.1.10),
# прямий кабель; ps2client з WSL (NAT) — вихідні з'єднання працюють, `host:` читає файли з поточної теки (теки збірки).
# Вивід консолі PS2Link шле UDP на адресу ПК 192.168.1.1:18194 (Windows), тож у WSL його приносить ретранслятор
# tools/ps2link/udp_relay.py, запущений Python для Windows. Скрипт запускає його сам, а наприкінці зупиняє (за командним
# рядком процесу; чужі python.exe не чіпає). Журнал пише ретранслятор; ps2client друкує ті самі рядки в термінал.
set -euo pipefail
cd "$(dirname "$0")/.."

PS2_IP=${PS2_IP:-192.168.1.10}
WIN_PY=${WIN_PY:-/mnt/c/Users/$(cmd.exe /c 'echo %USERNAME%' 2>/dev/null | tr -d '\r')/AppData/Local/Programs/Python/Python314/python.exe}
export PS2DEV=${PS2DEV:-/usr/local/ps2dev} PS2SDK=${PS2SDK:-/usr/local/ps2dev/ps2sdk} GSKIT=${GSKIT:-/usr/local/ps2dev/gsKit}
export PATH=$PATH:$PS2DEV/bin:$PS2DEV/ee/bin

debug=1 crt=0 seconds=60 build=1 card=0 gameargs="" log=build/ps2link/hm_engine.log reset_after=0 elf="" until=""
while [ $# -gt 0 ]; do
    case "$1" in
        --release) debug=0 ;;
        --crt) crt=1 ;;
        --seconds) seconds=$2; shift ;;
        --no-build) build=0 ;;
        --args) gameargs=$2; shift ;;
        --log) log=$2; shift ;;
        --reset-after) reset_after=1 ;;
        --card) card=1 ;;
        --elf) elf=$2; build=0; shift ;;
        --until) until=$2; shift ;;
        -h|--help) sed -n 2,25p "$0"; exit 0 ;;
        *) echo "невідомий ключ: $1" >&2; exit 2 ;;
    esac
    shift
done

if [ $card = 0 ] && { [ -z "$gameargs" ] || [ $debug = 0 ]; }; then
    echo "без ключів гри (і в release) гра працює з картою пам'яті в консолі: це карта автора. Дозвіл — --card" >&2
    exit 2
fi
mk=(); [ $debug = 1 ] && mk+=(DEBUG=1); [ $crt = 1 ] && mk+=(CRT=1)
if [ $build = 1 ]; then
    [ -f build/game/textures_ps2.bin ] || make -f Makefile.pc gen
    make -f Makefile.ps2 -j"$(nproc)" "${mk[@]}"
    make -f Makefile.ps2 nmcheck "${mk[@]}"
fi
# без «$([ … ] && echo …)»: під set -e хибна остання підстановка завершувала скрипт мовчки (--release)
dir=build/ps2
if [ $crt = 1 ]; then dir+=_crt; fi
if [ $debug = 1 ]; then dir+=_debug; fi
name=hm_engine.elf
if [ -n "$elf" ]; then dir=$(dirname "$elf"); name=$(basename "$elf"); fi
[ -f "$dir/$name" ] || { echo "немає $dir/$name" >&2; exit 1; }

# аргументи: execee передає їх рушію як argv[1..]; довші за 256 байтів затирають .bss (docs/PITFALLS.md)
read -r -a argv <<< "$gameargs"
arg0=host:$name
alen=$(( ${#gameargs} + 1 + ${#arg0} ))
[ "$alen" -le 256 ] || { echo "аргументи задовгі: $alen > 256 байтів" >&2; exit 2; }
# PS2Link передає щонайбільше 16 елементів argv разом з іменем ELF, решту мовчки відкидає (перевірено 2026-11-29:
# argc=16, хвіст «objEffector,8 --hold 1500» загубився) — тож аргументів гри не більше 15
[ "${#argv[@]}" -le 15 ] || { echo "забагато аргументів: ${#argv[@]} > 15 (PS2Link передає щонайбільше 16 елементів argv)" >&2; exit 2; }

ping -c 1 -W 1 "$PS2_IP" >/dev/null || { echo "PS2 ($PS2_IP) не відповідає на ping: увімкнена й у PS2Link? адаптер Ethernet 192.168.1.1?" >&2; exit 1; }

# ретранслятор: спершу зупинити залишений попереднім запуском (інакше порт 18194 зайнятий)
stop_relay() {
    powershell.exe -NoProfile -Command "Get-CimInstance Win32_Process -Filter \"Name='python.exe'\" | Where-Object { \$_.CommandLine -like '*udp_relay.py*' } | ForEach-Object { Stop-Process -Id \$_.ProcessId -Force }" >/dev/null 2>&1 || true
}
stop_relay
# reset — до запуску ретранслятора: інакше в журнал потрапляють останні рядки попередньої гри (вона працює, доки
# консоль не скинуто; так у журнал бою CRT потрапило вікно попереднього прогону з --gsprof)
echo "[run_ps2link] reset $PS2_IP"
# --record разом із --save: гра перепише збереження, а для --replay потрібне початкове — копія поруч із записом
arec="" asave=""
for ((i = 0; i + 1 < ${#argv[@]}; i++)); do
    case "${argv[i]}" in --record) arec=${argv[i+1]#host:} ;; --save) asave=${argv[i+1]#host:} ;; esac
done
start_copy() {
    [ -n "$arec" ] && [ -n "$asave" ] && [ -f "$dir/$asave" ] || return 0
    mkdir -p build/ps2link/rec
    cp "$dir/$asave" "build/ps2link/rec/$(basename "${arec%.rec}").start.dat"
    # гучність музики входить у стан гри: без цього файла відтворення запису розійдеться в global.mvol
    for x in vol ach; do
        if [ -f "$dir/$asave.$x" ]; then cp "$dir/$asave.$x" "build/ps2link/rec/$(basename "${arec%.rec}").start.dat.$x"; fi
    done
}
start_copy
# --mc: на карті є збереження — гра починає з нього й одразу оновлює файли --save (mc_save.c); початкова копія тоді — вони
card_start=0
for x in "${argv[@]}"; do if [ "$x" = "--mc" ]; then card_start=1; fi; done
timeout 10 ps2client -h "$PS2_IP" reset || { echo "ps2client reset не вдався" >&2; exit 1; }
mkdir -p "$(dirname "$log")"
: > "$log"
wsl_ip=$(ip -4 -o addr show eth0 | awk '{print $4}' | cut -d/ -f1)
relay_py=$(wslpath -w "$(realpath tools/ps2link/udp_relay.py)")
relay_log=$(wslpath -w "$(realpath "$log")")
# cwd Windows-процесу — диск C: (UNC-шлях WSL як cwd cmd/python не приймають)
(cd /mnt/c && "$WIN_PY" -I "$relay_py" "$wsl_ip" "$relay_log" >/dev/null 2>&1) &
trap stop_relay EXIT
for _ in $(seq 50); do grep -q '\[relay\] listening' "$log" 2>/dev/null && break; sleep 0.1; done
grep -q '\[relay\] listening' "$log" || { echo "ретранслятор не запустився ($WIN_PY)" >&2; exit 1; }

sleep 3   # PS2Link після reset перезапускає мережевий стек
echo "[run_ps2link] execee host:$dir/$name ${gameargs:+($gameargs) }— $seconds с; журнал $log"
rc=0
(cd "$dir" && exec timeout "$seconds" ps2client -h "$PS2_IP" execee "host:$name" "${argv[@]}") &
cpid=$!
while kill -0 "$cpid" 2>/dev/null; do
    if [ $card_start = 1 ] && grep -q '^\[mc\] load:' "$log"; then
        card_start=0
        start_copy
    fi
    # гра через host: після EXIT GAME стоїть на останньому кадрі (main_ps2.c: quit) — без reset це виглядає як зависання
    if tail -n 40 "$log" | grep -qE '^\[ps2\] quit done'; then
        echo "[run_ps2link] гру завершено з меню — повертаю консоль у PS2Link"
        reset_after=1
        kill "$cpid" 2>/dev/null || true
        break
    fi
    if [ -n "$until" ] && grep -qE -- "$until" "$log"; then
        echo "[run_ps2link] у журналі «$until» — зупиняю ps2client"
        kill "$cpid" 2>/dev/null || true
        break
    fi
    sleep 1
done
wait "$cpid" || rc=$?
# зупинено за рядком журналу (SIGTERM, 143) — нормальне закінчення, як тайм-аут
if [ $rc = 143 ]; then rc=124; fi
# 124 — тайм-аут: для гри, що не завершується, це нормальне закінчення
[ $rc = 0 ] || [ $rc = 124 ] || echo "[run_ps2link] ps2client завершився з кодом $rc" >&2
if [ $reset_after = 1 ]; then timeout 10 ps2client -h "$PS2_IP" reset || true; fi
sleep 0.5   # останні пакети ретранслятора
stop_relay   # до sed -i: той замінює файл, і дописане ретранслятором після цього губилося б (аудит 2026-12-16, P2.4)
sed -i 's/\r$//' "$log"
# --record ФАЙЛ (R1.9.6): host: пише в теку збірки, а `make clean` видаляє її разом із записом — копія поряд із журналом
for ((i = 0; i + 1 < ${#argv[@]}; i++)); do
    [ "${argv[i]}" = "--record" ] || continue
    rec=${argv[i+1]#host:}
    case "$rec" in *:*) continue ;; esac   # інший пристрій (mc0:, mass:) — не на ПК
    if [ -f "$dir/$rec" ]; then
        mkdir -p build/ps2link/rec
        cp "$dir/$rec" "build/ps2link/rec/$(basename "$rec")"
        echo "[run_ps2link] запис вводу: build/ps2link/rec/$(basename "$rec") (до кадру $(grep '^E ' "$dir/$rec" | tail -n 1 | cut -d' ' -f2))"
    else
        echo "[run_ps2link] запису $dir/$rec немає" >&2
    fi
done
# увесь журнал ps2client уже надрукував наживо; тут — підсумок запуску (старт, кімнати, помилки, останні виміри)
echo "[run_ps2link] журнал: $log ($(wc -l < "$log") рядків). Підсумок:"
grep -E 'Loaded, host|fpu_selftest|\[ps2\] seed|\[ps2\] room|\[gm\]|rror|xception' "$log" | awk '!seen[$0]++' | tail -n 30 || true
grep -E '\[ps2\] (stat|gs) ' "$log" | tail -n 2 || echo "(рядків вимірів у журналі немає)"
