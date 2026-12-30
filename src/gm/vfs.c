/*
 * vfs.c — віртуальна файлова система для файлових функцій GML.
 *
 * Гра працює з файлами в working_directory: маркери налаштувань (steamon/steamoff, xbox, blood,
 * surfaces, skip, restartmusic, alienware), збереження (saves.dat, achievements.dat, mask.nfo,
 * volume.dat, keyboard.dat) і тимчасовий стан (tempsave.sav через game_save/game_load — R2).
 * Тут файли живуть у пам'яті; платформа задає початкові файли (gm_vfs_put) і зберігає зміни
 * (gm_vfs_persist_hook: PS2 — Memory Card, mc_save.c, D-91; з --save — файл, input_record.c).
 *
 * working_directory = "" — шляхи в коді гри мають вигляд "\name"; ключ файла — ім'я після
 * останнього '\' або '/', без урахування регістру (файлова система Windows).
 */
#include "rt.h"
#include "alloc_log.h"
#include "hm_tail.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct VFile {
    struct VFile *next;
    char name[64];
    char *data;
    size_t size, cap;
} VFile;

static VFile *s_files;
void (*gm_vfs_persist_hook)(const char *name, const char *data, unsigned long size, int deleted);

static void key_of(const char *path, char *out) {
    const char *p = path, *q;
    size_t k = 0;
    for (q = path; *q; q++) if (*q == '\\' || *q == '/') p = q + 1;
    for (; *p && k < 63; p++) out[k++] = (char)((*p >= 'A' && *p <= 'Z') ? *p + 32 : *p);
    out[k] = 0;
}

static VFile *find(const char *path, int create) {
    char key[64];
    VFile *f;
    key_of(path, key);
    for (f = s_files; f; f = f->next) if (strcmp(f->name, key) == 0) return f;
    if (!create) return 0;
    f = (VFile *)calloc(1, sizeof(VFile));
    if (!f) { gm_alloc_fail("vfs file", (unsigned long)sizeof(VFile)); return 0; }
    strcpy(f->name, key);
    f->next = s_files;
    s_files = f;
    return f;
}

static void persist(VFile *f, int deleted) {
    if (gm_vfs_persist_hook) gm_vfs_persist_hook(f->name, f->data ? f->data : "", f->size, deleted);
    if (!deleted && (!strcmp(f->name, "saves.dat") || !strcmp(f->name, "achievements.dat"))) gm_ach_saving();
}

void gm_vfs_put(const char *name, const char *data, unsigned long size) {
    VFile *f = find(name, 1);
    char *nd;
    if (!f) return;
    nd = (char *)malloc(size + 1);
    if (!nd) { gm_alloc_fail("vfs file data", (unsigned long)size + 1); return; }
    if (size && data) memcpy(nd, data, size);
    nd[size] = 0;
    free(f->data);
    f->data = nd;
    f->size = f->cap = size;
}

int gm_vfs_take(const char *name, char *data, unsigned long size, unsigned long cap) {
    VFile *f = find(name, 1);
    if (!f) return 0;
    free(f->data);
    f->data = data;
    f->size = size;
    f->cap = cap;
    return 1;
}

/* Прибрати файл без обробника збереження: платформа замінює всі файли збереження разом (mc_save.c: mc_save_pick) */
HM_TAIL void gm_vfs_drop(const char *name) {
    VFile *f = find(name, 0), **p;
    if (!f) return;
    for (p = &s_files; *p != f; p = &(*p)->next) {}
    *p = f->next;
    free(f->data);
    free(f);
}

/* Вміст файла (0 — немає): для game_load (знімок game_save лежить у VFS, на Memory Card не пишеться). */
const char *gm_vfs_get(const char *name, unsigned long *size) {
    VFile *f = find(name, 0);
    if (!f || !f->data) return 0;
    *size = f->size;
    return f->data;
}

/* ---- текстові файли (дескриптори 1..) ---- */
#define MAX_TF 32
typedef struct { VFile *f; size_t pos; int mode; } TFile;   /* mode: 1 читання, 2 запис */
static TFile s_tf[MAX_TF];

static void remove_file(const char *path) {
    char key[64];
    VFile **pp, *f;
    int h;
    key_of(path, key);
    for (pp = &s_files; (f = *pp) != 0; pp = &f->next)
        if (strcmp(f->name, key) == 0) {
            *pp = f->next;
            for (h = 1; h < MAX_TF; h++)
                if (s_tf[h].f == f) { s_tf[h].f = 0; s_tf[h].mode = 0; }
            persist(f, 1);
            free(f->data);
            free(f);
            return;
        }
}

static void append(VFile *f, const char *s, size_t n) {
    if (f->size + n + 1 > f->cap) {
        size_t ncap = (f->size + n + 1) * 2;
        char *nd = (char *)realloc(f->data, ncap);
        if (!nd) { gm_alloc_fail("vfs append", (unsigned long)ncap); return; }
        f->data = nd;
        f->cap = ncap;
    }
    if (n && s) memcpy(f->data + f->size, s, n);
    f->size += n;
    f->data[f->size] = 0;
}

#define BI(name) GMValue gmb_##name(GMCtx *ctx, int argc, const GMValue *argv)
#define UNUSED (void)ctx; (void)argc; (void)argv
#define STR(k) (((k) < argc && argv[k].s) ? argv[k].s : "")
#define INT(k) ((k) < argc ? gm_round_int(argv[k].r) : 0)

static GMValue mk(const char *s, size_t n) {
    char *p;
    GMValue v;
    {   /* рядки рантайму — C-рядки: збирач (gm_str_gc_end) крокує блоком по strlen — довжина не довша за перший \0 */
        const char *z = (const char *)memchr(s, 0, n);
        if (z) n = (size_t)(z - s);
    }
    p = gm_str_alloc(n);
    if (!p) { gm_runtime_error("out of memory"); return GM_UNDEF; }
    memcpy(p, s, n);
    p[n] = 0;
    v.r = 0;
    v.s = p;
    return v;
}

static TFile *tf(int h) {
    if (h < 1 || h >= MAX_TF || !s_tf[h].f) { gm_runtime_error("file: invalid handle"); return 0; }
    return &s_tf[h];
}
static int tf_open(VFile *f, int mode) {
    int h;
    for (h = 1; h < MAX_TF; h++)
        if (!s_tf[h].f) { s_tf[h].f = f; s_tf[h].pos = 0; s_tf[h].mode = mode; return h; }
    gm_runtime_error("file: too many open files");
    return -1;
}

/* DEVIATION(D-95): EXPOSED (rmEurogamer, 22-й пункт вибору рівнів) гра й порт відкривають після SHOWDOWN, лише якщо поруч є файл-позначка
 * exposed.lvl (objLevelSelect Create; HotlineGL.exe 0x5ff85e). Сам рівень є в кожній копії, а файл на PS2 покласти нікуди — тож він «є». */
int gm_exposed HM_BSS_TAIL = 1;
static HM_TAIL int exposed_mark(const char *path) {
    char key[64];
    key_of(path, key);
    return gm_exposed && strcmp(key, "exposed.lvl") == 0;
}
BI(file_exists) { UNUSED; return gm_num((gm_real)(find(STR(0), 0) != 0 || exposed_mark(STR(0)))); }
BI(file_delete) { UNUSED; remove_file(STR(0)); return GM_UNDEF; }
BI(file_text_open_write) {
    VFile *f = find(STR(0), 1);
    UNUSED;
    if (!f) return gm_num(-1);
    f->size = 0;
    if (f->data) f->data[0] = 0;
    return gm_num((gm_real)tf_open(f, 2));
}
BI(file_text_open_read) {
    VFile *f = find(STR(0), 0);
    UNUSED;
    if (!f) { gm_runtime_error("file_text_open_read: file does not exist"); return gm_num(-1); }
    return gm_num((gm_real)tf_open(f, 1));
}
BI(file_text_close) {
    TFile *t = tf(INT(0));
    UNUSED;
    if (!t) return GM_UNDEF;
    if (t->mode == 2) persist(t->f, 0);
    t->f = 0;
    return GM_UNDEF;
}
BI(file_text_write_string) {
    TFile *t = tf(INT(0));
    UNUSED;
    if (t && t->mode == 2) {
        const char *s = (argc > 1) ? gm_value_to_string(argv[1]) : "";
        append(t->f, s, strlen(s));
    }
    return GM_UNDEF;
}
BI(file_text_writeln) { TFile *t = tf(INT(0)); UNUSED; if (t && t->mode == 2) append(t->f, "\r\n", 2); return GM_UNDEF; }
BI(file_text_eof) { TFile *t = tf(INT(0)); UNUSED; return gm_num((gm_real)(!t || t->pos >= t->f->size)); }
BI(file_text_readln) {
    TFile *t = tf(INT(0));
    UNUSED;
    if (!t) return GM_UNDEF;
    while (t->pos < t->f->size && t->f->data[t->pos] != '\n') t->pos++;
    if (t->pos < t->f->size) t->pos++;
    return GM_UNDEF;
}
BI(file_text_read_string) {   /* до кінця рядка, без переносу */
    TFile *t = tf(INT(0));
    size_t b;
    UNUSED;
    if (!t) return mk("", 0);
    b = t->pos;
    while (t->pos < t->f->size && t->f->data[t->pos] != '\r' && t->f->data[t->pos] != '\n') t->pos++;
    if (t->pos == b || !t->f->data) return mk("", 0);
    return mk(t->f->data + b, t->pos - b);
}
BI(file_text_read_real) {
    TFile *t = tf(INT(0));
    gm_real r = 0, scale = 1;
    int neg = 0, frac = 0;
    UNUSED;
    if (!t) return GM_UNDEF;
    while (t->pos < t->f->size && (t->f->data[t->pos] == ' ' || t->f->data[t->pos] == '\t' ||
           t->f->data[t->pos] == '\r' || t->f->data[t->pos] == '\n')) t->pos++;
    if (t->pos < t->f->size && (t->f->data[t->pos] == '-' || t->f->data[t->pos] == '+')) neg = t->f->data[t->pos++] == '-';
    for (; t->pos < t->f->size; t->pos++) {
        char c = t->f->data[t->pos];
        if (c == '.') { if (frac) break; frac = 1; continue; }
        if (c < '0' || c > '9') break;
        if (frac) { scale /= 10; r += (gm_real)(c - '0') * scale; }
        else r = r * 10 + (gm_real)(c - '0');
    }
    return gm_num(neg ? -r : r);
}
