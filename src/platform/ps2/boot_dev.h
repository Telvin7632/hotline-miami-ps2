#ifndef BOOT_DEV_H
#define BOOT_DEV_H
/* Підготувати IOP до гри: перше, що робить main. Після PS2Link (host:) — нічого, крім зв'язку; після решти завантажувачів (uLaunchELF,
 * OPL, FreeMcBoot, браузер) — скидання IOP і власні драйвери. Повертає DEV_* (../snd/dev_path.h). */
int boot_dev_init(const char *argv0);
int boot_irx(const char *name, const void *a, const void *b);   /* модуль IOP з пам'яті: 1 — працює */
#endif
