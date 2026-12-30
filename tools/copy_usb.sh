#!/usr/bin/env bash
# copy_usb.sh — скопіювати гру на флешку для запуску на консолі без ПК (uLaunchELF / wLaunchELF: mass:/HM/hm_engine.elf).
#
#   tools/copy_usb.sh E            — на диск E: у теку E:\HM\
#   tools/copy_usb.sh 'E:\games'   — у вказану теку
#   tools/copy_usb.sh --iso E      — туди ж образ диска для OPL: E:\DVD\HMPS_000.01.Hotline Miami.iso (замість файлів)
#
# Копіюються: hm_engine.elf (стиснутий, tools/pack_elf.py), налагоджувальна hm_engine_dbg.elf (HM_DEBUG: рядок вимірів на екрані — FPS, час EE і GS, купа; SELECT + R3 —
# показати / сховати), sfx.bin, art.bin (текстури; тільки від цієї самої збірки) і music\*.hms (≈ 1.03 ГБ; копіюється лише змінене). Роздільність 480i / 240p вибирається в меню (D-90).
# Флешка — FAT32 або exFAT; uLaunchELF мусить сам її бачити. Копія — через PowerShell Windows, монтувати флешку у WSL не треба.
set -euo pipefail
cd "$(dirname "$0")/.."
iso=0
[ "${1:-}" = --iso ] && { iso=1; shift; }
[ $# -eq 1 ] || { sed -n 2,12p "$0"; exit 2; }
dst=$1
export PS2DEV=${PS2DEV:-/usr/local/ps2dev} PS2SDK=${PS2SDK:-/usr/local/ps2dev/ps2sdk} GSKIT=${GSKIT:-/usr/local/ps2dev/gsKit}
export PATH=$PATH:$PS2DEV/bin:$PS2DEV/ee/bin
[ -f build/game/textures_ps2.bin ] || make -f Makefile.pc gen
make -j"$(nproc)" packed
if [ $iso = 1 ]; then
    [[ $dst =~ ^[A-Za-z]$ ]] && dst="${dst}:\\DVD"
    python3 -I tools/make_iso.py
    src=$(wslpath -w build/hotline_ps2.iso)
    powershell.exe -NoProfile -Command "\$ErrorActionPreference = 'Stop';
      New-Item -ItemType Directory -Force -Path '$dst' | Out-Null;
      Copy-Item -LiteralPath '$src' -Destination (Join-Path '$dst' 'HMPS_000.01.Hotline Miami.iso');
      Get-ChildItem -LiteralPath '$dst' -Filter 'HMPS_000*.iso' | ForEach-Object { '{0}  {1} B' -f \$_.FullName, \$_.Length }"
    exit 0
fi
[[ $dst =~ ^[A-Za-z]$ ]] && dst="${dst}:\\HM"
make -f Makefile.ps2 DEBUG=1 EXT_ART=1 -j"$(nproc)" packed   # своя тека: build/ps2_debug може бути зайнята грою через PS2Link
src1=$(wslpath -w build/ps2/hm_packed.elf)
src2=$(wslpath -w build/ps2_debug_art/hm_packed.elf)
snd=$(wslpath -w build/ps2/sfx.bin)
art=$(wslpath -w build/ps2/art.bin)
mus=$(wslpath -w build/ps2/music)
powershell.exe -NoProfile -Command "\$ErrorActionPreference = 'Stop';
  New-Item -ItemType Directory -Force -Path '$dst' | Out-Null;
  Copy-Item -LiteralPath '$src1' -Destination (Join-Path '$dst' 'hm_engine.elf');
  Copy-Item -LiteralPath '$src2' -Destination (Join-Path '$dst' 'hm_engine_dbg.elf');
  Copy-Item -LiteralPath '$snd' -Destination (Join-Path '$dst' 'sfx.bin');
  Copy-Item -LiteralPath '$art' -Destination (Join-Path '$dst' 'art.bin');
  if (Test-Path -LiteralPath '$mus') { robocopy '$mus' (Join-Path '$dst' 'music') *.hms /NJH /NJS /NDL /NP | Out-Null }
  Get-ChildItem -LiteralPath '$dst' -Filter 'hm_engine*.elf' | ForEach-Object { '{0}  {1} B' -f \$_.FullName, \$_.Length }"
