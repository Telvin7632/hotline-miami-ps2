/*
 * mc_fake.c — модель libmc і карти для test_mc_save.py. Поведінка — за описом libmc.h і кодами mcman: команди асинхронні й по одній,
 * mcGetInfo повертає −1 один раз після вставляння карти, створення файла без теки — −4, прапорці 0x1 / 0x2 / 0x200.
 */
#include "libmc.h"
#include <stdio.h>
#include <string.h>

#define FILES 16
#define FMAX 70000
typedef struct { char name[64]; int dir, size; unsigned char data[FMAX]; } File;
typedef struct { int type, formatted, fresh, total_kb; File f[FILES]; } Card;

static Card s_card[2];
static int s_in[2];                 /* карта вставлена */
static struct { int port; File *f; int pos, mode; } s_fd[4];
static int s_pending, s_result, s_wait;
int fk_latency = 2;                 /* скільки опитувань триває команда */
int fk_cut_at = -1, fk_cut_bytes;   /* вимкнення живлення на команді № (запис — після стількох байтів) */
int fk_dead, fk_cmds, fk_overlap, fk_writes, fk_glitch;
int fk_open_glitch, fk_read_glitch;   /* стільки наступних mcOpen / mcRead — відмова (−12: карту не розпізнано) */
char fk_bad[2][64];                   /* файл (на будь-якій карті), який карта не віддає: читання — код відмови, доки його не перезаписано */
int fk_vfs_n; char fk_vfs_name[8][32]; unsigned fk_vfs_size[8]; char fk_vfs_data[8][1024];

unsigned char hm_mc_icon_sys[964] = { 'P', 'S', '2', 'D' }, hm_mc_icon[64];   /* значок стискає fk_icon */
__asm__(".globl hm_mc_icon_sys_end\n.set hm_mc_icon_sys_end, hm_mc_icon_sys + 964\n.globl hm_mc_icon_end\n.set hm_mc_icon_end, hm_mc_icon + 64\n");

void (*gm_vfs_persist_hook)(const char *name, const char *data, unsigned long size, int deleted);
void gm_vfs_put(const char *name, const char *data, unsigned long size) {
    int k;
    for (k = 0; k < fk_vfs_n && strcmp(fk_vfs_name[k], name); k++) {}
    if (k == fk_vfs_n) strcpy(fk_vfs_name[fk_vfs_n++], name);
    fk_vfs_size[k] = (unsigned)size;
    memcpy(fk_vfs_data[k], data, size);
}

const char *gm_vfs_get(const char *name, unsigned long *size) {
    int k;
    for (k = 0; k < fk_vfs_n && strcmp(fk_vfs_name[k], name); k++) {}
    if (k == fk_vfs_n) return 0;
    *size = fk_vfs_size[k];
    return fk_vfs_data[k];
}

void gm_vfs_drop(const char *name) {
    int k;
    for (k = 0; k < fk_vfs_n && strcmp(fk_vfs_name[k], name); k++) {}
    if (k == fk_vfs_n || --fk_vfs_n == k) return;
    memcpy(fk_vfs_name[k], fk_vfs_name[fk_vfs_n], sizeof fk_vfs_name[k]);
    fk_vfs_size[k] = fk_vfs_size[fk_vfs_n];
    memcpy(fk_vfs_data[k], fk_vfs_data[fk_vfs_n], sizeof fk_vfs_data[k]);
}

void fk_insert(int port, int type, int formatted, int total_kb, int blank) {
    if (blank) memset(&s_card[port], 0, sizeof s_card[port]);
    s_card[port].type = type; s_card[port].formatted = formatted; s_card[port].total_kb = total_kb;
    s_card[port].fresh = 1;
    s_in[port] = 1;
}
void fk_remove(int port) { s_in[port] = 0; }
void fk_swap(void) { static Card t; t = s_card[0]; s_card[0] = s_card[1]; s_card[1] = t; s_card[0].fresh = s_card[1].fresh = 1; }
void fk_power(void) {   /* увімкнення консолі: карти — ті самі, решта — з нуля */
    memset(s_fd, 0, sizeof s_fd);
    s_pending = fk_dead = fk_cmds = fk_vfs_n = 0;
    fk_cut_at = -1;
    s_card[0].fresh = s_card[1].fresh = 1;
    gm_vfs_persist_hook = 0;
}
static File *find(int port, const char *name) {
    int k;
    for (k = 0; k < FILES; k++) if (!strcmp(s_card[port].f[k].name, name)) return &s_card[port].f[k];
    return 0;
}
int fk_size(int port, const char *name) { File *f = find(port, name); return f ? f->dir ? -2 : f->size : -1; }
unsigned char *fk_data(int port, const char *name) { File *f = find(port, name); return f ? f->data : 0; }
int fk_files(int port) { int k, n = 0; for (k = 0; k < FILES; k++) n += s_card[port].f[k].name[0] != 0; return n; }
static int free_kb(int port) {
    int k, n = s_card[port].total_kb;
    for (k = 0; k < FILES; k++) if (s_card[port].f[k].name[0]) n -= 1 + (s_card[port].f[k].size + 1023) / 1024;
    return n;
}
static File *make(int port, const char *name, int dir) {
    int k;
    for (k = 0; k < FILES; k++) if (!s_card[port].f[k].name[0]) {
        strcpy(s_card[port].f[k].name, name);
        s_card[port].f[k].dir = dir; s_card[port].f[k].size = 0;
        return &s_card[port].f[k];
    }
    return 0;
}

static int begin(void) {   /* 0 — команду прийнято */
    if (s_pending) { fk_overlap++; return 1; }
    if (fk_dead) { s_pending = 1; s_wait = 1 << 30; return 0; }
    s_pending = 1; s_wait = fk_latency; s_result = 0;
    if (fk_cmds++ == fk_cut_at) { fk_dead = 1; s_wait = 1 << 30; }
    return 0;
}
int mcSync(int mode, int *cmd, int *result) {
    (void)mode; (void)cmd;
    if (!s_pending) return -1;
    if (s_wait-- > 0) return 0;
    s_pending = 0;
    *result = s_result;
    return 1;
}
#define GONE(port) (!s_in[port])
int mcGetInfo(int port, int slot, int *type, int *freec, int *format) {
    Card *c = &s_card[port];
    (void)slot; (void)format;
    if (begin()) return 1;
    if (fk_dead) return 0;
    if (fk_glitch > 0) { fk_glitch--; *type = 0; s_result = -11; return 0; }
    if (GONE(port)) { *type = 0; s_result = -11; return 0; }
    *type = c->type;
    *freec = c->formatted ? free_kb(port) : 0;
    s_result = !c->formatted ? -2 : c->fresh ? -1 : 0;
    c->fresh = 0;
    return 0;
}
int mcOpen(int port, int slot, const char *name, int mode) {
    File *f;
    int k;
    (void)slot;
    if (begin()) return 1;
    if (GONE(port)) { s_result = -11; return 0; }
    if (fk_open_glitch > 0) { fk_open_glitch--; s_result = -12; return 0; }
    f = find(port, name);
    if (!(mode & 3)) { s_result = -5; return 0; }   /* O_RDONLY newlib = 0 */
    if (!f) {
        char dir[64];
        strcpy(dir, name);
        *strrchr(dir, '/') = 0;
        if (!(mode & sceMcFileCreateFile) || !find(port, dir)) { s_result = -4; return 0; }
        if (fk_dead) return 0;
        if (free_kb(port) < 1) { s_result = -3; return 0; }
        f = make(port, name, 0);
    } else if (mode & sceMcFileCreateFile) f->size = 0;
    if (fk_dead) return 0;
    for (k = 0; s_fd[k].f; k++) {}
    s_fd[k].port = port; s_fd[k].f = f; s_fd[k].pos = 0; s_fd[k].mode = mode;
    s_result = k;
    return 0;
}
int mcClose(int fd) { if (begin()) return 1; s_result = GONE(s_fd[fd].port) ? -11 : 0; s_fd[fd].f = 0; return 0; }
static char *bad(const File *f) { return !strcmp(fk_bad[0], f->name) ? fk_bad[0] : !strcmp(fk_bad[1], f->name) ? fk_bad[1] : 0; }
int mcRead(int fd, void *buffer, int size) {
    int n;
    if (begin()) return 1;
    if (GONE(s_fd[fd].port)) { s_result = -11; return 0; }
    if (fk_read_glitch > 0) { fk_read_glitch--; s_result = -12; return 0; }
    if (bad(s_fd[fd].f)) { s_result = -12; return 0; }
    if (!(s_fd[fd].mode & 1)) { s_result = -5; return 0; }
    n = s_fd[fd].f->size - s_fd[fd].pos;
    if (n > size) n = size;
    memcpy(buffer, s_fd[fd].f->data + s_fd[fd].pos, (unsigned)n);
    s_fd[fd].pos += n;
    s_result = n;
    return 0;
}
int mcWrite(int fd, const void *buffer, int size) {
    File *f = s_fd[fd].f;
    int n = size;
    if (begin()) return 1;
    if (GONE(s_fd[fd].port)) { s_result = -11; return 0; }
    if (!(s_fd[fd].mode & 2)) { s_result = -5; return 0; }
    fk_writes++;
    if (fk_dead && n > fk_cut_bytes) n = fk_cut_bytes;
    memcpy(f->data + s_fd[fd].pos, buffer, (unsigned)n);
    if (bad(f)) bad(f)[0] = 0;
    s_fd[fd].pos += n;
    if (f->size < s_fd[fd].pos) f->size = s_fd[fd].pos;
    s_result = n;
    return 0;
}
int mcMkDir(int port, int slot, const char *name) {
    (void)slot;
    if (begin()) return 1;
    if (GONE(port)) { s_result = -11; return 0; }
    if (find(port, name)) { s_result = -4; return 0; }
    if (!fk_dead) make(port, name, 1);
    return 0;
}

/* гра */
#include "mc_save.h"
void fk_write(const char *name, const char *data, unsigned size) { gm_vfs_persist_hook(name, "", 0, 1); gm_vfs_persist_hook(name, data, size, 0); }
static int s_next_n;
static void next_hook(const char *name, const char *data, unsigned long size, int deleted) { (void)name; (void)data; (void)size; s_next_n += !deleted; }
int fk_next(int install) { if (install) gm_vfs_persist_hook = next_hook, s_next_n = 0; return s_next_n; }   /* обробник --save */
void fk_ticks(int n) { while (n-- > 0) mc_save_tick(); }
static void nowait(void) {}
void fk_finish(void) { mc_save_finish(nowait); }
