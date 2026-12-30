# hotline_ps2 — кореневий Makefile: обгортка над Makefile.ps2 (новий рушій для PS2; legacy видалено в R1.8.8).
#
#   make              — build/ps2/hm_engine.elf і перевірка nmcheck (docs/ARCHITECTURE.md, розділ 4: без double)
#   make DEBUG=1      — build/ps2_debug/hm_engine.elf (HM_DEBUG)
#   make packed       — ще й стиснутий build/ps2/hm_packed.elf (флешка, диск; поруч — art.bin, sfx.bin, music/)
#   make clean
#
# Перед першою збіркою: make -f Makefile.pc gen (build/game/). PC — Makefile.pc, Windows — Makefile.win.

DBG := $(if $(filter-out 0,$(DEBUG)),DEBUG=1,)

all:
	$(MAKE) -f Makefile.ps2 $(DBG)
	$(MAKE) -f Makefile.ps2 nmcheck $(DBG)

packed: all
	$(MAKE) -f Makefile.ps2 packed $(DBG)

clean:
	$(MAKE) -f Makefile.ps2 clean $(DBG)

.PHONY: all packed clean
