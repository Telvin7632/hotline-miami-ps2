#!/usr/bin/env bash
# rtasm.sh — асемблер одного файла рушія з прапорцями Makefile.ps2 (для asmcmp.py).
#
#   tools/perf/rtasm.sh src/gm/runtime.c build/asm/new [додаткові прапорці]   → build/asm/new_d.s (DEBUG), build/asm/new_r.s (release)
#
# Стара версія файла: git show КОМІТ:src/gm/runtime.c > build/asm/runtime_old.c (заголовки — з дерева).
# runtime.c завжди збирається без межі бюджету вбудовування, як у Makefile.ps2, — інакше порівнюється не та збірка.
set -euo pipefail
cd "$(dirname "$0")/../.."
[ $# -ge 2 ] || { sed -n 2,7p "$0"; exit 2; }
export PS2DEV=${PS2DEV:-/usr/local/ps2dev}
export PS2SDK=${PS2SDK:-$PS2DEV/ps2sdk} GSKIT=${GSKIT:-$PS2DEV/gsKit} PATH=$PATH:$PS2DEV/bin:$PS2DEV/ee/bin
src=$1 out=$2
shift 2
mkdir -p "$(dirname "$out")"
flags=(-D_EE -DGM_INST_INLINE -G0 -O3 -ffast-math -fsingle-precision-constant -std=gnu99 -ffunction-sections
       -I"$PS2SDK/ee/include" -I"$PS2SDK/common/include" -I"$PS2SDK/ports/include" -I"$GSKIT/include"
       -iquote src/gm -Isrc/gm -Ibuild/game -Isrc/platform/ps2 -Isrc/platform/pc)
case "$(basename "$src")" in runtime*) flags+=(--param inline-unit-growth=1000) ;; esac
mips64r5900el-ps2-elf-gcc "${flags[@]}" -DHM_DEBUG "$@" -S -o "${out}_d.s" "$src"
mips64r5900el-ps2-elf-gcc "${flags[@]}" "$@" -S -o "${out}_r.s" "$src"
