/*
 * usbboot.c — імітація uLaunchELF для перевірок у PCSX2: скидає IOP, вантажить СВОЇ модулі (геймпад, карта пам'яті, usbd + usbhdfsd), чекає на
 * флешку й запускає mass:/HM/hm_engine.elf, передаючи далі ключі (-gameargs). Модулі навмисно лишаються на IOP: гра має впоратися з чужим станом.
 */
#include <tamtypes.h>
#include <kernel.h>
#include <sifrpc.h>
#include <iopcontrol.h>
#include <loadfile.h>
#include <sbv_patches.h>
#include <elf-loader.h>
#include <delaythread.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>

__asm__ (".section .rodata\n .balign 64\nusbd_a: .incbin \"usbd.irx\"\nusbd_b:\n .balign 64\nhdfs_a: .incbin \"usbhdfsd.irx\"\nhdfs_b:\n .balign 64\n .text\n");
extern unsigned char usbd_a[], usbd_b[], hdfs_a[], hdfs_b[];

int main(int argc, char **argv) {
    static char path[] = "mass:/HM/hm_engine.elf";
    static const char *rom[] = { "rom0:SIO2MAN", "rom0:MCMAN", "rom0:MCSERV", "rom0:PADMAN" };
    int k, fd = -1, r1 = 0, r2 = 0, i1, i2;
    SifInitRpc(0);
    while (!SifIopReset("", 0)) {}
    while (!SifIopSync()) {}
    SifInitRpc(0);
    sbv_patch_enable_lmb();
    sbv_patch_disable_prefix_check();
    for (k = 0; k < 4; k++) SifLoadModule(rom[k], 0, NULL);
    i1 = SifExecModuleBuffer(usbd_a, usbd_b - usbd_a, 0, 0, &r1);
    i2 = SifExecModuleBuffer(hdfs_a, hdfs_b - hdfs_a, 0, 0, &r2);
    printf("[usbboot] usbd %d/%d usbhdfsd %d/%d\n", i1, r1, i2, r2);
    for (k = 0; k < 40 && fd < 0; k++) {
        DelayThread(250000);
        fd = open(path, O_RDONLY);
    }
    printf("[usbboot] %s fd=%d after %d ms, args %d\n", path, fd, k * 250, argc - 1);
    if (fd >= 0) {
        close(fd);
        LoadELFFromFile(path, argc > 1 ? argc - 1 : 0, argv + 1);
    }
    printf("[usbboot] ERROR cannot start\n");
    SleepThread();
    return 0;
}
