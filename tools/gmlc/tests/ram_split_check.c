/* ram_split_check.c — хостова перевірка поділу RAM (src/platform/ps2/ram_split.c) і знімків (src/gm/blobz.c). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blobz.h"
#include "ram_split.h"

#define REGION (20ul << 20)          /* ≈ вільна RAM PS2 */
#define NMAX 400
static unsigned *g_t[NMAX];
static unsigned char *g_lo, *g_hi;

static int tile_ok(int k) {
    unsigned char *p = (unsigned char *)g_t[k];
    int j;
    if (((size_t)p & 63u) || p < g_lo || p + RA_TILE_BYTES > g_hi) return 0;
    for (j = 0; j < NMAX; j++)
        if (j != k && g_t[j]) {
            unsigned char *q = (unsigned char *)g_t[j];
            if (p < q + RA_TILE_BYTES && q < p + RA_TILE_BYTES) return 0;
        }
    return 1;
}

static unsigned *g_spare;
static int give_back(void) { if (!g_spare) return 0; ra_tile_free(g_spare); g_spare = 0; return 1; }

static int g_brk_n;
static int brk_compact(int step) {   /* як ss_compact: найнижчий — у дірку */
    int k;
    if (step) return 0;
    g_brk_n++;
    while (ra_holes())
        for (k = 0; k < NMAX; k++)
            if (g_t[k] && ra_tile_lowest_movable(g_t[k])) { unsigned *p = ra_tile_alloc(); ra_tile_free(g_t[k]); g_t[k] = p; break; }
    return 1;
}

static int run_tiles(void) {
    void *mem = malloc(REGION + 64u);
    unsigned n, gap, gmin, full = 0;
    int k, round, bad = 0;
    unsigned seed = 1;
    ra_test_region(mem, REGION);
    ra_test_heap_tiles(0);   /* malloc ПК не залежить від brk_move: місткість рахуємо лише в області */
    g_lo = (unsigned char *)mem; g_hi = g_lo + REGION;
    if (ra_test_sbrk(8l << 20) == (void *)-1) bad++;          /* купа 8 МБ */
    /* 40 «кімнат»: зайняти все, звільнити, а купа щоразу росте на 1000 байтів — місткість тайлів не падає */
    for (round = 0; round < 40; round++) {
        unsigned c = 0;
        for (k = 0; k < NMAX && (g_t[k] = ra_tile_alloc()); k++) { c++; if (round == 0 && !tile_ok(k)) bad++; }
        if (round == 0) full = c;
        if (c + 1u < full) bad++;                              /* 40 КБ купи — щонайбільше один тайл */
        ra_stats(&n, &gap, &gmin);
        if (n != c || gap < RA_HEAP_MARGIN / 1024u) bad++;
        if (ra_test_sbrk(1l << 20) != (void *)-1) bad++;       /* купа не заходить у тайли */
        if (ra_test_sbrk(1000) == (void *)-1) bad++;
        for (k = 0; k < NMAX; k++) { ra_tile_free(g_t[k]); g_t[k] = 0; }
        ra_stats(&n, &gap, &gmin);
        if (n) bad++;
    }
    if (ra_test_sbrk(6l << 20) == (void *)-1) bad++;           /* усе звільнене — знову купі */
    if (ra_test_sbrk(-(6l << 20)) == (void *)-1) bad++;
    if (ra_test_sbrk(-(64l << 20)) != (void *)-1) bad++;       /* нижче початку — відмова */
    for (round = 0; round < 20000; round++) {                  /* випадковий порядок */
        seed = seed * 1103515245u + 12345u;
        k = (int)(seed >> 16) % 150;
        if (g_t[k]) { ra_tile_free(g_t[k]); g_t[k] = 0; }
        else if ((g_t[k] = ra_tile_alloc()) != 0) { if (!tile_ok(k)) bad++; }
        else bad++;
    }
    for (k = 0; k < NMAX; k++) { ra_tile_free(g_t[k]); g_t[k] = 0; }
    for (k = 0; k < 10; k++) g_t[k] = ra_tile_alloc();          /* дірка вгорі: найнижчий переноситься в неї */
    ra_tile_free(g_t[2]); g_t[2] = 0;
    if (ra_holes() != 1 || !ra_tile_lowest_movable(g_t[9]) || ra_tile_lowest_movable(g_t[8])) bad++;
    g_t[2] = ra_tile_alloc();
    ra_tile_free(g_t[9]); g_t[9] = 0;
    if (ra_holes() != 0 || g_t[2] < g_t[3] || !ra_tile_lowest_movable(g_t[8])) bad++;
    for (k = 0; k < NMAX; k++) { ra_tile_free(g_t[k]); g_t[k] = 0; }
    for (k = 0; k < NMAX && (g_t[k] = ra_tile_alloc()); k++) ;  /* тісно: спершу ra_tight_hook, тоді відмова */
    g_spare = g_t[5]; g_t[5] = 0;
    ra_tight_hook = give_back;
    if (!(g_t[5] = ra_tile_alloc()) || g_spare || ra_tile_alloc() || !ra_tight()) bad++;
    ra_tight_hook = 0;
    for (k = 0; k < 40; k++) { ra_tile_free(g_t[k]); g_t[k] = 0; }   /* 40 дірок угорі; купі треба 2 МБ понад проміжок */
    if (ra_test_sbrk(2l << 20) != (void *)-1) bad++;
    ra_brk_hook = brk_compact;
    if (ra_test_sbrk(2l << 20) == (void *)-1 || g_brk_n != 1) bad++;
    for (k = 0; k < NMAX; k++) if (g_t[k] && !tile_ok(k)) bad++;
    ra_test_sbrk(-(2l << 20));
    ra_brk_hook = 0;
    ra_test_heap_tiles(1);                                      /* область повна — місце в купі */
    for (k = 0; k < NMAX; k++) if (!g_t[k] && !(g_t[k] = ra_tile_alloc())) bad++;
    for (k = 0; k < NMAX; k++) { if ((size_t)g_t[k] & 63u) bad++; memset(g_t[k], k, RA_TILE_BYTES); }
    for (k = 0; k < NMAX; k++) { if (((unsigned char *)g_t[k])[0] != (unsigned char)k) bad++; ra_tile_free(g_t[k]); g_t[k] = 0; }
    ra_stats(&n, &gap, &gmin);
    if (n) bad++;
    printf("ramsplit full=%u bad=%d\n", full, bad);
    return bad;
}

static int g_hooks;
static int hook(void) { return g_hooks-- > 0; }

static int roundtrip(const unsigned char *src, size_t n, size_t *packed) {
    unsigned char *p = (unsigned char *)malloc(n ? n : 1), *q;
    size_t pn = n, cap = n, rn = 0;
    int ok;
    memcpy(p, src, n);
    if (!gm_blob_pack(&p, &pn, &cap)) { free(p); return 0; }
    *packed = pn;
    q = gm_blob_unpack(p, pn, &rn);
    ok = q && rn == n && !memcmp(q, src, n);
    free(q);
    if (pn > 8 && (p[0] | p[1] | p[2] | p[3])) {               /* обрізаний потік — 0, а не сміття */
        q = gm_blob_unpack(p, pn - 4, &rn);
        if (q) ok = 0;
        free(q);
    }
    free(p);
    return ok;
}

static int run_blobs(void) {
    static unsigned char a[300000];
    size_t k, packed = 0, noise = 0, empty = 0;
    int ok = 1;
    unsigned seed = 7;
    for (k = 0; k < sizeof a; k++) a[k] = (unsigned char)(k % 340 < 40 ? k / 340 : 0);   /* як записи інстансів */
    ok &= roundtrip(a, sizeof a, &packed);
    for (k = 0; k < sizeof a; k++) { seed = seed * 1103515245u + 12345u; a[k] = (unsigned char)(seed >> 16); }
    ok &= roundtrip(a, sizeof a, &noise);
    ok &= roundtrip(a, 0, &empty);
    ok &= gm_blob_unpack(a, 3, &k) == 0;
    gm_oom_hook = hook; g_hooks = 3;
    ok &= gm_blob_realloc(0, (size_t)-1 / 4u) == 0 && g_hooks == -1;   /* повторює, доки обробник щось звільняє */
    gm_oom_hook = 0;
    printf("blobz ok=%d ratio=%lu noise_extra=%ld\n", ok, (unsigned long)(sizeof a / packed), (long)noise - (long)sizeof a);
    return !ok;
}

int main(void) { int r = run_tiles(); r |= run_blobs(); return r ? 1 : 0; }
