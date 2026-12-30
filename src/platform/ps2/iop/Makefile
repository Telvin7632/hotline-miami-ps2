# hmsnd.irx — модуль IOP зі звуком (R7). Викликає Makefile.ps2: make -C src/platform/ps2/iop OUT=<абсолютний шлях>
OUT ?= obj/
IOP_BIN = $(OUT)/hmsnd.irx
IOP_OBJS_DIR = $(OUT)/
IOP_OBJS = hmsnd.o snd_core.o imports.o
IOP_OPTFLAGS = -O2
IOP_CFLAGS += -Wall -Wextra -MMD -MP
all: $(IOP_BIN)
include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.iopglobal
$(OUT)/snd_core.o: ../../snd/snd_core.c
	$(DIR_GUARD)
	$(IOP_C_COMPILE) -c $< -o $@
-include $(wildcard $(OUT)/*.d)
