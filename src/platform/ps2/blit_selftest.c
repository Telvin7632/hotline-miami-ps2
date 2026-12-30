/* blit_selftest.c — швидкі копії ss_draw_rect (rect_blit) проти загального шляху: піксель у піксель, і час обох.
 *
 * Джерело — поверхня й текстура CT32 з непрозорими, прозорими, напівпрозорими й змішаними рядками; ціль — нова (однорідна) і вже
 * намальована. Розміри, зсуви й обрізання — псевдовипадкові: і придатні для швидкого шляху, і ні. Останній випадок — як у грі:
 * поверхня 704×400 рівно 2× у нову 1408×800. На консолі — раз на старті (HM_DEBUG), на ПК — test_soft_blit.py. */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hm_tail.h"
#include "soft_surf.h"
#include "soft_fx.h"
#include "texstore.h"

extern int ss_blit_off;
unsigned blit_selftest(unsigned (*clock)(void), unsigned cyc[4]);

/* змінні й рядки — HM_BSS_TAIL: самоперевірка не зсуває даних збірки DEBUG, якою міряють */
static unsigned s_rng HM_BSS_TAIL = 0;
static unsigned rnd(void) { s_rng = s_rng * 1103515245u + 12345u; return s_rng >> 9; }
static unsigned word_of(int mode) {   /* 0 — непрозоре, 1 — прозоре, 2 — різне */
    unsigned c = rnd() & 0x00FFFFFFu;
    return c | ((mode == 0 ? 128u : mode == 1 ? 0u : rnd() % 3u == 0u ? rnd() % 129u : (rnd() & 1u) * 128u) << 24);
}
static int s_all[4] HM_BSS_TAIL = { 0, 0, 1 << 20, 1 << 20 };
static SSBlend s_norm HM_BSS_TAIL = { 5, 6, 0, 0 };

/* вміст поверхні: рядки по 16 текселів одного виду; частина тайлів лишається однорідною */
static void paint(SoftSurf *s, int keep) {
    int k, i;
    for (k = 0; k < s->tx * s->ty; k++) {
        SSVert a = { 0 }, b = { 0 };
        SSTile *t = &s->tiles[k];
        if (keep && rnd() % 5u == 0u) continue;
        a.x = (float)((k % s->tx) * SS_TILE); a.y = (float)((k / s->tx) * SS_TILE);
        b.x = a.x + 1.0f; b.y = a.y + 1.0f;
        a.r = a.g = a.b = a.a = 1.0f;
        ss_draw_rect(s, &a, &b, 0, &s_norm, s_all);   /* виділити буфер */
        if (!t->px) return;
        for (i = 0; i < SS_TILE * SS_TILE; i += 16) {
            int j, m = (int)(rnd() % 8u);
            m = m < 4 ? 0 : m < 6 ? 1 : 2;
            for (j = 0; j < 16; j++) t->px[i + j] = word_of(m);
        }
        t->gen++;
    }
}
static unsigned raw(const SoftSurf *s, int x, int y) {
    const SSTile *t = &s->tiles[(y >> SS_TILE_SHIFT) * s->tx + (x >> SS_TILE_SHIFT)];
    return t->px ? t->px[((y & (SS_TILE - 1)) << SS_TILE_SHIFT) | (x & (SS_TILE - 1))] : t->fill;
}
static unsigned diff(const SoftSurf *a, const SoftSurf *b) {
    unsigned bad = 0;
    int x, y;
    for (y = 0; y < a->sh; y++) for (x = 0; x < a->sw; x++) if (raw(a, x, y) != raw(b, x, y)) bad++;
    return bad;
}

/* Повертає кількість різних пікселів (~0 — немає RAM). cyc: такти загального / швидкого шляху для 2×, тоді для плиток */
unsigned blit_selftest(unsigned (*clock)(void), unsigned cyc[4]) {
    unsigned *px = (unsigned *)memalign(64, 64u * 64u * 4u);
    SoftSurf *src = ss_create(256, 256, 1.0f), *d[2];
    TexEntry te;
    SSampler sm;
    SSVert a = { 0 }, b = { 0 };
    unsigned bad = 0;
    int i, j, k;
    s_rng = 12345u;
    if (!src || !px) return ~0u;
    for (i = 0; i < 64 * 64; i += 8) { int m = (int)(rnd() % 4u); for (j = 0; j < 8; j++) px[i + j] = word_of(m > 1 ? 0 : m + 1); }
    memset(&te, 0, sizeof te);
    te.fmt = TEX_FMT_CT32; te.w = te.h = te.stride = 64; te.pixels = (unsigned char *)px;
    ss_clear(src, 0x123456u, 0.5f);
    paint(src, 1);
    a.r = a.g = a.b = a.a = b.r = b.g = b.b = b.a = 1.0f;
    for (k = 0; k < 80; k++) {
        int up = k & 1, w = 16 * (1 + (int)(rnd() % 12u)), h = 1 + (int)(rnd() % 200u), clip[4] = { 0, 0, 512, 512 };
        d[0] = ss_create(512, 512, 1.0f); d[1] = ss_create(512, 512, 1.0f);
        if (!d[0] || !d[1]) { ss_free(d[0]); ss_free(d[1]); ss_free(src); return ~0u; }
        if (k % 4 >= 2) { w = 16 * (1 + (int)(rnd() % 4u)); h = 1 + (int)(rnd() % 64u); memset(&sm, 0, sizeof sm); sm.kind = 2; sm.src = &te; sm.uscale = 1.0f; }
        else ss_sampler(src, &sm);
        a.u = (float)(k % 4 >= 2 ? 0 : 16 * (int)(rnd() % 4u)); a.v = (float)(k % 4 >= 2 ? 0 : rnd() % 56u);
        a.x = (float)((16 << up) * (int)(rnd() % 8u)) + (k % 7 == 6 ? 3.0f : 0.0f); a.y = (float)(rnd() % 200u);
        if (k % 5 == 4) a.x = a.u * (float)(1 << up);
        if (k >= 40) {   /* довільна ширина й зсув: хвости, невирівняні плитки */
            w = 1 + (int)(rnd() % 60u);
            if (k & 4) a.x = (float)(rnd() % 250u);
            if (k % 4 >= 2 && (k & 8)) { a.u = (float)(rnd() % 40u); w = 1 + (int)(rnd() % (64u - (unsigned)a.u)); }
        }
        b.x = a.x + (float)(w << up); b.y = a.y + (float)(h << up); b.u = a.u + (float)w; b.v = a.v + (float)h;
        if (k % 6 == 5) { clip[0] = 16 * (int)(rnd() % 6u); clip[1] = (int)(rnd() % 90u); clip[2] = 300; clip[3] = 217; }
        for (i = 0; i < 2; i++) {
            ss_blit_off = !i;
            ss_clear(d[i], 0x302010u, 0.25f);
            if (k % 3 == 0) { unsigned r0 = s_rng; paint(d[i], 1); if (!i) s_rng = r0; }   /* та сама послідовність в обох */
            ss_draw_rect(d[i], &a, &b, &sm, &s_norm, clip);
            ss_draw_rect(d[i], &a, &b, &sm, &s_norm, clip);
        }
        bad += diff(d[0], d[1]);
        ss_free(d[0]); ss_free(d[1]);
    }
    ss_free(src);
    /* як у грі: плитки 16×16 у поверхню 704×400, вона — рівно 2× у нову 1408×800 */
    memset(&sm, 0, sizeof sm);
    memset(cyc, 0, sizeof(unsigned) * 4u);
    for (i = 0; i < 64 * 64; i++) if (rnd() % 8u) px[i] = (px[i] & 0x00FFFFFFu) | (128u << 24);
    for (i = 0; i < 64; i++) for (j = 0; j < 48; j++) px[i * 64 + j] |= 128u << 24, px[i * 64 + j] &= 0x80FFFFFFu;   /* три плитки з чотирьох — суцільні */
    for (i = 0; i < 2; i++) {
        SoftSurf *lo = ss_create(704, 400, 1.0f), *hi = ss_create(2112, 1200, 2.0f / 3.0f);
        unsigned t0;
        if (!lo || !hi) { ss_free(lo); ss_free(hi); ss_blit_off = 0; return ~0u; }
        ss_blit_off = !i;
        ss_clear(lo, 0x050505u, 0.0f); ss_clear(hi, 0x050505u, 0.0f);
        sm.kind = 2; sm.src = &te; sm.uscale = 1.0f; sm.fetch = 0;
        t0 = clock ? clock() : 0u;
        for (k = 0; k < 44 * 25; k++) {
            if (k % 44 >= 34) continue;   /* праворуч — порожньо: прозорі тайли, як за межами будинку */
            a.x = (float)(k % 44 * 16); a.y = (float)(k / 44 * 16); a.u = (float)(k % 4 * 16); a.v = (float)(k / 7 % 4 * 16);
            b.x = a.x + 16.0f; b.y = a.y + 16.0f; b.u = a.u + 16.0f; b.v = a.v + 16.0f;
            ss_draw_rect(lo, &a, &b, &sm, &s_norm, s_all);
        }
        if (clock) cyc[2 + i] = clock() - t0;
        ss_sampler(lo, &sm);
        a.x = a.y = a.u = a.v = 0.0f; b.x = 1408.0f; b.y = 800.0f; b.u = 704.0f; b.v = 400.0f;
        t0 = clock ? clock() : 0u;
        ss_draw_rect(hi, &a, &b, &sm, &s_norm, s_all);
        if (clock) cyc[i] = clock() - t0;
        {   /* обидві великі разом не вміщуються в RAM — порівняння хешем */
            static unsigned h0 HM_BSS_TAIL = 0;
            unsigned h = ss_hash(hi, ss_hash(lo, 2166136261u));
            if (!i) h0 = h; else if (h != h0) bad++;
        }
        ss_free(lo); ss_free(hi);
    }
    ss_blit_off = 0;
    free(px);
    return bad;
}
#ifdef _EE
#include "plat_ps2.h"
static unsigned clk(void) { return plat_cycles(); }
void blit_selftest_print(void) {   /* --bench-soft */
    unsigned c[4], bad = blit_selftest(clk, c);
    static char fmt[] HM_BSS_TAIL = "[ps2] blit_selftest bad=%u up2_us=%u/%u tiles_us=%u/%u (general/fast)\n";
    printf(fmt, bad, c[0] / 295u, c[1] / 295u, c[2] / 295u, c[3] / 295u);
    printf("[ps2] fx_selftest bad=%u\n", fx_selftest());
}
#endif
