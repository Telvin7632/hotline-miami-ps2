/*
 * res_load.c — решта текстур із art.bin (R9). З USB 1.1 гра в одному ELF (11.8 МБ) вантажилась 12.5 с із чорним екраном (консоль,
 * 2026-12-28), а до головного меню потрібно лише 0.5 МБ текстур: вони в ELF (data.S), решту читає цей потік, доки йдуть заставки.
 *
 * Читання — звичайний open / read (FILEIO), пріоритет вищий за головний потік: той чекає vsync опитуванням і процесора не віддає, а цьому
 * потрібно лише кілька мікросекунд між порціями. Порція мала, бо printf головного потоку чекає на той самий RPC.
 *
 * Шрифти інших мов (R8.9: 440 КБ) — у кінці файла, набір за набором; у купі — лише набір вибраної мови. Вибір (res_load_lang) потік бачить між
 * порціями й читає набір поза чергою: з мовою, збереженою на карті, шрифт меню потрібен раніше за решту. Потік уже завершився — новий.
 * Процесор один, а пріоритет потоку вищий, тож головний потік бачить його поля лише там, де той чекає (read, DelayThread, printf): між
 * перевіркою kind і busy = 1, між останньою перевіркою і alive = 0 головний потік не виконується.
 */
#include <tamtypes.h>
#include <kernel.h>
#include <delaythread.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hm_tail.h"
#include "res_load.h"
#include "snd_ps2.h"
#include "../snd/dev_path.h"

#ifdef HM_EXT_ART
#define ART_HEAD 2048   /* tools/gmlc/pack_data.py */
#define PART 32768

static unsigned char s_stack[16384] __attribute__((aligned(16)));
static unsigned char s_head[ART_HEAD] __attribute__((aligned(64)));
static struct {
    volatile unsigned got;           /* прочитано байтів hm_art */
    volatile int state;              /* 0 — читається, 1 — готово, −1 — файла немає, −2 — від іншої збірки, −3 — обрив */
    volatile unsigned waits;         /* скільки разів гра чекала на текстуру */
    const char *argv0;
    volatile int alive;              /* потік є */
    /* шрифти мови */
    unsigned char *mem, *volatile buf;   /* mem — блок купи, buf — він же з межі рядка кешу: поруч у рядку не має бути чужих даних */
    volatile int kind, have;         /* потрібний і прочитаний набір; −1 — жодного */
    volatile int busy, hold;         /* busy — потік пише в buf, hold — головний потік саме міняє buf */
    volatile unsigned lgot;
} s_r HM_BSS_TAIL = { 0, 0, 0, 0, 0, 0, 0, -1, -1, 0, 0, 0 };

static HM_TAIL int read_part(int fd, unsigned char *d, unsigned at, unsigned n, volatile unsigned *got) {
    int r = read(fd, d + at, n - at < PART ? n - at : PART);
#ifdef RES_TEST_DELAY   /* перевірка очікувань: повільна флешка, мкс на порцію */
    DelayThread(RES_TEST_DELAY);
#endif
    if (r > 0 && got) *got = at + (unsigned)r;
    return r;
}
static HM_TAIL int read_all(int fd, unsigned char *d, unsigned n, volatile unsigned *got) {
    unsigned at = 0;
    while (at < n) {
        int r = read_part(fd, d, at, n, got);
        if (r <= 0) return 0;
        at += (unsigned)r;
    }
    return 1;
}
/* набір шрифтів вибраної мови, якщо його ще немає: 0 — нічого не читалось, 1 — прочитано (місце у файлі — інше), −1 — помилка */
static HM_TAIL int lang_read(int fd) {
    int done = 0;
    while (!s_r.hold && s_r.kind >= 0 && s_r.kind != s_r.have) {
        int k = s_r.kind, ok;
        s_r.busy = 1;
        s_r.lgot = 0;
        ok = lseek(fd, (long)(ART_HEAD + hm_art_info.lang[k]), SEEK_SET) >= 0 &&
             read_all(fd, s_r.buf, hm_art_info.lang[k + 1] - hm_art_info.lang[k], &s_r.lgot);
        s_r.have = ok ? k : -1;
        s_r.busy = 0;
        if (!ok) return -1;
        done = 1;
    }
    return done;
}

static HM_TAIL int art_open(void) {
    char base[64], path[96];
    int k, fd = -1, kind = dev_kind(s_r.argv0);
    for (k = 0; k < 40 && fd < 0; k++) {   /* флешка з'являється за 1–5 с; їх може бути дві (snd_ps2.c) */
        if (k) DelayThread(250000);
        if (!dev_base(base, sizeof base, s_r.argv0, k & 1) || !dev_join(path, sizeof path, base, "art.bin")) break;
        fd = open(path, O_RDONLY);
        if (kind != DEV_USB && kind != DEV_OTHER) break;
    }
    printf("[res] %s fd=%d tries=%d\n", path, fd, k);
    return fd;
}

static HM_TAIL int art_read(int fd) {
    unsigned at = 0;
    while (at < hm_art_info.size) {
        int r = lang_read(fd);
        if (r < 0 || ((r || !at) && lseek(fd, (long)(ART_HEAD + at), SEEK_SET) < 0)) return 0;
        if ((r = read_part(fd, hm_art, at, hm_art_info.size, &s_r.got)) <= 0) return 0;
        at += (unsigned)r;
    }
    return 1;
}
static HM_TAIL void loader(void *arg) {
    int st, first = s_r.state == 0;
    (void)arg;
    do {
        int fd = art_open();
        st = fd < 0 ? -1 : !read_all(fd, s_head, ART_HEAD, 0) ? -3 : memcmp(s_head, "HMAR", 4) || memcmp(s_head + 4, &hm_art_info, sizeof hm_art_info) ? -2 : 1;
        if (st > 0 && lang_read(fd) < 0) st = -3;
        if (st < 0) s_r.state = st;   /* одразу: банк ще читатиметься дві секунди */
        if (first) {
            snd_ps2_bank();
            if (st > 0 && !art_read(fd)) st = -3;
            first = 0;
        }
        printf("[res] art state=%d kb=%u lang=%d/%d waits=%u\n", st, s_r.got / 1024u, s_r.have, s_r.kind, s_r.waits);
        if (fd >= 0) close(fd);
    } while (st > 0 && s_r.kind >= 0 && s_r.kind != s_r.have);   /* мову могли змінити й щойно */
    s_r.state = st;
    s_r.alive = 0;
    ExitDeleteThread();
}
static HM_TAIL int start(int prio) {
    ee_thread_t t;
    int id;
    memset(&t, 0, sizeof t);
    t.func = (void *)loader; t.stack = s_stack; t.stack_size = sizeof s_stack; t.gp_reg = &_gp; t.initial_priority = prio - 1;
    id = CreateThread(&t);
    s_r.alive = 1;
    if (id < 0 || StartThread(id, 0) < 0) { s_r.alive = 0; s_r.state = -3; }
    return id;
}
static HM_TAIL int my_prio(void) {
    ee_thread_status_t me;
    ReferThreadStatus(GetThreadId(), &me);
    return me.current_priority;
}

HM_TAIL void res_load_start(const char *argv0) {
    int prio = my_prio(), old = prio, id;
    s_r.argv0 = argv0;
    if (prio < 2) ChangeThreadPriority(GetThreadId(), prio = 64);   /* типово 1: вище місця для потоку читання немає */
    id = start(prio);
    printf("[res] thread=%d main_prio=%d->%d art_kb=%u\n", id, old, prio, hm_art_info.size / 1024u);
}

HM_TAIL const unsigned char *res_load_get(unsigned long at, unsigned long n) {
    const unsigned char *p = hm_art;
    volatile unsigned *got = &s_r.got;
    if (at >= hm_art_info.size) {
        int k = 0;
        while (k < ART_LANGS - 1 && at >= hm_art_info.lang[k + 1]) k++;
        if (k != s_r.kind) return 0;   /* мову вже змінено, а шрифт іще старий: до наступного draw_set_font напису не буде */
        at -= hm_art_info.lang[k];
        p = s_r.buf;
        got = &s_r.lgot;
    }
    if (*got < at + n) {
        s_r.waits++;
        while (*got < at + n) {
            if (s_r.state < 0) return 0;
            DelayThread(1000);
        }
    }
    return p + at;
}

HM_TAIL int res_load_lang(int kind) {
    unsigned char *mem = 0, *old = s_r.mem;
    if (kind == s_r.kind) return 1;
    if (kind >= 0 && !(mem = (unsigned char *)malloc(hm_art_info.lang[kind + 1] - hm_art_info.lang[kind] + 128u))) return 0;
    s_r.hold = 1;
    while (s_r.busy) DelayThread(1000);
    s_r.mem = mem;
    s_r.buf = (unsigned char *)(((unsigned long)mem + 63u) & ~63ul);
    s_r.kind = kind;
    s_r.have = -1;
    s_r.lgot = 0;
    s_r.hold = 0;
    free(old);
    if (kind >= 0 && !s_r.alive && s_r.state == 1) start(my_prio());
    printf("[res] lang fonts=%d kb=%u\n", kind, kind < 0 ? 0u : (hm_art_info.lang[kind + 1] - hm_art_info.lang[kind]) / 1024u);
    return 1;
}

HM_TAIL const char *res_load_error(void) {
    return s_r.state >= 0 ? 0 : s_r.state == -1 ? "ART.BIN NOT FOUND\nCOPY ALL THE FILES OF THE GAME" :
           s_r.state == -2 ? "ART.BIN IS FROM ANOTHER BUILD\nCOPY ALL THE FILES AGAIN" : "ART.BIN: READ ERROR";
}
#endif
