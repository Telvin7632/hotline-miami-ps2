# usbboot.elf — завантажувач для перевірок запуску з флешки в PCSX2 (tools/run_pcsx2.sh --usb): поводиться як uLaunchELF.
# make -C tools/ps2boot OUT=<абсолютний шлях>
OUT ?= $(CURDIR)/../../build/ps2boot
EE_CC := mips64r5900el-ps2-elf-gcc
CFLAGS := -D_EE -G0 -O2 -Wall -std=gnu99 -I$(PS2SDK)/ee/include -I$(PS2SDK)/common/include -Wa,-I$(PS2SDK)/iop/irx
$(OUT)/usbboot.elf: usbboot.c Makefile
	@mkdir -p $(OUT)
	$(EE_CC) $(CFLAGS) -T$(PS2SDK)/ee/startup/linkfile -o $@ usbboot.c -L$(PS2SDK)/ee/lib -Wl,-zmax-page-size=128 -lelf-loader-nocolour -lpatches -lc -lkernel

# usbtime.elf — скільки консоль читає файли з флешки (через PS2Link); за адресою 0x1e00000, щоб завантажений ELF її не затер
usbtime: $(OUT)/usbtime.elf
$(OUT)/usbtime.elf: usbtime.c Makefile
	@mkdir -p $(OUT)
	sed 's/0x00100000/0x01e00000/' $(PS2SDK)/ee/startup/linkfile > $(OUT)/usbtime.ld
	$(EE_CC) $(CFLAGS) -T$(OUT)/usbtime.ld -o $@ usbtime.c -L$(PS2SDK)/ee/lib -Wl,-zmax-page-size=128 -lpatches -lc -lkernel
.PHONY: usbtime
