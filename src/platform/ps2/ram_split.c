/* ram_split.c — поділ вільної RAM між купою і тайлами (див. ram_split.h). */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include "ram_split.h"
#include "hm_tail.h"

#define RA_MAX 1024                  /* тайлів; на PS2 уміщується ≈ 310, запас — для hm_gssim */

static unsigned char *s_lo HM_BSS_TAIL = 0, *s_hi HM_BSS_TAIL = 0;   /* межі області */
static unsigned char *s_brk HM_BSS_TAIL = 0;                         /* кінець купи */
static unsigned *s_used HM_BSS_TAIL = 0;                             /* біти зайнятих місць, 0 — найвище */
static int s_n HM_BSS_TAIL = 0;                                      /* місць до найнижчого зайнятого включно */
static int s_tiles HM_BSS_TAIL = 0;
static unsigned long s_gap_min HM_BSS_TAIL = ~0ul;
/* brk_move: лише вільне в самій купі. volatile обов'язковий: GCC вважає, що malloc не читає глобальних змінних, і викидав «= 1»
 * перед ним — тайли розтягували купу (play25: до 1.2 МБ за вхід у велику кімнату), а brk_reclaim міг перенести тайли під растеризатором */
static volatile int s_no_grow HM_BSS_TAIL = 0;

#ifdef _EE
#include <kernel.h>
extern char _end[];
#endif

static HM_TAIL void ra_init(void) {
#ifdef _EE
    s_lo = (unsigned char *)(((uintptr_t)_end + 15u) & ~(uintptr_t)15u);
    s_hi = (unsigned char *)((uintptr_t)EndOfHeap() & ~(uintptr_t)63u);
#else
    unsigned long n = 64ul << 20;
    unsigned char *p = (unsigned char *)malloc(n + 64u);
    if (!p) return;
    s_lo = (unsigned char *)(((uintptr_t)p + 63u) & ~(uintptr_t)63u);
    s_hi = s_lo + n;
#endif
    s_brk = s_lo;
}
static unsigned char *floor_of(int n) { return s_hi - (size_t)n * RA_STRIDE; }
static void gap_note(void) {
    unsigned long g = (unsigned long)(floor_of(s_n) - s_brk);
    if (g < s_gap_min) s_gap_min = g;
}

int (*ra_brk_hook)(int step) HM_BSS_TAIL = 0;
static int s_in_brk HM_BSS_TAIL = 0;
static void *s_later HM_BSS_TAIL = 0;   /* тайли з купи, звільнені під час malloc: список у їхній же пам'яті */

/* Купа: як _sbrk у ps2sdk, але межа — найнижчий тайл, а не кінець RAM. */
static void *brk_move(ptrdiff_t incr) {
    unsigned char *old;
    if (!s_lo) ra_init();
    old = s_brk;
    if (incr > 0 && s_no_grow) return (void *)-1;
    if (incr > 0 && incr > floor_of(s_n) - s_brk) {
        int step = 0, more = ra_brk_hook && !s_in_brk;
        while (more && incr > floor_of(s_n) - s_brk) { s_in_brk = 1; more = ra_brk_hook(step++); s_in_brk = 0; }
        if (incr > floor_of(s_n) - s_brk) return (void *)-1;
    }
    if (incr < 0 && -incr > s_brk - s_lo) return (void *)-1;
    s_brk += incr;
    gap_note();
    return old;
}
#ifdef _EE
void *_sbrk(size_t incr);
HM_TAIL void *_sbrk(size_t incr) { return brk_move((ptrdiff_t)(int)incr); }   /* замість _sbrk.o з libcglue */
#else
void ra_test_region(void *lo, unsigned long bytes) {
    s_lo = (unsigned char *)(((uintptr_t)lo + 63u) & ~(uintptr_t)63u);
    s_hi = (unsigned char *)(((uintptr_t)lo + bytes) & ~(uintptr_t)63u);
    s_brk = s_lo;
    free(s_used);
    s_used = 0; s_n = s_tiles = 0; s_gap_min = ~0ul;
}
static int s_test_no_heap;
void ra_test_heap_tiles(int on) { s_test_no_heap = !on; }
void *ra_test_sbrk(long incr) { return brk_move((ptrdiff_t)incr); }
#endif

/* Місце всередині купи: вказівник malloc — перед вирівняним блоком */
static HM_TAIL unsigned *heap_tile(void) {
    unsigned char *raw;
    uintptr_t p;
#ifndef _EE
    if (s_test_no_heap) return 0;
#endif
    s_no_grow = 1;
    raw = (unsigned char *)malloc(RA_TILE_BYTES + 64u + sizeof(void *));
    s_no_grow = 0;
    if (!raw) return 0;
    p = ((uintptr_t)raw + sizeof(void *) + 63u) & ~(uintptr_t)63u;
    ((void **)p)[-1] = raw;
    s_tiles++;
    return (unsigned *)p;
}
HM_TAIL void *ra_malloc_inside(size_t n) {
    void *p;
#ifndef _EE
    if (s_test_no_heap) return 0;
#endif
    s_no_grow = 1;
    p = malloc(n);
    s_no_grow = 0;
    return p;
}
int (*ra_tight_hook)(void) HM_BSS_TAIL = 0;
HM_TAIL int ra_tight(void) { return s_lo && floor_of(s_n) - s_brk < (ptrdiff_t)RA_TIGHT; }
static int in_region(const unsigned *p) { return (const unsigned char *)p >= s_brk && (const unsigned char *)p < s_hi; }

HM_TAIL unsigned *ra_tile_alloc(void) {
    int w, k, hooked = 0;
    while (s_later && !s_in_brk) { void *raw = s_later; s_later = *(void **)raw; free(raw); }
    if (!s_lo) ra_init();
    if (!s_used && !(s_used = (unsigned *)calloc(RA_MAX / 32, sizeof(unsigned)))) return 0;
again:
    for (w = 0; w < RA_MAX / 32 && s_used[w] == ~0u; w++) ;
    if (w == RA_MAX / 32) return heap_tile();
    for (k = 0; s_used[w] >> k & 1u; k++) ;
    k += w * 32;
    if (k >= s_n) {   /* усі місця вище зайняті — новий нижній край */
        if (!hooked && ra_tight_hook && ra_tight()) { hooked = 1; if (ra_tight_hook()) goto again; }
        if (floor_of(s_n) - s_brk < (ptrdiff_t)(RA_STRIDE + RA_HEAP_MARGIN)) return heap_tile();
        s_n = k + 1;
        gap_note();
    }
    s_used[w] |= 1u << (k & 31);
    s_tiles++;
    return (unsigned *)floor_of(k + 1);
}

HM_TAIL void ra_tile_free(unsigned *p) {
    int k;
    if (!p) return;
    if (!in_region(p)) {
        void *raw = ((void **)p)[-1];
        s_tiles--;
        if (s_in_brk) { *(void **)raw = s_later; s_later = raw; return; }
        free(raw);
        while (s_later) { raw = s_later; s_later = *(void **)raw; free(raw); }
        return;
    }
    k = (int)((size_t)(s_hi - (unsigned char *)p) / RA_STRIDE) - 1;
    s_used[k >> 5] &= ~(1u << (k & 31));
    s_tiles--;
    while (s_n > 0 && !(s_used[(s_n - 1) >> 5] >> ((s_n - 1) & 31) & 1u)) s_n--;   /* нижні вільні місця — знову купі */
}

HM_TAIL int ra_holes(void) {
    int w, used = 0;
    if (!s_used) return 0;
    for (w = 0; w * 32 < s_n; w++) { unsigned b; for (b = s_used[w]; b; b &= b - 1u) used++; }
    return s_n - used;
}
HM_TAIL int ra_tile_lowest_movable(const unsigned *p) { return s_n > 0 && (const unsigned char *)p == floor_of(s_n); }

HM_TAIL void ra_stats(unsigned *tiles, unsigned *gap_kb, unsigned *gap_min_kb) {
    *tiles = (unsigned)s_tiles;
    *gap_kb = s_lo ? (unsigned)((unsigned long)(floor_of(s_n) - s_brk) / 1024ul) : 0u;
    *gap_min_kb = (unsigned)(s_gap_min / 1024ul);
}
