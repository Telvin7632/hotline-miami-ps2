/* res_load_check.c — src/platform/ps2/res_load.c на ПК (test_art.py: test_loader): ART_BIN. Потік читання — співпрограма (ucontext): вона віддає
 * процесор лише там, де на консолі чекає (open, read, lseek, close, printf, DelayThread), а головний «потік» — будь-де між викликами. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include <unistd.h>
#include <fcntl.h>

static ucontext_t s_main, s_co;
static char s_co_stack[1 << 18];
static int s_in, s_live, s_threads, s_banks, s_fail_open, s_mallocs;
static long s_reads, s_break_at = -1;
static void (*s_fn)(void *);
static void co_yield(void) { if (s_in) { s_in = 0; swapcontext(&s_co, &s_main); } }
static void co_run(void) { if (s_live && !s_in) { s_in = 1; swapcontext(&s_main, &s_co); } }

static int t_open(const char *p, int f) { co_yield(); (void)p; return s_fail_open ? -1 : open(getenv("ART"), f); }
static int t_read(int fd, void *d, unsigned n) { co_yield(); return s_break_at >= 0 && s_reads++ >= s_break_at ? -1 : (int)read(fd, d, n); }
static long t_lseek(int fd, long at, int w) { co_yield(); return (long)lseek(fd, at, w); }
static int t_close(int fd) { co_yield(); return close(fd); }
static int t_printf(const char *f, ...) { (void)f; co_yield(); return 0; }
static void *t_malloc(size_t n) { s_mallocs++; return malloc(n); }
static void t_free(void *p) { if (p) s_mallocs--; free(p); }
#define open t_open
#define read t_read
#define lseek t_lseek
#define close t_close
#define printf t_printf
#define malloc t_malloc
#define free t_free
#include "kernel.h"
typedef struct { unsigned v[7]; } Raw;
static Raw t_raw;
static unsigned char *t_art;
#define hm_art_info (*(const ArtInfo *)(const void *)&t_raw)
#define hm_art t_art
#define t_info hm_art_info
#include "../../../src/platform/ps2/res_load.c"
#undef open
#undef read
#undef lseek
#undef close
#undef printf
#undef malloc
#undef free

int _gp;
int GetThreadId(void) { return 1; }
int ReferThreadStatus(int id, ee_thread_status_t *s) { (void)id; s->current_priority = 1; return 0; }
int ChangeThreadPriority(int id, int p) { (void)id; (void)p; return 0; }
int CreateThread(ee_thread_t *t) { s_fn = (void (*)(void *))t->func; return 2; }
static void co_main(void) { s_fn(0); }
int StartThread(int id, void *a) {
    (void)id; (void)a;
    if (s_live) { fprintf(stderr, "two loaders\n"); exit(1); }
    s_threads++; s_live = 1;
    getcontext(&s_co);
    s_co.uc_stack.ss_sp = s_co_stack; s_co.uc_stack.ss_size = sizeof s_co_stack; s_co.uc_link = &s_main;
    makecontext(&s_co, co_main, 0);
    co_run();
    return 0;
}
void ExitDeleteThread(void) { s_in = 0; s_live = 0; setcontext(&s_main); }
void DelayThread(int us) { (void)us; if (s_in) co_yield(); else co_run(); }
void snd_ps2_bank(void) { int k; s_banks++; for (k = 0; k < 20; k++) co_yield(); }

static unsigned char *s_file;
static void bad(const char *what, unsigned long at) { fprintf(stderr, "%s at %lu\n", what, at); exit(1); }
static void check(unsigned long at, unsigned long n, int want) {
    const unsigned char *p = res_load_get(at, n);
    if (!p != !want) bad(want ? "no data" : "data of another language", at);
    if (p && memcmp(p, s_file + 2048 + at, n)) bad("wrong bytes", at);
}
static void reset(void) {
    while (s_live) co_run();
    res_load_lang(-1);
    memset(&s_r, 0, sizeof s_r); s_r.kind = s_r.have = -1;
    memset(t_art, 0xA5, t_info.size);
}
int main(int argc, char **argv) {
    FILE *f = fopen(argv[1], "rb");
    long n;
    int k, sw = 0, lang = -1, broken, nofile, kinds = ART_LANGS;
    (void)argc;
    setenv("ART", argv[1], 1);
    fseek(f, 0, SEEK_END); n = ftell(f); rewind(f);
    s_file = (unsigned char *)malloc((size_t)n);
    if (fread(s_file, 1, (size_t)n, f) != (size_t)n) return 2;
    fclose(f);
    memcpy(&t_raw, s_file + 4, sizeof t_raw);
    t_art = (unsigned char *)malloc(t_info.size); memset(t_art, 0xA5, t_info.size);
    while (kinds > 1 && t_info.lang[kinds] == t_info.lang[kinds - 1]) kinds--;   /* видання GOG: японської немає, її набір порожній, і гра його не просить */
    srand(7);
    res_load_start("mass:x.elf");
    res_load_lang(kinds - 1);   /* мова з карти: набір — раніше за решту */
    while (s_r.have != kinds - 1) co_run();
    if (s_r.got > 0 || s_banks > 1) bad("language fonts are late", s_r.got);
    for (k = 0; k < 4000; k++) {
        unsigned long at, len;
        int t = rand() % 100;
        if (t < 6) { lang = rand() % (kinds + 1) - 1; if (!res_load_lang(lang)) bad("lang", (unsigned long)lang); sw++; }
        else if (t < 40) { int j = rand() % (k < 400 ? 3 : 40); while (j--) co_run(); }
        else if (t < 70) { len = 1 + (unsigned long)rand() % 60000; at = (unsigned long)rand() % (t_info.size - len); if (k > 60 || at < 400000) check(at, len, 1); }
        else {
            int q = rand() % kinds;
            unsigned long room = t_info.lang[q + 1] - t_info.lang[q];
            len = 1 + (unsigned long)rand() % 30000; at = t_info.lang[q] + (unsigned long)rand() % (room - len);
            if (k == 0) lang = kinds - 1;
            check(at, len, q == s_r.kind);
        }
    }
    reset();
    if (s_banks != 1) bad("bank read again", (unsigned long)s_banks);
    s_break_at = 60; s_reads = 0;   /* обрив посеред файла */
    res_load_start("mass:x.elf");
    while (s_live) co_run();
    broken = res_load_error() != 0 && res_load_get(t_info.size - 10, 10) == 0;
    s_break_at = -1;
    reset();
    s_fail_open = 1;
    res_load_start("mass:x.elf");
    res_load_lang(0);
    broken &= res_load_get(t_info.lang[0], 100) == 0;
    while (s_live) co_run();
    nofile = res_load_error() != 0;
    reset();
    fprintf(stdout, "res_load ok switches=%d threads=%d leaks=%d broken=%d nofile=%d\n", sw, s_threads, s_mallocs, broken, nofile);
    return 0;
}
