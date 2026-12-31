/*
 * mc_save.c — збереження на Memory Card. DEVIATION(D-91): оригінал пише файли у свою теку на диску.
 *
 * З файлів між запусками живуть чотири: saves.dat (маски, рівні, зброя, листи, оцінки), volume.dat (гучність, моно, роздільність),
 * achievements.dat (що вже використано — для досягнень), trophies.dat (самі досягнення, achieve.c). Решта або тимчасова (tempsave.sav, mask.nfo, stats.sav, restartmusic, skip),
 * або задана платформою (steamoff, xbox).
 *
 * На карті — тека MCS_DIR: icon.sys, icon.icn і два файли-копії save.0 / save.1. Кожна копія містить усі чотири файли, номер і CRC-32;
 * пишеться завжди старша з двох, тож вимкнення консолі чи виймання карти посеред запису лишає цілою попередню.
 *
 * Запис іде у фоні: одна команда libmc за раз, стан перевіряється раз на кадр. Послідовність команд — у співпрограмах (co_*): CMD віддає
 * керування до завершення команди й продовжує з того самого місця, тому змінні, потрібні після CMD, — статичні.
 *
 * Чужого не чіпаємо: карта не форматується, нічого не видаляється, а збереження іншої карти, вставленої під час гри, не перезаписується.
 * Копія, яку карта не віддала (код відмови, а не «файлу немає»), — теж збереження: доки жодної не прочитано, не пишемо (co_write).
 *
 * DEVIATION(D-96): вибір карти. На старті переглядаються обидва слоти; питання до гравця (дві карти, немає місця, запис не вдався) —
 * mc_save_ask, екран — src/gm/card.c. Поки він відкритий, слоти перечитуються по колу (co_scan): вставлена карта з'являється сама.
 */
#include <libmc.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "rt.h"
#include "hm_tail.h"
#include "card.h"
#include "mc_save.h"

#define MCS_DIR "HOTLINE_PS2"
#define MCS_N 4
#define MCS_FILE_MAX 480u       /* чотири найбільші з іменами й «icon.ver» — у MCS_SIZE */
#define MCS_SIZE 2048u          /* файл-копія: два кластери карти */
#define MCS_HEAD 16u            /* "HMS1", номер, довжина, CRC-32 (номер, довжина, вміст) */
#define MCS_DELAY 30            /* кадрів тиші перед записом: рівень зберігає кілька файлів поспіль */
#define MCS_RETRY_DELAY 300
#define MCS_RETRIES 3           /* далі — лише після наступної зміни файлів */
#define MCS_READS 3             /* спроб прочитати копію поспіль, як і визначити карту (co_scan) */
/* версія значка: запис «icon.ver» у копії; інша або немає — icon.sys і icon.icn переписуються з першим збереженням */
#define MCS_ICON_VER "4"

/* Прапорці карти, а не O_* newlib: mcOpen передає їх модулю без перекладу, а O_WRONLY newlib (1) для карти — читання */
#define MCO_READ  sceMcFileAttrReadable
#define MCO_WRITE sceMcFileAttrWriteable
#define MCO_NEW   (sceMcFileAttrWriteable | sceMcFileCreateFile)

extern unsigned char hm_mc_icon_sys[], hm_mc_icon_sys_end[], hm_mc_icon[], hm_mc_icon_end[];   /* mc_icon.S: icon.sys; довжина icon.icn (u32) і потік zlib */

static const char *const s_name[MCS_N] = { "saves.dat", "volume.dat", "achievements.dat", "trophies.dat" };
static const char *const s_path[2] = { "/" MCS_DIR "/save.0", "/" MCS_DIR "/save.1" };

static unsigned char s_buf[MCS_SIZE] __attribute__((aligned(64))) HM_BSS_TAIL;   /* DMA: лише цілі рядки кешу */
static struct {
    unsigned size[MCS_N];
    char data[MCS_N][MCS_FILE_MAX];
    int have[MCS_N];
    int given[MCS_N];           /* файл уже задано (--save): переноситься на карту, якщо на ній ще немає збереження */
    void (*next)(const char *name, const char *data, unsigned long size, int deleted);   /* попередній обробник (--save пише ще й у свій файл) */
    int dirty, delay, fails;
    int missed;                 /* спроби вичерпано, зміни на карту не потрапили */
    int port;                   /* −1 — карту ще не вибрано */
    int known;                  /* вміст карти в порту відомий */
    int dir_ok, off;            /* теку створено; записи вимкнено до кінця сеансу */
    int has, slot;              /* на карті є наша копія: її файл, номер, CRC */
    unsigned seq, crc;
    /* команда libmc */
    int busy, r;
    int type, freec, fmt;       /* mcGetInfo пише сюди з переривання */
    /* співпрограми */
    int pc_load, pc_read, pc_write, running;   /* місця продовження; running — запис триває */
    int p, k, fd, n, t;
    unsigned char *icon;        /* розпакований icon.icn, лише на час створення теки */
    int f_has, f_slot, f_icon;  /* co_read: найновіша з копій на карті; f_icon — значок поточної версії */
    unsigned f_seq, f_crc;
    unsigned f_err;             /* біти копій, які карта не віддала (код відмови) */
    int loading;                /* знайдену копію — одразу у файли гри */
    /* вибір карти (D-96) */
    int f_levels;
    struct { GMCardSlot c; int seen, slot, icon; unsigned seq, crc; } sl[2];   /* seen — вміст карти, що зараз у слоті, прочитано */
    int open, scanning, scans;  /* екран карт; перегляд слотів триває; повних переглядів */
    int gap;                    /* кадрів до наступного перегляду */
    int asked;                  /* питання старту вже поставлено */
    int hold;                   /* гравець ще не відповів, куди зберігати: не пишемо нікуди */
    int why, msg;               /* причина останньої невдачі; кадрів, скільки ще показувати */
    int took;                   /* кадрів триває цей запис — для журналу */
} s HM_BSS_TAIL;
enum { OFF_OTHER = 1, OFF_USER };   /* s.off: на карті чуже збереження; гравець грає без збереження */

/* ---- формат копії ---- */
static void put32(unsigned char *p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24); }
static unsigned get32(const unsigned char *p) { return p[0] | (unsigned)p[1] << 8 | (unsigned)p[2] << 16 | (unsigned)p[3] << 24; }

static unsigned crc32_add(unsigned c, const unsigned char *p, unsigned n) {
    int b;
    while (n--) for (c ^= *p++, b = 0; b < 8; b++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    return c;
}
static unsigned image_crc(const unsigned char *im, unsigned len) {
    return ~crc32_add(crc32_add(0xFFFFFFFFu, im + 4, 8), im + MCS_HEAD, len);
}
static void image_build(unsigned char *im, unsigned seq) {
    unsigned at = MCS_HEAD, n;
    int k;
    memset(im, 0, MCS_SIZE);
    for (k = 0; k < MCS_N; k++) {
        if (!s.have[k]) continue;
        n = (unsigned)strlen(s_name[k]);
        im[at++] = (unsigned char)n;
        memcpy(im + at, s_name[k], n); at += n;
        im[at++] = (unsigned char)s.size[k]; im[at++] = (unsigned char)(s.size[k] >> 8);
        memcpy(im + at, s.data[k], s.size[k]); at += s.size[k];
    }
    n = (unsigned)strlen(MCS_ICON_VER);
    im[at++] = 8;
    memcpy(im + at, "icon.ver", 8); at += 8;
    im[at++] = (unsigned char)n; im[at++] = 0;
    memcpy(im + at, MCS_ICON_VER, n); at += n;
    memcpy(im, "HMS1", 4);
    put32(im + 4, seq);
    put32(im + 8, at - MCS_HEAD);
    put32(im + 12, image_crc(im, at - MCS_HEAD));
}
static int image_ok(const unsigned char *im) {
    unsigned len = get32(im + 8);
    return !memcmp(im, "HMS1", 4) && len <= MCS_SIZE - MCS_HEAD && get32(im + 12) == image_crc(im, len);
}
/* У копії записано поточну версію значка */
static int image_icon_ok(const unsigned char *im) {
    unsigned at = MCS_HEAD, end = MCS_HEAD + get32(im + 8), n, size;
    while (at < end) {
        n = im[at++];
        if (at + n + 2 > end) break;
        size = im[at + n] | (unsigned)im[at + n + 1] << 8;
        if (at + n + 2 + size > end) break;
        if (n == 8 && !memcmp(im + at, "icon.ver", 8)) return size == strlen(MCS_ICON_VER) && !memcmp(im + at + n + 2, MCS_ICON_VER, size);
        at += n + 2 + size;
    }
    return 0;
}

/* Рівнів відкрито: другий рядок saves.dat — 20 цифр 0 / 1 (scrSaveUnlocked) */
static HM_TAIL int image_levels(const unsigned char *im) {
    unsigned at = MCS_HEAD, end = MCS_HEAD + get32(im + 8), n, size, k;
    while (at < end) {
        n = im[at++];
        if (at + n + 2 > end) break;
        size = im[at + n] | (unsigned)im[at + n + 1] << 8;
        if (at + n + 2 + size > end) break;
        if (n == 9 && !memcmp(im + at, "saves.dat", 9)) {
            const char *p = (const char *)im + at + n + 2;
            int c = 0;
            for (k = 0; k < size && p[k] != '\n'; k++) {}
            for (k++; k < size && p[k] >= '0' && p[k] <= '1'; k++) c += p[k] == '1';
            return c;
        }
        at += n + 2 + size;
    }
    return -1;
}

/* Файли з копії — у VFS гри. Невідомі імена (новіша версія гри) пропускаються. */
static void image_adopt(const unsigned char *im) {
    unsigned at = MCS_HEAD, end = MCS_HEAD + get32(im + 8), n, size;
    int k;
    while (at < end) {
        n = im[at++];
        if (at + n + 2 > end) break;
        size = im[at + n] | (unsigned)im[at + n + 1] << 8;
        if (at + n + 2 + size > end) break;
        for (k = 0; k < MCS_N; k++)
            if (strlen(s_name[k]) == n && !memcmp(im + at, s_name[k], n) && size <= MCS_FILE_MAX) {
                memcpy(s.data[k], im + at + n + 2, size);
                s.size[k] = size;
                s.have[k] = 1;
                if (!s.given[k]) gm_vfs_put(s_name[k], s.data[k], size);
            }
        at += n + 2 + size;
    }
}

/* ---- команди карти ---- */
#define CO_BEGIN(st) switch (st) { case 0:
#define CO_END(st, ret) } (st) = 0; return (ret)
/* команда: не відправилась — результат −200, інакше чекаємо її завершення (cmd_done) */
#define CMD(st, call) do { if ((call) != 0) s.r = -200; else { s.busy = 1; (st) = __LINE__; return 0; case __LINE__:; } } while (0)
#define SUB(st, co) do { (st) = __LINE__; __attribute__((fallthrough)); case __LINE__: if (!(co)) return 0; } while (0)

static int cmd_done(void) {   /* 1 — команда завершилась (результат — s.r) або її немає */
    int cmd = 0, r = 0, st;
    if (!s.busy) return 1;
    st = mcSync(MC_NOWAIT, &cmd, &r);
    if (st == 0) return 0;
    s.busy = 0;
    s.r = st < 0 ? -201 : r;
    return 1;
}
/* mcGetInfo: 0 — та сама карта, −1 — інша (або перша) відформатована, −2 — не відформатована, менше — немає */
static int card_ok(void) { return (s.r == 0 || s.r == -1) && s.type == sceMcTypePS2; }

/* Найновіша ціла копія на карті порту port → s.f_*. Лише sceMcResNoEntry означає, що файлу немає: інша відмова буває випадковою,
 * а ціна помилки — нова гра поверх збереження. Тож копія, що не прочиталась, читається ще раз; карта не віддала — біт у f_err.
 * Обірваний запис — не відмова: MCMAN віддає сторінку й із непоправним ECC (PCSX2, BIOS 2.00), його видно за CRC. */
static int co_read(int port) {
    CO_BEGIN(s.pc_read)
    s.f_has = 0;
    s.f_err = 0;
    for (s.k = 0; s.k < 2; s.k++) {
        for (s.t = 0; s.t < MCS_READS; s.t++) {
            CMD(s.pc_read, mcOpen(port, 0, s_path[s.k], MCO_READ));
            s.n = s.r;
            if (s.r == sceMcResNoEntry) break;
            if (s.r >= 0) {
                s.fd = s.r;
                memset(s_buf, 0, sizeof s_buf);
                CMD(s.pc_read, mcRead(s.fd, s_buf, MCS_SIZE));
                s.n = s.r;
                CMD(s.pc_read, mcClose(s.fd));
                if (s.n == (int)MCS_SIZE && image_ok(s_buf)) break;
            }
            if (s.n < 0) s.f_err |= 1u << s.k;
        }
        if (s.t == MCS_READS) { printf("[mc] %s: damaged copy (n=%d)\n", s_path[s.k], s.n); continue; }   /* n < 0 — код відмови */
        s.f_err &= ~(1u << s.k);
        if (s.n < 0) continue;   /* файлу немає */
        if (s.f_has && (int)(get32(s_buf + 4) - s.f_seq) <= 0) continue;
        s.f_has = 1;
        s.f_slot = s.k;
        s.f_seq = get32(s_buf + 4);
        s.f_crc = get32(s_buf + 12);
        s.f_icon = image_icon_ok(s_buf);
        s.f_levels = image_levels(s_buf);
        if (s.loading) image_adopt(s_buf);   /* новіша копія заміняє файли старішої */
    }
    CO_END(s.pc_read, 1);
}
static unsigned need_clusters(void) {   /* нова тека: записи каталогів, icon.sys, значок, дві копії */
    return 4u + ((unsigned)(hm_mc_icon_sys_end - hm_mc_icon_sys) + 1023u) / 1024u + (get32(hm_mc_icon) + 1023u) / 1024u + 2u * MCS_SIZE / 1024u;
}

/* Перегляд обох слотів → s.sl. Прочитане не перечитується, доки mcGetInfo не скаже, що карту змінено (−1). Під час старту (s.loading)
 * перше знайдене збереження (слот 1, потім 2) одразу стає файлами гри. */
static HM_TAIL int co_scan(void) {
    CO_BEGIN(s.pc_load)
    for (s.p = 0; s.p < 2; s.p++) {
        for (s.fd = 0; s.fd < 3; s.fd++) {   /* відмова визначення (< −2) буває випадковою, а ціна помилки — «нова гра» */
            s.type = s.freec = 0;
            CMD(s.pc_load, mcGetInfo(s.p, 0, &s.type, &s.freec, &s.fmt));
            if (s.r >= -2) break;
        }
        if (!s.open) printf("[mc] port=%d r=%d type=%d free_kb=%d\n", s.p, s.r, s.type, s.freec);
        if (s.r != 0) {
            s.sl[s.p].seen = 0;
            if (s.p == s.port) s.known = 0;   /* co_write уже не побачить −1: хай перечитає карту сам */
        }
        s.sl[s.p].c.free_kb = s.freec;
        if (!card_ok()) {
            s.sl[s.p].c.st = s.type || s.r == -2 ? GM_CARD_BAD : GM_CARD_NONE;
            continue;
        }
        if (!s.sl[s.p].seen) {
            SUB(s.pc_load, co_read(s.p));
            s.sl[s.p].seen = !s.f_err || s.f_has;   /* друга копія не читається — її й замінить наступний запис */
            s.sl[s.p].c.levels = s.f_has ? s.f_levels : -1;
            s.sl[s.p].slot = s.f_slot; s.sl[s.p].seq = s.f_seq; s.sl[s.p].crc = s.f_crc; s.sl[s.p].icon = s.f_icon;
            s.sl[s.p].c.st = s.f_has ? GM_CARD_SAVE : s.f_err ? GM_CARD_UNREAD : GM_CARD_FREE;
            if (s.f_has) s.loading = 0;
        }
        if (s.sl[s.p].c.st == GM_CARD_FREE || s.sl[s.p].c.st == GM_CARD_FULL)
            s.sl[s.p].c.st = s.sl[s.p].c.free_kb >= (int)need_clusters() ? GM_CARD_FREE : GM_CARD_FULL;
    }
    s.scans++;
    s.gap = MCS_DELAY;
    CO_END(s.pc_load, 1);
}
static HM_TAIL void take_slot(int p) {   /* збереження в слоті p — наше */
    s.port = p;
    s.known = s.has = 1;
    s.dir_ok = s.sl[p].icon;
    s.slot = s.sl[p].slot; s.seq = s.sl[p].seq; s.crc = s.sl[p].crc;
}

static void icon_free(void);
static int fail(const char *what, int why) {
    icon_free();
    s.why = why;
    s.msg = MCS_RETRY_DELAY;   /* до наступної спроби */
    printf("[mc] ERROR %s port=%d r=%d\n", what, s.port, s.r);
    s.delay = MCS_RETRY_DELAY;
    if (++s.fails >= MCS_RETRIES) { s.dirty = 0; s.fails = 0; s.missed = 1; }
    s.known = 0;   /* наступна спроба перечитає карту */
    return 1;
}
#define FAIL(st, what, why) do { (st) = 0; return fail(what, why); } while (0)

static unsigned asset_size(int k) { return k ? get32(hm_mc_icon) : (unsigned)(hm_mc_icon_sys_end - hm_mc_icon_sys); }
static int icon_unpack(void) {
    z_stream z;
    int r;
    s.icon = (unsigned char *)memalign(64, asset_size(1));
    if (!s.icon) return 0;
    memset(&z, 0, sizeof z);
    z.next_in = hm_mc_icon + 4; z.avail_in = (uInt)(hm_mc_icon_end - hm_mc_icon - 4);
    z.next_out = s.icon; z.avail_out = asset_size(1);
    if (inflateInit(&z) != Z_OK) return 0;
    r = inflate(&z, Z_FINISH);
    inflateEnd(&z);
    return r == Z_STREAM_END && !z.avail_out;
}
static void icon_free(void) { free(s.icon); s.icon = 0; }

static int co_write(void) {
    static const char *const apath[2] = { "/" MCS_DIR "/icon.sys", "/" MCS_DIR "/icon.icn" };
    CO_BEGIN(s.pc_write)
    if (s.port < 0) {
        s.n = 0;
        for (s.p = 0; s.p < 2; s.p++) {
            s.type = 0;
            CMD(s.pc_write, mcGetInfo(s.p, 0, &s.type, &s.freec, &s.fmt));
            s.sl[s.p].seen = 0;
            if (!card_ok()) continue;
            s.n = 1;
            if (s.freec >= (int)need_clusters()) { s.port = s.p; s.known = 0; break; }
        }
        if (s.port < 0) FAIL(s.pc_write, "no card with free space", s.n ? GM_CARD_E_FULL : GM_CARD_E_GONE);
    } else {
        s.type = 0;
        CMD(s.pc_write, mcGetInfo(s.port, 0, &s.type, &s.freec, &s.fmt));
        if (!card_ok()) {
            if (!s.has) s.port = -1;   /* ще нічого не збережено: наступна спроба — будь-яка карта */
            FAIL(s.pc_write, "card removed", GM_CARD_E_GONE);
        }
        if (s.r == -1) s.known = s.sl[s.port].seen = 0;
    }
    if (!s.known) {   /* карту вставлено знову або замінено: та сама, порожня чи з чужим збереженням? */
        SUB(s.pc_write, co_read(s.port));
        if (s.f_has && s.has && s.f_seq == s.seq && s.f_crc == s.crc) s.dir_ok = s.f_icon;   /* та сама */
        else if (s.f_err) FAIL(s.pc_write, "save unreadable", GM_CARD_E_READ);   /* що на карті, невідомо: не пишемо, спробуємо знову */
        else if (s.f_has) {
            printf("[mc] ERROR another save on the card: not overwritten, saving is off\n");
            s.off = OFF_OTHER;
            s.why = GM_CARD_E_OTHER;
            s.msg = MCS_RETRY_DELAY;
            s.pc_write = 0;
            return 1;
        } else s.has = s.dir_ok = 0;
        s.known = 1;
    }
    if (!s.dir_ok && s.has && s.freec < (int)need_clusters()) s.dir_ok = 1;   /* наше збереження тут уже є, застарів лише значок: місця на новий немає — лишається старий, а гра зберігається */
    if (!s.dir_ok) {
        if (s.freec < (int)need_clusters()) FAIL(s.pc_write, "card full", GM_CARD_E_FULL);
        if (!icon_unpack()) FAIL(s.pc_write, "icon: no memory", GM_CARD_E_WRITE);
        CMD(s.pc_write, mcMkDir(s.port, 0, "/" MCS_DIR));   /* тека вже є — помилка, це не завада */
        for (s.k = 0; s.k < 2; s.k++) {
            CMD(s.pc_write, mcOpen(s.port, 0, apath[s.k], MCO_NEW));
            if (s.r < 0) FAIL(s.pc_write, "create icon", GM_CARD_E_WRITE);
            s.fd = s.r;
            CMD(s.pc_write, mcWrite(s.fd, s.k ? s.icon : hm_mc_icon_sys, (int)asset_size(s.k)));
            s.n = s.r;
            CMD(s.pc_write, mcClose(s.fd));
            if (s.n != (int)asset_size(s.k) || s.r < 0) FAIL(s.pc_write, "write icon", GM_CARD_E_WRITE);
        }
        icon_free();
        s.dir_ok = 1;
    }
    s.dirty = 0;   /* далі змінене гравцем — уже в наступний запис */
    image_build(s_buf, s.has ? s.seq + 1u : 1u);
    s.k = s.has ? !s.slot : 0;
    CMD(s.pc_write, mcOpen(s.port, 0, s_path[s.k], MCO_WRITE));   /* на місці: без нових кластерів */
    if (s.r < 0) CMD(s.pc_write, mcOpen(s.port, 0, s_path[s.k], MCO_NEW));
    if (s.r < 0) { s.dirty = 1; FAIL(s.pc_write, "open", GM_CARD_E_WRITE); }
    s.fd = s.r;
    CMD(s.pc_write, mcWrite(s.fd, s_buf, MCS_SIZE));
    s.n = s.r;
    CMD(s.pc_write, mcClose(s.fd));
    if (s.n != (int)MCS_SIZE || s.r < 0) { s.dirty = 1; FAIL(s.pc_write, "write", GM_CARD_E_WRITE); }
    s.has = 1;
    s.slot = s.k;
    s.seq = get32(s_buf + 4);
    s.crc = get32(s_buf + 12);
    s.fails = s.missed = s.why = s.msg = 0;
    s.sl[s.port].seen = 1;   /* mcGetInfo з −1 (іншу карту вставлено) скине */
    s.sl[s.port].c.st = GM_CARD_SAVE;
    s.sl[s.port].c.levels = image_levels(s_buf);
    s.sl[s.port].slot = s.slot; s.sl[s.port].seq = s.seq; s.sl[s.port].crc = s.crc; s.sl[s.port].icon = 1;
    printf("[mc] saved port=%d %s seq=%u bytes=%u frames=%d\n", s.port, s_path[s.k], s.seq, get32(s_buf + 8), s.took);
    CO_END(s.pc_write, 1);
}

/* ---- файли гри ---- */
static void persist(const char *name, const char *data, unsigned long size, int deleted) {
    int k;
    if (s.next) s.next(name, data, size, deleted);
    for (k = 0; k < MCS_N && strcmp(name, s_name[k]); k++) {}
    /* скрипти збереження: file_delete, потім запис — саме видалення пропускаємо (як input_record.c: save_persist) */
    if (deleted || k == MCS_N) return;
    if (size > MCS_FILE_MAX) { printf("[mc] ERROR %s: %lu B\n", name, size); return; }
    if (!s.missed && s.have[k] && s.size[k] == size && !memcmp(s.data[k], data, size)) return;   /* те саме: карту не зношуємо */
    memcpy(s.data[k], data, size);
    s.size[k] = (unsigned)size;
    s.have[k] = s.dirty = 1;
    s.delay = MCS_DELAY;
    s.fails = 0;
}

/* Роздільність 480i замість збереженої 240p (D-90): четвертий рядок volume.dat — і в грі, і на карті (або у файлі --save) */
HM_TAIL void mc_save_480i(void) {
    static char v[64];
    unsigned long n = 0, k;
    const char *p = gm_vfs_get("volume.dat", &n);
    int ln = 0;
    if (!p || n >= sizeof v) return;
    memcpy(v, p, n);
    for (k = 0; k < n; k++) {
        if (ln == 3) { v[k] = '0'; break; }
        if (v[k] == '\n') ln++;
    }
    gm_vfs_put("volume.dat", v, n);
    if (gm_vfs_persist_hook) gm_vfs_persist_hook("volume.dat", v, n, 0);
}

HM_TAIL void mc_save_tick(void) {
    if (s.msg > 0) s.msg--;
    if (s.scanning) { if (cmd_done() && co_scan()) s.scanning = 0; return; }
    if (!s.running) {
        if (!s.dirty || s.off || s.hold || s.delay > 0) {
            if (s.dirty && !s.off && s.delay > 0) s.delay--;
            if (s.gap > 0) s.gap--;
            else if (s.open) s.scanning = 1;
            return;
        }
        s.running = 1;
        s.took = 0;
    }
    s.took++;
    if (cmd_done() && co_write()) s.running = 0;
}

HM_TAIL int mc_save_load(void) {
    void (*next)(const char *, const char *, unsigned long, int) = gm_vfs_persist_hook;
    unsigned long n = 0;
    const char *p;
    int k;
    memset(&s, 0, sizeof s);
    s.port = -1;
    for (k = 0; k < MCS_N; k++) s.given[k] = gm_vfs_get(s_name[k], &n) != 0;
    s.loading = 1;
    do { while (!cmd_done()) {} } while (!co_scan());
    s.loading = 0;
    for (k = 0; k < 2 && s.port < 0; k++) if (s.sl[k].c.st == GM_CARD_SAVE) take_slot(k);
    for (k = 0; k < 2 && s.port < 0; k++)   /* немає — перша, де вистачає місця для нового */
        if (s.sl[k].c.free_kb >= (int)need_clusters() && (s.sl[k].c.st == GM_CARD_FREE || s.sl[k].c.st == GM_CARD_UNREAD)) {
            s.port = k;
            s.known = s.sl[k].c.st == GM_CARD_FREE;   /* збереження, мабуть, є: перед записом перечитати (co_write) */
        }
#ifdef HM_DEBUG
    /* --save разом із --mc, а на карті вже є збереження: головніша карта, файл на ПК оновлюється з неї. Навпаки не можна: 2026-12-30
     * файл, що лишився на ПК від попереднього сеансу, затер так 63 збереження, зроблені з флешки. */
    for (k = 0; k < MCS_N && s.has; k++) {
        if (s.have[k]) {
            if (s.given[k]) gm_vfs_put(s_name[k], s.data[k], s.size[k]);
            if (next) next(s_name[k], s.data[k], s.size[k], 0);
        } else if (s.given[k]) gm_vfs_drop(s_name[k]);   /* файла в цьому збереженні немає */
        s.given[k] = 0;
    }
#endif
    for (k = 0; k < MCS_N; k++)   /* --save разом із --mc: перенести на порожню карту */
        if (s.given[k] && (p = gm_vfs_get(s_name[k], &n)) != 0) persist(s_name[k], p, n, 0);
    s.next = next;
    gm_vfs_persist_hook = persist;
    printf("[mc] load: port=%d save=%s seq=%u\n", s.port, s.has ? s_path[s.slot] : "none", s.seq);
    return s.has ? 1 : s.port >= 0 ? 0 : -1;
}

/* ---- вибір карти (D-96) ---- */
HM_TAIL int mc_save_ask(void) {
    int k, n[GM_CARD_UNREAD + 1] = { 0 }, first = !s.asked;
    s.asked = 1;
    if (s.missed || s.off == OFF_OTHER) return GM_CARD_ASK_FAILED;
    if (!first) return GM_CARD_ASK_NO;
    for (k = 0; k < 2; k++) n[s.sl[k].c.st]++;
    k = n[GM_CARD_SAVE] == 2 ? GM_CARD_ASK_SAVE : n[GM_CARD_SAVE] ? GM_CARD_ASK_NO : n[GM_CARD_UNREAD] || !n[GM_CARD_FREE] ? GM_CARD_ASK_NOWHERE :
        n[GM_CARD_FREE] == 2 ? GM_CARD_ASK_SLOT : GM_CARD_ASK_NO;
    s.hold = k != GM_CARD_ASK_NO;
    return k;
}
HM_TAIL void mc_save_open(int on) { s.open = on; s.scans = s.gap = 0; }
/* у слоті k — та карта, куди пише гра: з нашим збереженням або (ще нічого не записано) з місцем для нього */
static HM_TAIL int slot_ours(int k) {
    if (k != s.port) return 0;
    if (!s.has) return s.sl[k].c.st == GM_CARD_FREE;
    return s.sl[k].c.st == GM_CARD_SAVE && s.sl[k].seq == s.seq && s.sl[k].crc == s.crc;
}
HM_TAIL int mc_save_slots(GMCardSlot out[2], int *cur, int *need_kb) {
    int k;
    *cur = -1;
    for (k = 0; k < 2; k++) {
        out[k] = s.sl[k].c;
        out[k].ours = slot_ours(k);
        if (out[k].ours && !s.off && !s.hold) *cur = k;
    }
    *need_kb = (int)need_clusters();
    return s.scans > 0;
}
static HM_TAIL void settle(void) {   /* дочекатися команд, що вже йдуть: частки секунди */
    while (s.scanning) if (cmd_done() && co_scan()) s.scanning = 0;
    while (s.running) if (cmd_done() && co_write()) s.running = 0;
}
HM_TAIL int mc_save_pick(int slot, int how) {
    int k;
    settle();
    s.hold = 0;
    if (slot < 0) {
        s.off = OFF_USER;
        s.missed = s.why = s.msg = 0;
        return 0;
    }
    if (how == GM_CARD_LOAD) {
        for (k = 0; k < MCS_N; k++) s.have[k] = s.given[k] = 0;
        s.loading = 1;
        do { while (!cmd_done()) {} } while (!co_read(slot));
        s.loading = 0;
        s.sl[slot].seen = 0;
        if (!s.f_has) {   /* карту щойно вийняли: файли гри ті самі, зберегти їх — уже новий вибір */
            for (k = 0; k < MCS_N; k++) s.have[k] = s.size[k] > 0;
            return -1;
        }
        s.sl[slot].slot = s.f_slot; s.sl[slot].seq = s.f_seq; s.sl[slot].crc = s.f_crc; s.sl[slot].icon = s.f_icon;
        take_slot(slot);
        for (k = 0; k < MCS_N; k++) if (!s.have[k]) { s.size[k] = 0; gm_vfs_drop(s_name[k]); }   /* файла в цьому збереженні немає */
        s.off = s.dirty = s.fails = s.missed = s.why = s.msg = 0;
        return 1;
    }
    if (how == GM_CARD_OVERWRITE) take_slot(slot);
    else if (!slot_ours(slot)) {
        s.port = slot;
        s.known = s.sl[slot].seen;
        s.has = s.dir_ok = 0;
    } else if (!s.missed && !s.off) return 0;   /* та сама карта, усе записано */
    s.off = s.fails = s.missed = s.why = s.msg = s.delay = 0;
    for (k = 0; k < MCS_N; k++) s.dirty |= s.have[k];
    return 0;
}
HM_TAIL int mc_save_busy(void) { return s.running || (s.dirty && !s.off && !s.hold && !s.fails); }
HM_TAIL int mc_save_failed(int *slot) { *slot = s.port; return s.msg > 0 ? s.why : GM_CARD_OK; }

HM_TAIL void mc_save_finish(void (*wait)(void)) {
    int k;
    if (s.missed) { s.dirty = 1; s.missed = 0; }
    for (k = 0; k < 600 && (s.running || (s.dirty && !s.off && !s.hold)); k++) {
        if (!s.running) s.delay = 0;
        mc_save_tick();
        wait();
    }
}
