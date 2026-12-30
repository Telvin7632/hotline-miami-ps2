/*
 * dev_path.h — звідки запущено гру і як звуться файли поруч (R9): спільне для EE (boot_dev.c, snd_ps2.c), IOP (iop/hmsnd.c) і тестів
 * на ПК (tools/tests/test_dev_path.py). Гра всюди вживає імена з теки гри: «sfx.bin», «music/Hotline.hms»; тут вони стають шляхами
 * пристрою. На диску (ISO 9660, рівень 1) імена — 8.3 великими літерами з версією: «cdrom0:\MUSIC\HOTLINE.HMS;1»; образ складає
 * tools/make_iso.py за тими самими правилами.
 */
#ifndef DEV_PATH_H
#define DEV_PATH_H

enum { DEV_HOST, DEV_USB, DEV_DISC, DEV_OTHER };   /* PS2Link / PCSX2; флешка; диск або образ (OPL); решта — карта пам'яті, HDD, невідомо */
#define DEV_HOME "HM/"                             /* тека гри на флешці, якщо завантажувач не сказав, звідки запустив (tools/copy_usb.sh) */

static inline int dev_starts(const char *s, const char *pre) {
    while (*pre) if (*s++ != *pre++) return 0;
    return 1;
}

static inline int dev_kind(const char *argv0) {
    if (!argv0) return DEV_OTHER;
    if (dev_starts(argv0, "host")) return DEV_HOST;
    if (dev_starts(argv0, "mass") || dev_starts(argv0, "usb")) return DEV_USB;
    if (dev_starts(argv0, "cdrom") || dev_starts(argv0, "cdfs")) return DEV_DISC;
    return DEV_OTHER;
}

/* Префікс теки гри: «host:», «mass0:/HM/», «cdrom0:\». Номер флешки — unit: після скидання IOP драйвер нумерує їх заново. 0 — не вмістився */
static inline int dev_base(char *out, int cap, const char *argv0, int unit) {
    int kind = dev_kind(argv0), n = 0, k, cut = 0, col = 0;
    const char *pre = kind == DEV_DISC ? "cdrom0:\\" : "mass0:/", *dir = DEV_HOME;
    if (kind == DEV_HOST) pre = "", dir = argv0;
    else if (kind == DEV_USB) {
        while (argv0[col] && argv0[col] != ':') col++;
        if (argv0[col]) { dir = argv0 + col + 1; while (*dir == '/' || *dir == '\\') dir++; }
    } else if (kind == DEV_DISC) dir = "";
    for (k = 0; dir[k]; k++) if (dir[k] == '/' || dir[k] == '\\' || (kind == DEV_HOST && dir[k] == ':')) cut = k + 1;
    for (k = 0; pre[k]; k++, n++) if (n < cap - 1) out[n] = k == 4 && kind != DEV_DISC ? (char)('0' + unit) : pre[k];
    for (k = 0; k < cut; k++, n++) if (n < cap - 1) out[n] = dir[k];
    out[n < cap ? n : cap - 1] = 0;
    return n < cap;
}

/* base + rel; на диску — ім'я ISO 9660 рівня 1. 0 — не вмістилось */
static inline int dev_join(char *out, int cap, const char *base, const char *rel) {
    int n = 0, k, disc = dev_starts(base, "cdrom"), len = 0, lim = 8;
    for (k = 0; base[k]; k++, n++) if (n < cap - 1) out[n] = base[k];
    for (k = 0; rel[k]; k++) {
        char c = rel[k];
        if (disc) {
            if (c == '/') c = '\\', len = -1, lim = 8;
            else if (c == '.') len = -1, lim = 3;
            else if (len >= lim) continue;
            else if (c >= 'a' && c <= 'z') c = (char)(c - 32);
            len++;
        }
        if (n < cap - 1) out[n] = c;
        n++;
    }
    if (disc) for (k = 0; k < 2; k++, n++) if (n < cap - 1) out[n] = ";1"[k];
    out[n < cap ? n : cap - 1] = 0;
    return n < cap;
}

#endif
