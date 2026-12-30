/* tile_defer_check.c — тайл програмної поверхні, який ще читає DMA, звільняється рівно раз. Запускає test_ram_split.py.
 * Список відкладених колись ріс через realloc, а той на PS2 міг розтягнути купу: malloc кличе brk_reclaim (plat_gs.c) — кінець
 * DMA й ущільнення, яке переносило й звільняло той самий тайл. soft_surf.c зібрано з -Drealloc=tdc_realloc: якщо в цьому місці
 * знову з'явиться realloc, гачок спрацює всередині нього, як у _sbrk, і тайл загубиться. */
#include <stdio.h>
#include <stdlib.h>
#undef realloc
void *realloc(void *p, size_t n);
#include "ram_split.h"
#include "soft_surf.h"

unsigned plat_gs_opt_off;
static int g_hook, g_fired;
void *tdc_realloc(void *p, size_t n) {
    if (g_hook) {   /* plat_gs.c: finish_dma + ss_compact */
        g_hook = 0; g_fired++;
        ss_queue_kicked();
        ss_free_deferred();
        while (ss_compact()) ;
    }
    return realloc(p, n);
}

static const int clip[4] = { 0, 0, 1 << 20, 1 << 20 };
static void put(SoftSurf *s, int tx) {   /* один піксель тайла (tile_writable) */
    SSVert a = { 0 }, b = { 0 };
    SSBlend bl = { 5, 6, 0, 0 };
    a.x = (float)(tx * SS_TILE); b.x = a.x + 1.0f; b.y = 1.0f;
    a.r = a.g = a.b = a.a = 1.0f;
    ss_draw_rect(s, &a, &b, 0, &bl, clip);
}
static unsigned gap(void) { unsigned t, g, m; ra_stats(&t, &g, &m); return g; }
static unsigned tiles(void) { unsigned t, g, m; ra_stats(&t, &g, &m); return t; }

/* 100 тайлів у черзі DMA: відкладаються всі й усі звільняються */
static int many(void) {
    unsigned g0 = gap();
    SoftSurf *s = ss_create(100 * SS_TILE, SS_TILE, 1.0f);
    int k, d;
    ss_clear(s, 0, 0.0f);
    for (k = 0; k < 100; k++) { put(s, k); ss_mark_dma(ss_tile(s, k, 0)); }
    ss_free(s);
    d = ss_deferred_count();
    ss_queue_kicked();
    ss_free_deferred();
    printf("many deferred=%d left=%d tiles=%u gap=%u/%u\n", d, ss_deferred_count(), tiles(), gap(), g0);
    return d != 100 || ss_deferred_count() || tiles() || gap() != g0;
}
/* way 0 — ss_clear, 1 — запис у тайл із черги DMA (копія). Дірок угорі дві: одну займає копія (way 1), у другу ущільнення переносить найнижчий тайл */
static int run(int way) {
    unsigned g0 = gap(), px;
    SoftSurf *top = ss_create(2 * SS_TILE, SS_TILE, 1.0f), *s = ss_create(SS_TILE, SS_TILE, 1.0f);
    int bad = 0;
    ss_clear(top, 0, 0.0f); ss_clear(s, 0, 0.0f);
    put(top, 0); put(top, 1);
    put(s, 0);                       /* найнижчий тайл */
    ss_mark_dma(ss_tile(s, 0, 0));   /* його ще читає DMA */
    ss_free(top);
    px = ss_pixel(s, 0, 0);
    g_hook = 1;
    if (way == 0) ss_clear(s, 0, 0.0f); else put(s, 0);
    ss_queue_kicked();
    ss_free_deferred();
    if (tiles() != (unsigned)way) bad++;
    if (way == 1 && ss_pixel(s, 0, 0) != px) bad++;   /* непрозорий білий поверх такого самого */
    ss_free(s);
    ss_queue_kicked();
    ss_free_deferred();
    if (tiles() != 0 || gap() != g0) bad++;
    printf("way=%d hook=%d tiles=%u gap=%u/%u bad=%d\n", way, g_fired, tiles(), gap(), g0, bad);
    return bad;
}

int main(int argc, char **argv) {
    void *mem = malloc((8ul << 20) + 64u);
    (void)argc;
    ra_test_region(mem, 8ul << 20);
    ra_test_heap_tiles(0);
    return atoi(argv[1]) == 2 ? many() : run(atoi(argv[1]));
}
