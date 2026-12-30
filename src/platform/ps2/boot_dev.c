/*
 * boot_dev.c — запуск без ПК (R9): IOP після чужого завантажувача, драйвери флешки, диск.
 *
 * uLaunchELF і решта лишають у пам'яті IOP свої модулі геймпада, карти пам'яті й USB — інших версій і з тими самими номерами RPC, тож
 * гра говорила б то з ними, то зі своїми. Тому, як і ігри з дисків, — скидання IOP до модулів із ROM. Виняток — host: (PS2Link, PCSX2):
 * там сам зв'язок живе на IOP.
 *
 * Флешка: usbd + bdm + bdmfs_fatfs + usbmass_bd (PS2SDK) — FAT32 і exFAT, пристрій mass0: … (старий usbhdfsd умів лише FAT).
 */
#include <tamtypes.h>
#include <kernel.h>
#include <sifrpc.h>
#include <iopcontrol.h>
#include <loadfile.h>
#include <sbv_patches.h>
#include <libcdvd.h>
#include <stdio.h>

#include "hm_tail.h"
#include "boot_dev.h"
#include "../snd/dev_path.h"

#define IRX(n) extern const unsigned char hm_irx_##n[], hm_irx_##n##_end[]
IRX(usbd); IRX(bdm); IRX(bdmfs); IRX(usbmass);

HM_TAIL int boot_irx(const char *name, const void *a, const void *b) {
    int res = 0, id = SifExecModuleBuffer((void *)a, (u32)((const char *)b - (const char *)a), 0, 0, &res);
    printf("[boot] %s id=%d res=%d\n", name, id, res);
    return id >= 0 && (res & 3) != 1;   /* 1 — MODULE_NO_RESIDENT_END */
}

HM_TAIL int boot_dev_init(const char *argv0) {
    int kind = dev_kind(argv0), k;
    SifInitRpc(0);
    if (kind != DEV_HOST) {
        while (!SifIopReset("", 0)) {}
        while (!SifIopSync()) {}
        SifInitRpc(0);
    }
    sbv_patch_enable_lmb();   /* SifExecModuleBuffer на роздрібних консолях; після скидання — знову */
    printf("[boot] from '%s' kind=%d\n", argv0 ? argv0 : "", kind);
    { unsigned c, st; __asm__ volatile ("mfc0 %0, $16\n\tmfc0 %1, $12" : "=r"(c), "=r"(st)); printf("[boot] cop0 config=%08x status=%08x\n", c, st); }
    if (kind == DEV_DISC) {
        sceCdInit(SCECdINIT);
        sceCdMmode(SCECdMmodeDvd);   /* образ — DVD (музика — 1063 МБ) */
        k = sceCdDiskReady(0);   /* чекає, доки привід розкрутить диск */
        printf("[boot] disc ready=%d type=0x%02x\n", k, sceCdGetDiskType());
    } else if (kind != DEV_HOST) {
        boot_irx("usbd", hm_irx_usbd, hm_irx_usbd_end);
        boot_irx("bdm", hm_irx_bdm, hm_irx_bdm_end);
        boot_irx("bdmfs_fatfs", hm_irx_bdmfs, hm_irx_bdmfs_end);
        boot_irx("usbmass_bd", hm_irx_usbmass, hm_irx_usbmass_end);
    }
    return kind;
}
