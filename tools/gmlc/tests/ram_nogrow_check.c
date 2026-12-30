/* ram_nogrow_check.c — ra_malloc_inside і тайл у купі не розтягують купу (--wrap=malloc: на PS2 malloc сам кличе _sbrk).
 * GCC вважає, що malloc не читає глобальних змінних, і без volatile викидав запис прапорця s_no_grow перед ним. */
#include <stdio.h>
#include <stdlib.h>

#include "ram_split.h"

void *__real_malloc(size_t n);
static volatile int g_probe, g_grew, g_calls;
void *__wrap_malloc(size_t n) {
    if (g_probe) { g_calls++; if (ra_test_sbrk(4096) != (void *)-1) g_grew++; }   /* купі нібито бракує місця */
    return __real_malloc(n);
}

int main(void) {
    unsigned long region = 4ul << 20;
    void *mem = __real_malloc(region + 64u);
    unsigned *t[80];
    int k, inside = 0, after;
    ra_test_region(mem, region);
    for (k = 0; k < 80; k++) {          /* 4 МБ — до 55 тайлів у своїй області, решта — у купі */
        g_probe = k >= 60;
        t[k] = ra_tile_alloc();
        if (g_probe && t[k]) inside++;
    }
    g_probe = 1;
    free(ra_malloc_inside(1000));
    g_probe = 0;
    after = ra_test_sbrk(4096) != (void *)-1;   /* поза цими викликами купа росте, як завжди */
    printf("nogrow calls=%d inside=%d grew=%d after=%d\n", g_calls, inside, g_grew, after);
    for (k = 0; k < 80; k++) ra_tile_free(t[k]);
    return g_calls == 21 && inside == 20 && !g_grew && after ? 0 : 1;
}
