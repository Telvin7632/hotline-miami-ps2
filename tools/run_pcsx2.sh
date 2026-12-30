#!/usr/bin/env bash
# run_pcsx2.sh — зібрати новий рушій для PS2 і запустити в PCSX2 (Windows, з WSL).
#
#   tools/run_pcsx2.sh                 — збірка + запуск (вікно лишається, доки його не закрити)
#   tools/run_pcsx2.sh --debug         — збірка з HM_DEBUG
#   tools/run_pcsx2.sh --seconds N     — закрити PCSX2 через N секунд і вивести рядки [ps2] з логу
#   tools/run_pcsx2.sh --shot файл.png — разом із --seconds: знімок вікна PCSX2 перед закриттям
#   tools/run_pcsx2.sh --no-build      — без збірки
#   tools/run_pcsx2.sh --elf шлях.elf  — готовий ELF без збірки (напр. з OUT=…)
#   tools/run_pcsx2.sh --sw            — програмний рендерер GS у PCSX2 (точний; для звірки з апаратним)
#   tools/run_pcsx2.sh --turbo N       — разом із --seconds: гра в N разів швидше (довгі прогони, напр. витоки пам'яті)
#   tools/run_pcsx2.sh --sound         — зі звуком разом із --seconds (типово автоматичні запуски беззвучні); без розтягування часу
#   tools/run_pcsx2.sh --debug --args "--goto 340:rmTrainstationEntrance --autoA 20"
#                                      — аргументи рушію (PCSX2 -gameargs; розбирає лише збірка HM_DEBUG)
#
#   tools/run_pcsx2.sh --iso файл.iso  — запуск образу диска (tools/make_iso.py); --boot-rom — через BIOS, без швидкого старту
#   tools/run_pcsx2.sh --usb файл.img  — запуск із флешки, як із uLaunchELF: образ (tools/make_usb_img.py) у першому порту USB,
#                                        завантажувач — tools/ps2boot (mass:/HM/hm_engine.elf) або --elf; --args іде йому
#   tools/run_pcsx2.sh --cards A,B     — файли карт у слотах 1 і 2 (тека memcards профілю; немає — створюється порожня відформатована,
#                                        «-» — слот порожній). Типово — hm_card.ps2 у слоті 1, слот 2 порожній
#
# Окремий профіль PCSX2 (-datapath): копія основного PCSX2.ini (BIOS, геймпад, графіка), у якій увімкнено
# вивід EE у лог (EnableEEConsole) і вимкнено підтвердження виходу. Основний конфіг і карти пам'яті
# не змінюються. Лог: $PROFILE/logs/hm_engine.log. Шляхи перевизначаються змінними середовища.
set -euo pipefail
cd "$(dirname "$0")/.."

PCSX2_EXE=${PCSX2_EXE:-/mnt/d/ps2/pcsx2/pcsx2-qt.exe}
PCSX2_MAIN=${PCSX2_MAIN:-/mnt/c/Users/$(cmd.exe /c 'echo %USERNAME%' 2>/dev/null | tr -d '\r')/Documents/PCSX2}     # основний профіль автора (лише читання)
PROFILE=${PCSX2_PROFILE:-/mnt/d/ps2/hm_engine_profile}           # профіль для запусків рушія
PROFILE_NAME=$(basename "$PROFILE")   # за цим ім'ям у командному рядку шукається наш екземпляр PCSX2 (знімок, закриття)
export PS2DEV=${PS2DEV:-/usr/local/ps2dev} PS2SDK=${PS2SDK:-/usr/local/ps2dev/ps2sdk} GSKIT=${GSKIT:-/usr/local/ps2dev/gsKit}
export PATH=$PATH:$PS2DEV/bin:$PS2DEV/ee/bin

iso="" usb="" fast=-fastboot
debug=0 seconds=0 shot="" build=1 gameargs="" sw=0 sound=0 turbo=1 elf="" cards="hm_card.ps2,-"
while [ $# -gt 0 ]; do
    case "$1" in
        --debug) debug=1 ;;
        --seconds) seconds=$2; shift ;;
        --turbo) turbo=$2; shift ;;
        --shot) shot=$2; shift ;;
        --no-build) build=0 ;;
        --elf) elf=$2; build=0; shift ;;
        --args) gameargs=$2; shift ;;
        --sw) sw=1 ;;
        --sound) sound=1 ;;
        --cards) cards=$2; shift ;;
        --iso) iso=$2; build=0; shift ;;
        --usb) usb=$2; build=0; shift ;;
        --boot-rom) fast=-slowboot ;;
        *) echo "невідомий ключ: $1" >&2; exit 2 ;;
    esac
    shift
done

if [ $build = 1 ]; then
    [ -f build/game/textures_ps2.bin ] || make -f Makefile.pc gen
    dbg=(); [ $debug = 1 ] && dbg=(DEBUG=1)
    make -f Makefile.ps2 -j"$(nproc)" "${dbg[@]}"
    make -f Makefile.ps2 nmcheck "${dbg[@]}"
fi
suffix=""; [ $debug = 1 ] && suffix=_debug
if [ -n "$usb" ]; then
    make -s -C tools/ps2boot OUT="$PWD/build/ps2boot"
    [ -n "$elf" ] || elf=build/ps2boot/usbboot.elf
    usb_win=$(wslpath -w "$(realpath "$usb")")
fi
[ -n "$elf" ] || elf=build/ps2$suffix/hm_engine.elf
[ -z "$iso" ] || elf=$iso
[ -f "$elf" ] || { echo "немає $elf" >&2; exit 1; }

# профіль: копія основного ini з потрібними змінами (оновлюється при кожному запуску)
# PCSX2 дописує до -datapath підкаталог PCSX2: конфіг — у $PROFILE/PCSX2/inis
mkdir -p "$PROFILE/PCSX2/inis" "$PROFILE/logs"
mkdir -p "$PROFILE/PCSX2/memcards"
main_win=$(wslpath -w "$PCSX2_MAIN")
python3 -I - "$PCSX2_MAIN/inis/PCSX2.ini" "$PROFILE/PCSX2/inis/PCSX2.ini" "$main_win" "$sw" "$seconds" "$sound" "$cards" "${usb_win:-}" "$turbo" <<'EOF'
import re, sys
src, dst, main, sw, seconds, sound, cards, usb, turbo = sys.argv[1:10]
txt = open(src, encoding="utf-8-sig").read()
def setkey(txt, section, key, value):
    pat = re.compile(r"(^\[" + re.escape(section) + r"\]\n(?:(?!\[).*\n)*?)" + re.escape(key) + r" = .*\n", re.M)
    if pat.search(txt):
        return pat.sub(lambda m: m.group(1) + f"{key} = {value}\n", txt, count=1)
    return re.sub(r"(^\[" + re.escape(section) + r"\]\n)", lambda m: m.group(1) + f"{key} = {value}\n", txt, count=1, flags=re.M)
for k in ("Bios", "Cheats", "Patches", "Textures", "InputProfiles", "Cache"):
    txt = setkey(txt, "Folders", k, main + "\\" + {"Bios": "bios", "Cheats": "cheats", "Patches": "patches",
                 "Textures": "textures", "InputProfiles": "inputprofiles", "Cache": "cache"}[k])
txt = setkey(txt, "Logging", "EnableFileLogging", "true")
txt = setkey(txt, "Logging", "EnableEEConsole", "true")
txt = setkey(txt, "Logging", "EnableIOPConsole", "true")   # printf ps2sdk іде через tty: на IOP
txt = setkey(txt, "Logging", "EnableTimestamps", "true")
txt = setkey(txt, "Logging", "EnableLogWindow", "false")   # інакше знімок може захопити вікно журналу
txt = setkey(txt, "UI", "ConfirmShutdown", "false")
txt = setkey(txt, "EmuCore", "HostFs", "true")   # host: — тека ELF: банк ефектів і музика (R7)
if usb:   # R9: образ флешки в першому порту USB
    txt = setkey(setkey(txt, "USB1", "Type", "Msd"), "USB1", "Msd_ImagePathMsd", usb)
for n, f in enumerate(cards.split(","), 1):   # D-91: власні карти профілю, не карти автора
    txt = setkey(txt, "MemoryCards", f"Slot{n}_Enable", "false" if f == "-" else "true")
    if f != "-":
        txt = setkey(txt, "MemoryCards", f"Slot{n}_Filename", f)
if seconds != "0":
    txt = setkey(txt, "SPU2/Output", "OutputMuted", "false" if sound == "1" else "true")
    txt = setkey(txt, "SPU2/Output", "SyncMode", "Disabled")   # TimeStretch спотворює рівень шуму (порівняння з hm_headless --wav)
if turbo != "1":
    txt = setkey(txt, "Framerate", "NominalScalar", turbo)
if sw == "1":
    txt = setkey(txt, "EmuCore/GS", "Renderer", "13")   # GSRendererType::SW
open(dst, "w", encoding="utf-8").write(txt)
EOF
for c in ${cards//,/ }; do [ "$c" = - ] || python3 -I tools/pcsx2_card.py "$PROFILE/PCSX2/memcards/$c"; done   # D-91: відформатована карта (гра карт не форматує)

log="$PROFILE/logs/hm_engine.log"
rm -f "$log"
args=(-datapath "$(wslpath -w "$PROFILE")" -logfile "$(wslpath -w "$log")" $fast -batch)
[ -n "$gameargs" ] && args+=(-gameargs "$gameargs")
if [ -n "$iso" ]; then args+=(-- "$(wslpath -w "$(realpath "$iso")")"); else args+=(-elf "$(wslpath -w "$(realpath "$elf")")"); fi
echo "[run_pcsx2] $elf → PCSX2 (профіль $(wslpath -w "$PROFILE"))"

if [ "$seconds" = 0 ]; then
    # На передньому плані: завдання VS Code (Ctrl+Shift+B) при завершенні закриває термінал і вбиває
    # фонові дочірні процеси — PCSX2 зникав одразу. Скрипт чекає, доки вікно PCSX2 не закриють.
    echo "[run_pcsx2] PCSX2 працює; лог: $(wslpath -w "$log") (закрийте вікно PCSX2, щоб завершити завдання)"
    "$PCSX2_EXE" "${args[@]}" >/dev/null 2>&1 || true
    echo "[run_pcsx2] PCSX2 закрито. Рядки рушія з логу:"
    grep -E '\[ps2\]|\[gs\]|\[pad\]|\[gm\]' "$log" | sed 's/\r$//' | tail -n 30 || true
    exit 0
fi

"$PCSX2_EXE" "${args[@]}" >/dev/null 2>&1 &
pid=$!
sleep "$seconds"
if [ -n "$shot" ]; then
    # знімок вікна PCSX2 засобами Windows: PrintWindow(PW_RENDERFULLCONTENT) малює саме вікно, навіть якщо
    # його перекриває інше (CopyFromScreen захоплював VS Code поверх PCSX2)
    powershell.exe -NoProfile -Command "
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System; using System.Runtime.InteropServices;
public class W { [DllImport(\"user32.dll\")] public static extern bool GetWindowRect(IntPtr h, out R r);
  [DllImport(\"user32.dll\")] public static extern bool SetProcessDPIAware();
  [DllImport(\"user32.dll\")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
  public struct R { public int L, T, Rr, B; } }
'@
[W]::SetProcessDPIAware() | Out-Null
\$id = (Get-CimInstance Win32_Process -Filter \"Name='pcsx2-qt.exe'\" | Where-Object { \$_.CommandLine -like '*${PROFILE_NAME}*' } | Select-Object -First 1).ProcessId
\$p = Get-Process -Id \$id
\$r = New-Object W+R; [W]::GetWindowRect(\$p.MainWindowHandle, [ref]\$r) | Out-Null
\$b = New-Object System.Drawing.Bitmap (\$r.Rr - \$r.L), (\$r.B - \$r.T)
\$g = [System.Drawing.Graphics]::FromImage(\$b); \$dc = \$g.GetHdc()
[W]::PrintWindow(\$p.MainWindowHandle, \$dc, 2) | Out-Null; \$g.ReleaseHdc(\$dc)
\$b.Save('$(wslpath -w "$PROFILE")\\shot.png')" && cp "$PROFILE/shot.png" "$shot" && echo "[run_pcsx2] знімок → $shot"
fi
# закриваємо лише екземпляр з нашим профілем (свій PCSX2 автора не чіпаємо)
powershell.exe -NoProfile -Command "Get-CimInstance Win32_Process -Filter \"Name='pcsx2-qt.exe'\" | Where-Object { \$_.CommandLine -like '*${PROFILE_NAME}*' } | ForEach-Object { Stop-Process -Id \$_.ProcessId -Force }" >/dev/null 2>&1 || true
wait $pid 2>/dev/null || true
echo "[run_pcsx2] лог ($log):"
grep -E '\[ps2\]|\[gs\]|\[pad\]|\[gm\]|\[snd\]|\[hmsnd\]|\[boot\]|\[usbboot\]|\[mc\]|ERROR|rror' "$log" | sed 's/\r$//' | tail -n 60 || echo "(рядків рушія в лозі немає)"
