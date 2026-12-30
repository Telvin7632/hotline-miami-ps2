/*
 * usbtime.c — скільки секунд консоль читає гру з флешки (R9): запуск через PS2Link, лише читання, IOP не скидається (інакше зник би зв'язок).
 *
 *   ps2client -h 192.168.1.10 execee host:usbtime.elf [--bdm] ФАЙЛ…      — напр. mass:/HM/hm_engine.elf
 *
 * Типово драйвери — usbd + usbhdfsd, як у завантажувачів; --bdm — ті, що в самій грі (boot_dev.c). *.elf завантажується так само, як це робить
 * uLaunchELF (SifLoadElf: модуль LOADFILE з ROM, сегменти — на свої адреси), але не запускається; решта файлів читається по 64 КБ.
 * Програма лежить за адресою 0x1e00000 (Makefile): ні гра, ні її запакований варіант туди не потрапляють.
 */
#include <tamtypes.h>
#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <sbv_patches.h>
#include <delaythread.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>

__asm__ (".section .rodata\n"
         " .balign 64\nusbd_a: .incbin \"usbd.irx\"\nusbd_b:\n .balign 64\nhdfs_a: .incbin \"usbhdfsd.irx\"\nhdfs_b:\n"
         " .balign 64\nbdm_a: .incbin \"bdm.irx\"\nbdm_b:\n .balign 64\nfat_a: .incbin \"bdmfs_fatfs.irx\"\nfat_b:\n"
         " .balign 64\nmass_a: .incbin \"usbmass_bd.irx\"\nmass_b:\n .balign 64\n .text\n");
extern unsigned char usbd_a[], usbd_b[], hdfs_a[], hdfs_b[], bdm_a[], bdm_b[], fat_a[], fat_b[], mass_a[], mass_b[];

static volatile unsigned s_vb;   /* напівкадри від старту: 1001/60 мс кожен */
static s32 on_vblank(s32 cause) { (void)cause; s_vb++; ExitHandler(); return 0; }
static unsigned ms(unsigned t0) { return (s_vb - t0) * 1001u / 60u; }

static void irx(const char *name, unsigned char *a, unsigned char *b) {
    int res = 0, id = SifExecModuleBuffer(a, (u32)(b - a), 0, 0, &res);
    printf("[usbtime] %s id=%d res=%d\n", name, id, res);
}

int main(int argc, char **argv) {
    static unsigned char buf[65536] __attribute__((aligned(64)));
    int k, a, bdm = 0, fd;
    unsigned t0;
    SifInitRpc(0);
    sbv_patch_enable_lmb();
    sbv_patch_disable_prefix_check();
    AddIntcHandler(INTC_VBLANK_S, on_vblank, 0);
    EnableIntc(INTC_VBLANK_S);
    for (a = 1; a < argc; a++) if (!strcmp(argv[a], "--bdm")) bdm = 1;
    irx("usbd", usbd_a, usbd_b);
    if (bdm) {
        irx("bdm", bdm_a, bdm_b);
        irx("bdmfs_fatfs", fat_a, fat_b);
        irx("usbmass_bd", mass_a, mass_b);
    } else irx("usbhdfsd", hdfs_a, hdfs_b);
    t0 = s_vb;
    for (a = 1; a < argc; a++) {
        const char *p = argv[a];
        int n = (int)strlen(p), r, total = 0;
        if (p[0] == '-') continue;
        for (k = 0, fd = -1; k < 40 && fd < 0; k++) {   /* перший файл чекає на флешку */
            if ((fd = open(p, O_RDONLY)) < 0) { if (a > 1 + bdm) break; DelayThread(250000); }
        }
        if (fd < 0) { printf("[usbtime] %s: no file (%d)\n", p, fd); continue; }
        printf("[usbtime] %s: opened, %u ms since the drivers\n", p, ms(t0));
        if (n > 4 && !strcmp(p + n - 4, ".elf")) {
            t_ExecData ed;
            close(fd);
            unsigned t = s_vb;
            r = SifLoadElf(p, &ed);
            printf("[usbtime] %s: SifLoadElf %u ms, r=%d entry=0x%x\n", p, ms(t), r, (unsigned)ed.epc);
        } else {
            unsigned t = s_vb;
            while ((r = read(fd, buf, sizeof buf)) > 0) total += r;
            printf("[usbtime] %s: read %d B in %u ms, last=%d\n", p, total, ms(t), r);
            close(fd);
        }
    }
    printf("[usbtime] done\n");
    SleepThread();
    return 0;
}
