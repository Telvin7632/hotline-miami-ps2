/*
 * soft_surf.c — програмні поверхні (див. soft_surf.h). Портований C, лише float (docs/ARCHITECTURE.md, розділ 4).
 *
 * Змішування — як D3D8 у GM8 і glBlendFunc у PC-еталоні (plat_gl.c): out = src·Fs + dst·Fd,
 * той самий фактор і для альфа-каналу (окремого змішування альфи в D3D8 немає), насичення [0, 1].
 * Колір джерела = тексель × колір вершини, альфа = альфа текселя × альфа вершини;
 * туман (d3d_set_fog) замінює RGB джерела кольором туману, альфу не змінює.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "soft_surf.h"
#include "texstore.h"
#include "alloc_log.h"
#include "ram_split.h"

#define TILE_PX (SS_TILE * SS_TILE)
#define TILE_BYTES (TILE_PX * 4u)
/* Тайли — в окремій області RAM, поза купою malloc (ram_split.h): упереміш із дрібними блоками вони фрагментували
 * купу, і за кілька рівнів місця для наступних не лишалося. Вирівнювання 64 Б — рядок кешу / DMA EE. */
#define tile_raw_alloc ra_tile_alloc
#define tile_raw_free ra_tile_free

static long s_frame;
static unsigned long s_used, s_peak, s_drawn, s_fast;
/* Пакети черги: s_batch — номер відкритого (ще не виконаного) пакета; s_waited — до якого пакета (не включно)
 * DMA вже дочекались. Штамп у Step наступного кадру (addToSurface) пише в тайли, відправлені попереднім кадром:
 * раніше кожен такий тайл копіювався (malloc + memcpy 64 КБ) — 2–4 тайли на штамп, мілісекунди на EE. */
static unsigned s_batch = 1, s_waited = 1;
/* буфери, які ще може читати DMA (batch >= s_waited; звільняються після завершення DMA відповідного пакета) */
typedef struct { unsigned *px; unsigned batch; } DeferredTile;
/* Сталий, а не realloc: той міг розтягнути купу (_sbrk → brk_reclaim, plat_gs.c), а ущільнення — перенести й звільнити саме той
 * тайл, що звільняється, — і список звільняв його вдруге. Прапорцем це не лікується: для GCC realloc не читає й не змінює
 * статичних змінних, тож записи перед ним зникають. На PS2 більше ніж 512 тайлів по 64 КБ у 32 МБ не буває. */
#ifdef _EE
#define DEFER_MAX 512
#else
#define DEFER_MAX 8192
#endif
static DeferredTile s_deferred[DEFER_MAX] HM_BSS_TAIL = { { 0, 0 } };
static int s_ndeferred;

static unsigned long s_fail;   /* невдалих виділень тайлів (нестача RAM — тайл не малюється) */
int (*ss_oom_hook)(void);     /* платформа звільняє пам'ять (втрата неактивної поверхні); 1 — є що повторити */
/* rect_blit тримає вказівник лише на той тайл цілі, який саме виділяє, і на джерело s_pack_keep — решту тайлів навіть цього кадру тоді
 * можна стиснути (0): складання підлоги пише всю кімнату за один кадр. Інші шляхи тримають рядки кількох тайлів — лише не вжиті (1) */
static long s_pack_idle HM_BSS_TAIL = 1;
static const SoftSurf *s_pack_keep HM_BSS_TAIL = 0;
static unsigned *tile_alloc(void) {
    unsigned *p = tile_raw_alloc();
    while (!p && (ss_pack_cold(s_pack_idle) || (ss_oom_hook && ss_oom_hook()))) p = tile_raw_alloc();
    if (!p) {
        gm_alloc_fail("soft surface tile", (unsigned long)TILE_BYTES);
        if (!s_fail++) printf("[gs] soft surface tile: out of memory (used %lu KB)\n", s_used / 1024ul);
        return 0;
    }
    s_used += TILE_BYTES;
    if (s_used > s_peak) s_peak = s_used;
    return p;
}
static void pack_drop(SSTile *t);
static int page_compact(void);
static void tile_release(unsigned *p, unsigned dma_batch) {
    if (!p) return;
    if (dma_batch >= s_waited) {
        if (s_ndeferred == DEFER_MAX) {   /* краще артефакт, ніж витік */
            gm_alloc_fail("soft surface deferred list", (unsigned long)sizeof s_deferred);
            tile_raw_free(p); s_used -= TILE_BYTES; return;
        }
        s_deferred[s_ndeferred].px = p;
        s_deferred[s_ndeferred].batch = dma_batch;
        s_ndeferred++;
        return;
    }
    tile_raw_free(p);
    s_used -= TILE_BYTES;
}

void (*ss_dma_wait_hook)(void);
int (*ss_dma_busy_hook)(void);
unsigned (*ss_clock)(void);       /* такти (лише для статистики очікування) */
static unsigned long s_wait_cyc, s_wait_n;
unsigned long ss_dma_wait_cycles(void) { return s_wait_cyc; }
unsigned long ss_dma_wait_count(void) { return s_wait_n; }   /* не викликається; лишено заради розкладу, як tex_evict_count (texstore.c) */
void ss_queue_kicked(void) { s_batch++; }
void ss_mark_dma(SSTile *t) { t->dma_frame = s_frame; t->dma_batch = s_batch; }
/* Звільнити відкладені буфери вже виконаних пакетів — виклик лише після завершення DMA (dmaKit_wait_fast).
 * Тайли з ще не відправленої черги (batch >= s_batch, напр. малювання зі Step) лишаються до її виконання. */
int ss_deferred_count(void) { return s_ndeferred; }
void ss_free_deferred(void) {
    int k, out = 0;
    s_waited = s_batch;
    for (k = 0; k < s_ndeferred; k++) {
        if (s_deferred[k].batch < s_waited) { tile_raw_free(s_deferred[k].px); s_used -= TILE_BYTES; }
        else s_deferred[out++] = s_deferred[k];
    }
    s_ndeferred = out;
}
void ss_frame(long frame) {
    ss_free_deferred();
    s_frame = frame;
}
/* Те саме, коли пакет batch (і пізніші) DMA ще читає: його тайли лишаються зайнятими (plat_gs.c: early_kick) */
HM_TAIL void ss_frame_busy(long frame, unsigned batch) {
    unsigned b = s_batch;
    s_batch = batch;
    ss_frame(frame);
    s_batch = b;
}
HM_TAIL unsigned ss_batch(void) { return s_batch; }

static SoftSurf *s_all HM_BSS_TAIL = 0;
SoftSurf *ss_create(int lw, int lh, float scale) {
    SoftSurf *s;
    int k;
    if (lw <= 0 || lh <= 0 || scale <= 0.0f) return 0;
    s = (SoftSurf *)calloc(1, sizeof(SoftSurf));
    if (!s) { gm_alloc_fail("soft surface", (unsigned long)sizeof(SoftSurf)); return 0; }
    s->lw = lw; s->lh = lh; s->scale = scale;
    s->sw = (int)ceilf((float)lw * scale);
    s->sh = (int)ceilf((float)lh * scale);
    s->tx = (s->sw + SS_TILE - 1) >> SS_TILE_SHIFT;
    s->ty = (s->sh + SS_TILE - 1) >> SS_TILE_SHIFT;
    s->tiles = (SSTile *)calloc((size_t)(s->tx * s->ty), sizeof(SSTile));
    if (!s->tiles) { gm_alloc_fail("soft surface tile table", (unsigned long)(s->tx * s->ty) * sizeof(SSTile)); free(s); return 0; }
    for (k = 0; k < s->tx * s->ty; k++) s->tiles[k].dma_frame = -1000;
    s->next = s_all; s_all = s;
    return s;
}

void ss_free(SoftSurf *s) {
    int k;
    SoftSurf **pp;
    if (!s) return;
    for (pp = &s_all; *pp; pp = &(*pp)->next) if (*pp == s) { *pp = s->next; break; }
    for (k = 0; k < s->tx * s->ty; k++) { if (s->tiles[k].packed) pack_drop(&s->tiles[k]); tile_release(s->tiles[k].px, s->tiles[k].dma_batch); }
    free(s->tiles);
    free(s);
}

HM_TAIL int ss_compact(void) {
    SoftSurf *s;
    int k;
    if (!ra_holes()) return 0;
    for (s = s_all; s; s = s->next)
        for (k = 0; k < s->tx * s->ty; k++) {
            SSTile *t = &s->tiles[k];
            unsigned *p;
            if (!t->px || !ra_tile_lowest_movable(t->px)) continue;
            if (t->dma_batch >= s_waited) return 0;   /* ще в черзі DMA — наступного кадру */
            p = tile_raw_alloc();                     /* є вільне вище — розподільник бере найвище */
            if (!p) return 0;
            memcpy(p, t->px, TILE_BYTES);
            tile_raw_free(t->px);
            t->px = p;
            t->sync_ok = 0;                           /* нова адреса ще не скинута з D-кешу для DMA */
            return 1;
        }
    return page_compact();   /* 0: найнижчий — відкладений (DMA) або кеш знімка: звільниться сам */
}

void ss_clear(SoftSurf *s, unsigned color, float alpha) {
    int k;
    unsigned a = alpha <= 0.0f ? 0u : alpha >= 1.0f ? 255u : (unsigned)(alpha * 255.0f + 0.5f);
    unsigned fill = (color & 0x00FFFFFFu) | (tex_alpha_to_gs(a) << 24);
    for (k = 0; k < s->tx * s->ty; k++) {
        SSTile *t = &s->tiles[k];
        if (t->packed) pack_drop(t);
        tile_release(t->px, t->dma_batch);
        t->px = 0;
        t->dma_batch = 0;
        t->fill = fill;
        t->gen++;
    }
}

SSTile *ss_tile(SoftSurf *s, int tx, int ty) {
    if (tx < 0 || ty < 0 || tx >= s->tx || ty >= s->ty) return 0;
    return &s->tiles[ty * s->tx + tx];
}

/* Тайл для запису: виділення з однорідного кольору або копія, якщо буфер уже в черзі DMA кадру. */
static unsigned *tile_writable(SSTile *t) {
    if (t->packed && !ss_tile_unpack(t)) return 0;
    if (!t->px) {
        unsigned *p = tile_alloc();
        int k;
        if (!p) return 0;
        for (k = 0; k < TILE_PX; k++) p[k] = t->fill;
        t->px = p;
    } else if (t->dma_batch >= s_waited && t->dma_batch < s_batch && ss_dma_wait_hook &&
               !(s_waited < s_batch && ss_dma_busy_hook && ss_dma_busy_hook())) {
        /* пакет із цим тайлом уже виконано: дочекатися кінця DMA (раз на пакет) і писати на місці.
         * R1.9.1: якщо DMA ще йде (з конвеєром EE / GS Step кадру N+1 іде, поки GS малює N — бій у метро: очікування
         * 3–12 мс на штамп), — нижче копія тайла замість очікування: GS дочитає старий буфер (звільняється в ss_frame,
         * після кінця DMA кадру), вміст той самий — кадр той самий. */
        if (s_waited < s_batch) {
            unsigned c0 = ss_clock ? ss_clock() : 0u;
            ss_dma_wait_hook();
            s_waited = s_batch;
            if (ss_clock) s_wait_cyc += ss_clock() - c0;
            s_wait_n++;
        }
        t->dma_batch = 0;
    } else if (t->dma_batch >= s_waited) {
        unsigned *p = tile_alloc();
        if (!p) return 0;
        memcpy(p, t->px, TILE_BYTES);
        tile_release(t->px, t->dma_batch);
        t->px = p;
        t->dma_batch = 0;
    }
    t->dma_frame = s_frame;
    t->gen++;
    return t->px;
}

HM_TAIL unsigned *ss_tile_writable(SSTile *t) { return tile_writable(t); }
static unsigned to_true(unsigned c) { return (c & 0x00FFFFFFu) | (tex_alpha_from_gs(c >> 24) << 24); }

unsigned ss_pixel(const SoftSurf *s, int x, int y) {
    const SSTile *t;
    if (x < 0) x = 0; else if (x >= s->sw) x = s->sw - 1;
    if (y < 0) y = 0; else if (y >= s->sh) y = s->sh - 1;
    t = &s->tiles[(y >> SS_TILE_SHIFT) * s->tx + (x >> SS_TILE_SHIFT)];
    if (!t->px) return to_true(t->fill);
    return to_true(t->px[((y & (SS_TILE - 1)) << SS_TILE_SHIFT) | (x & (SS_TILE - 1))]);
}

static unsigned fetch_surf(const SSampler *sm, int x, int y) { return ss_pixel((const SoftSurf *)sm->src, x, y); }
void ss_sampler(const SoftSurf *s, SSampler *out) {
    int k;
    for (k = 0; k < s->tx * s->ty; k++) {   /* джерело малювання: усі тайли — розпаковані й не холодні до кінця кадру */
        if (s->tiles[k].packed) ss_tile_unpack(&s->tiles[k]);
        s->tiles[k].dma_frame = s_frame;
    }
    out->fetch = fetch_surf;
    out->src = s;
    out->uscale = s->scale;
    out->kind = 1;
}

/* ---- змішування ---- */
static float factor(int f, float sc, float sa, float dc, float da, int alpha_ch) {
    switch (f) {
    case 1: return 0.0f;
    case 2: return 1.0f;
    case 3: return sc;
    case 4: return 1.0f - sc;
    case 5: return sa;
    case 6: return 1.0f - sa;
    case 7: return da;
    case 8: return 1.0f - da;
    case 9: return dc;
    case 10: return 1.0f - dc;
    case 11: return alpha_ch ? 1.0f : (sa < 1.0f - da ? sa : 1.0f - da);
    default: return 1.0f;
    }
}
/* Канал 0..1 → 0..255 з насиченням. Аргумент — суми добутків множників ≤ 1 (не більше 2), тож x·255 + 0.5 вміщується
 * в int: для x ≤ 0 (int) дає ≤ 0 → 0, для x ≥ 1 — ≥ 255 → 255, між ними — те саме, що й (unsigned). Значення ті самі,
 * що й у варіанті з порівняннями float (три порівняння з розгалуженням на канал — 15 % часу штампа). */
static unsigned to8(float x) { int i = (int)(x * 255.0f + 0.5f); return i <= 0 ? 0u : i >= 255 ? 255u : (unsigned)i; }

static void blend_px(unsigned *dst, float r, float g, float b, float a, const SSBlend *bl) {
    unsigned d = *dst;
    const float k = 1.0f / 255.0f;
    float dr = (float)(d & 255u) * k, dg = (float)((d >> 8) & 255u) * k, db = (float)((d >> 16) & 255u) * k;
    float da = (float)tex_alpha_from_gs(d >> 24) * k;
    float orr, og, ob, oa;
    if (bl->src == 5 && bl->dst == 6) {
        float ia = 1.0f - a;
        orr = r * a + dr * ia; og = g * a + dg * ia; ob = b * a + db * ia; oa = a * a + da * ia;
    } else {
        orr = r * factor(bl->src, r, a, dr, da, 0) + dr * factor(bl->dst, r, a, dr, da, 0);
        og = g * factor(bl->src, g, a, dg, da, 0) + dg * factor(bl->dst, g, a, dg, da, 0);
        ob = b * factor(bl->src, b, a, db, da, 0) + db * factor(bl->dst, b, a, db, da, 0);
        oa = a * factor(bl->src, a, a, da, da, 1) + da * factor(bl->dst, a, a, da, da, 1);
    }
    *dst = to8(orr) | (to8(og) << 8) | (to8(ob) << 16) | (tex_alpha_to_gs(to8(oa)) << 24);
}

/* Координата текселя: floorf(f), але кожна вибірка далі обмежує від'ємну координату до 0 (tex_texel, ss_pixel,
 * T8-вибірка в tri) — а для f ∈ (−1, 0) floor = −1 і відкидання дробу = 0 після обмеження однакові (0), для f ≥ 0
 * вони рівні, для f ≤ −1 обидва < 0. Тож (int) (cvt.w.s на EE) без порівняння: порівняння float з розгалуженням —
 * ~20 % часу штампа в бенчмарку (--bench-soft). */
static inline int itex(float f) { return (int)f; }

/* Колір фрагмента: тексель × вершина, туман. */
static void shade(const SSampler *tex, float u, float v, float vr, float vg, float vb, float va, const SSBlend *bl,
                  float *r, float *g, float *b, float *a) {
    const float k = 1.0f / 255.0f;
    if (tex) {
        unsigned t = tex->fetch(tex, (int)floorf(u * tex->uscale), (int)floorf(v * tex->uscale));
        *r = (float)(t & 255u) * k * vr;
        *g = (float)((t >> 8) & 255u) * k * vg;
        *b = (float)((t >> 16) & 255u) * k * vb;
        *a = (float)(t >> 24) * k * va;
    } else {
        *r = vr; *g = vg; *b = vb; *a = va;
    }
    if (bl->fog) {
        *r = (float)(bl->fog_color & 255u) * k;
        *g = (float)((bl->fog_color >> 8) & 255u) * k;
        *b = (float)((bl->fog_color >> 16) & 255u) * k;
    }
}

static void plot(SoftSurf *s, int x, int y, float r, float g, float b, float a, const SSBlend *bl) {
    SSTile *t = &s->tiles[(y >> SS_TILE_SHIFT) * s->tx + (x >> SS_TILE_SHIFT)];
    unsigned *p = tile_writable(t);
    if (!p) return;
    blend_px(&p[((y & (SS_TILE - 1)) << SS_TILE_SHIFT) | (x & (SS_TILE - 1))], r, g, b, a, bl);
    s_drawn++;
}

/* Функція ребра в канонічному порядку вершин: спільне ребро двох трикутників дає точно ±те саме
 * значення, тож правило «верх-ліво» не малює піксель двічі й не лишає дірок. */
typedef struct { float ax, ay, dx, dy; float sign; int tl; } Edge;
static void edge_setup(Edge *e, const SSVert *a, const SSVert *b) {
    int swap = (b->y < a->y) || (b->y == a->y && b->x < a->x);
    const SSVert *p = swap ? b : a, *q = swap ? a : b;
    float dy = b->y - a->y, dx = b->x - a->x;
    e->ax = p->x; e->ay = p->y; e->dx = q->x - p->x; e->dy = q->y - p->y;
    e->sign = swap ? -1.0f : 1.0f;
    /* для орієнтації з площею > 0 (y донизу): ліве ребро йде вгору, верхнє — горизонтальне вправо */
    e->tl = (dy < 0.0f) || (dy == 0.0f && dx > 0.0f);
}
static float edge_eval(const Edge *e, float px, float py) {
    return e->sign * (e->dx * (py - e->ay) - e->dy * (px - e->ax));
}
static int edge_in(const Edge *e, float w) { return w > 0.0f || (w == 0.0f && e->tl); }
/* edge_in без порівнянь float (для скінченного w, а входи скінченні): біти w як unsigned — додатні 1..0x7fffffff,
 * +0 = 0, −0 = 0x80000000, від'ємні > 0x80000000. «w > 0» ⟺ bits − 1 ≤ 0x7ffffffe; «w ≥ 0 з ±0» (ребро tl) ⟺
 * bits ≤ 0x80000000. Тоді edge_in ⟺ bits − eb ≤ el (беззнаково); рішення ті самі для всіх w, включно з ±0. */
typedef union { float f; unsigned u; } FBits;
static void edge_bits(const Edge *e, unsigned *eb, unsigned *el) { *eb = e->tl ? 0u : 1u; *el = e->tl ? 0x80000000u : 0x7ffffffeu; }
/* Звуження рядка [*xa, *xb] за ребром: w(px) = A + B·px (див. edge_eval) лінійна по x, межа px* = −A/B.
 * Запас 2 пікселі (похибка обчислення межі значно менша) — попіксельна перевірка edge_in лишається, тож набір
 * пікселів той самий; відкидаються лише гарантовано зовнішні. 0 — рядок порожній. */
static int edge_span(const Edge *e, float py, int *xa, int *xb) {
    float B = -e->sign * e->dy, A = e->sign * (e->dx * (py - e->ay) + e->dy * e->ax);
    if (B > 0.0f) {          /* усередині при px ≥ px* */
        float t = -A / B - 0.5f;
        int lo = (t < -1.0e9f) ? -1000000000 : (t > 1.0e9f ? 1000000000 : (int)t - 1) - 2;   /* (int)t − 1 ≤ floor(t) */
        if (lo > *xa) *xa = lo;
    } else if (B < 0.0f) {   /* усередині при px ≤ px* */
        float t = -A / B - 0.5f;
        int hi = (t < -1.0e9f) ? -1000000000 : (t > 1.0e9f ? 1000000000 : (int)t) + 2;       /* (int)t ≥ floor(t) */
        if (hi < *xb) *xb = hi;
    } else if (A < 0.0f) {
        return 0;            /* ребро горизонтальне, рядок зовні: w = A < 0 для всіх x */
    }
    return *xa <= *xb;
}

/* Обмеження рядка за непрозорою областю текстури (лише bm_normal: тексель з альфою 0 — тотожність, і такий
 * фрагмент і так пропускається). t(px) = a + b·px — координата текселя (u·uscale або v·uscale) уздовж рядка;
 * потрібне floor(t) ∈ [lo, hi−1]; lo_inf / hi_inf — межа на краю текстури (там координата обмежується clamp, тож
 * поза краєм може вибиратися непрозорий тексель — без обмеження). Допуск tol і запас 2 пікселі покривають
 * похибку коефіцієнтів; попіксельна вибірка лишається, тож намальоване те саме. 0 — рядок порожній. */
static int tex_span(float a, float b, float lo, float hi, int lo_inf, int hi_inf, int *xa, int *xb) {
    float tol = 0.01f + 1.0e-4f * (fabsf(a) + fabsf(lo) + fabsf(hi));
    if (lo_inf && hi_inf) return *xa <= *xb;
    if (fabsf(b) < 1.0e-6f) {
        if ((!lo_inf && a + tol < lo) || (!hi_inf && a - tol >= hi)) return 0;
        return *xa <= *xb;
    }
    {
        /* px, де t = межа; для b > 0 нижня межа t дає нижню межу px */
        float plo = lo_inf ? (b > 0 ? -1.0e9f : 1.0e9f) : (lo - tol - a) / b;
        float phi = hi_inf ? (b > 0 ? 1.0e9f : -1.0e9f) : (hi + tol - a) / b;
        float pmin = plo < phi ? plo : phi, pmax = plo < phi ? phi : plo;
        int l = pmin < -1.0e8f ? -100000000 : (int)(pmin - 0.5f) - 3;   /* межі консервативні: (int) замість floorf */
        int r = pmax > 1.0e8f ? 100000000 : (int)(pmax - 0.5f) + 2;
        if (l > *xa) *xa = l;
        if (r < *xb) *xb = r;
    }
    return *xa <= *xb;
}
/* Кеш запису CLUT для трикутника зі сталим кольором вершин і T8-текстурою: колір і альфа фрагмента (shade) —
 * функція лише індексу CLUT, тож рахуються раз на індекс тими самими виразами, що й у загальному циклі.
 * Штампи крові мають 3–19 різних індексів на 1–4 тис. пікселів.
 * ENT_INT — цілочисельний шлях (білий колір вершин, альфа 1, bm_normal, без туману): ті самі формули, що в
 * ss_draw_rect (fast_int). */
enum { ENT_SKIP = 1, ENT_CONST = 2, ENT_BLEND = 3, ENT_INT = 4 };
/* Таблиця змішування для сталого джерела (r, g, b, a): якщо множники режиму не читають альфу цілі (7, 8, 11),
 * канал результату blend_px — функція лише того самого каналу цілі, альфа — лише альфи цілі. Тоді 256 викликів
 * blend_px із ціллю d·0x01010101 дають результат для будь-якої цілі — точно за побудовою (та сама функція). */
typedef struct { unsigned key[6], tri; unsigned char r[256], g[256], b[256], a[256]; } BlendLut;
#define NLUT 4
#define LUT_MIN 128   /* використань запису до побудови таблиці (256 викликів blend_px) */
static BlendLut s_lut[NLUT];
static unsigned s_lut_next;
typedef struct { unsigned gen; int kind; unsigned px, uses; float r, g, b, a; BlendLut *lut; } ClutEnt;
static ClutEnt s_ent[256];
/* буфер рядка для двох проходів (покриття → запис); x — координата сховища (< 65536: s->sw з int, поверхні
 * у грі ≤ 4096 пікселів у ширину) */
#define ROWBUF 512
static unsigned short s_rx[ROWBUF];
static unsigned char s_ri[ROWBUF];
static unsigned s_ent_gen;
static int lut_ok(const SSBlend *bl) {
    return bl->src != 7 && bl->src != 8 && bl->src != 11 && bl->dst != 7 && bl->dst != 8 && bl->dst != 11;
}
/* Таблиця для запису e (NULL — усі слоти зайняті цим трикутником: далі blend_px) */
static BlendLut *lut_get(const ClutEnt *e, const SSBlend *bl) {
    FBits f[4];
    unsigned key[6], k, d;
    BlendLut *L;
    f[0].f = e->r; f[1].f = e->g; f[2].f = e->b; f[3].f = e->a;
    key[0] = f[0].u; key[1] = f[1].u; key[2] = f[2].u; key[3] = f[3].u; key[4] = (unsigned)bl->src; key[5] = (unsigned)bl->dst;
    for (k = 0; k < NLUT; k++)
        if (s_lut[k].tri && !memcmp(s_lut[k].key, key, sizeof key)) { s_lut[k].tri = s_ent_gen; return &s_lut[k]; }
    for (k = 0; k < NLUT; k++) {   /* слот, не взятий цим трикутником (на нього можуть посилатися записи s_ent) */
        L = &s_lut[(s_lut_next + k) % NLUT];
        if (L->tri != s_ent_gen) break;
    }
    if (k == NLUT) return 0;
    s_lut_next = (s_lut_next + k + 1) % NLUT;
    for (d = 0; d < 256; d++) {
        unsigned px = d * 0x01010101u;
        blend_px(&px, e->r, e->g, e->b, e->a, bl);
        L->r[d] = (unsigned char)px; L->g[d] = (unsigned char)(px >> 8);
        L->b[d] = (unsigned char)(px >> 16); L->a[d] = (unsigned char)(px >> 24);
    }
    memcpy(L->key, key, sizeof key);
    L->tri = s_ent_gen;
    return L;
}
static void ent_fill(ClutEnt *e, unsigned t, float vr, float vg, float vb, float va, const SSBlend *bl, int normal, int fast_int) {
    const float k = 1.0f / 255.0f;
    float a, r, g, b;
    e->gen = s_ent_gen; e->uses = 0; e->lut = 0;
    if (fast_int) {   /* = цілочисельна гілка tri / ss_draw_rect */
        unsigned ca = t >> 24;
        e->px = t;
        e->kind = ca == 0u ? ENT_SKIP : ca == 255u ? ENT_CONST : ENT_INT;
        if (ca == 255u) e->px = (t & 0x00FFFFFFu) | (128u << 24);
        return;
    }
    a = (float)(t >> 24) * k * va;
    /* bm_normal з альфою джерела 0 — тотожність (див. загальний цикл у tri і ss_draw_rect) */
    if (normal && a <= 0.0f) { e->kind = ENT_SKIP; return; }
    r = (float)(t & 255u) * k * vr;
    g = (float)((t >> 8) & 255u) * k * vg;
    b = (float)((t >> 16) & 255u) * k * vb;
    if (bl->fog) {
        r = (float)(bl->fog_color & 255u) * k;
        g = (float)((bl->fog_color >> 8) & 255u) * k;
        b = (float)((bl->fog_color >> 16) & 255u) * k;
    }
    if (normal && 1.0f - a == 0.0f) {
        /* bm_normal з 1 − a = 0: у blend_px ціль входить лише як dr·0, da·0 (= 0), тож результат від неї не
         * залежить — це той самий blend_px, обчислений один раз (непрозорі тексели крові з кольором вершини) */
        unsigned d = 0;
        blend_px(&d, r, g, b, a, bl);
        e->kind = ENT_CONST; e->px = d;
        return;
    }
    e->kind = ENT_BLEND; e->r = r; e->g = g; e->b = b; e->a = a;
}

typedef struct {
    int on;
    float u0, ux, uy, v0, vx, vy, cx, cy;   /* t(px, py) ≈ t0 + tx·(px − cx) + ty·(py − cy), у текселях */
    float ulo, uhi, vlo, vhi;
    int ulo_inf, uhi_inf, vlo_inf, vhi_inf;
} OpaqueClip;

static void tri(SoftSurf *s, const SSVert *v0, const SSVert *v1, const SSVert *v2, const SSampler *tex,
                const SSBlend *bl, const int clip[4]) {
    float area = (v1->x - v0->x) * (v2->y - v0->y) - (v1->y - v0->y) * (v2->x - v0->x);
    float minx, maxx, miny, maxy, inv;
    int x0, x1, y0, y1, x, y, normal, cconst, fast_int;
    const TexEntry *te;
    OpaqueClip oc;
    Edge e0, e1, e2;
    if (area == 0.0f) return;
    if (area < 0.0f) { const SSVert *t = v1; v1 = v2; v2 = t; area = -area; }
    edge_setup(&e0, v1, v2);
    edge_setup(&e1, v2, v0);
    edge_setup(&e2, v0, v1);
    minx = fminf(v0->x, fminf(v1->x, v2->x)); maxx = fmaxf(v0->x, fmaxf(v1->x, v2->x));
    miny = fminf(v0->y, fminf(v1->y, v2->y)); maxy = fmaxf(v0->y, fmaxf(v1->y, v2->y));
    x0 = (int)floorf(minx - 0.5f); x1 = (int)ceilf(maxx - 0.5f);
    y0 = (int)floorf(miny - 0.5f); y1 = (int)ceilf(maxy - 0.5f);
    if (x0 < clip[0]) x0 = clip[0];
    if (y0 < clip[1]) y0 = clip[1];
    if (x1 > clip[2] - 1) x1 = clip[2] - 1;
    if (y1 > clip[3] - 1) y1 = clip[3] - 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > s->sw - 1) x1 = s->sw - 1;
    if (y1 > s->sh - 1) y1 = s->sh - 1;
    inv = 1.0f / area;
    normal = bl->src == 5 && bl->dst == 6;
    /* T8-текстура (kind 2) — вибірка прямо тут, як tex_texel (ті самі обмеження координат) */
    te = (tex && tex->kind == 2 && ((const TexEntry *)tex->src)->fmt == TEX_FMT_T8) ? (const TexEntry *)tex->src : 0;
    memset(&oc, 0, sizeof oc);   /* oc.on = 0; решта полів читається лише при oc.on */
    if (te && normal) {
        int ou0, ou1, ov0, ov1, r = tex_opaque_bbox((TexEntry *)te, &ou0, &ou1, &ov0, &ov1);
        if (r == 0) return;   /* уся текстура прозора: bm_normal нічого не змінює */
        if (r == 1) {
            /* t у трьох точках біля центру трикутника — ті самі формули, що й у циклі */
            float cx = (v0->x + v1->x + v2->x) * (1.0f / 3.0f), cy = (v0->y + v1->y + v2->y) * (1.0f / 3.0f);
            float pts[3][2] = { { cx, cy }, { cx + 1.0f, cy }, { cx, cy + 1.0f } }, tu[3], tvv[3];
            int q;
            for (q = 0; q < 3; q++) {
                float l1 = edge_eval(&e1, pts[q][0], pts[q][1]) * inv, l2 = edge_eval(&e2, pts[q][0], pts[q][1]) * inv;
                tu[q] = (v0->u + l1 * (v1->u - v0->u) + l2 * (v2->u - v0->u)) * tex->uscale;
                tvv[q] = (v0->v + l1 * (v1->v - v0->v) + l2 * (v2->v - v0->v)) * tex->uscale;
            }
            oc.on = 1; oc.cx = cx; oc.cy = cy;
            oc.u0 = tu[0]; oc.ux = tu[1] - tu[0]; oc.uy = tu[2] - tu[0];
            oc.v0 = tvv[0]; oc.vx = tvv[1] - tvv[0]; oc.vy = tvv[2] - tvv[0];
            oc.ulo = (float)ou0; oc.uhi = (float)(ou1 + 1); oc.vlo = (float)ov0; oc.vhi = (float)(ov1 + 1);
            oc.ulo_inf = ou0 == 0; oc.uhi_inf = ou1 == te->w - 1; oc.vlo_inf = ov0 == 0; oc.vhi_inf = ov1 == te->h - 1;
        }
    }
    /* цілочисельний шлях — та сама умова й та сама арифметика, що в ss_draw_rect (fast_int): білий колір вершин
     * (≥ 254.5/255, див. там), альфа 1, без туману, bm_normal. Колір і альфа фрагмента тоді — колір і альфа текселя.
     * Покажчик на тайл береться раз на відрізок рядка в межах тайла (tile_writable лише для записаних пікселів). */
    fast_int = tex && !bl->fog && normal && v0->a >= 1.0f && v1->a >= 1.0f && v2->a >= 1.0f &&
        v0->r >= 254.5f / 255.0f && v0->g >= 254.5f / 255.0f && v0->b >= 254.5f / 255.0f &&
        v1->r >= 254.5f / 255.0f && v1->g >= 254.5f / 255.0f && v1->b >= 254.5f / 255.0f &&
        v2->r >= 254.5f / 255.0f && v2->g >= 254.5f / 255.0f && v2->b >= 254.5f / 255.0f;
    /* сталий колір вершин (кути спрайта — один колір): LERP дає рівно v0 (множення на 0 і додавання 0 точні) */
    cconst = v0->r == v1->r && v0->r == v2->r && v0->g == v1->g && v0->g == v2->g &&
             v0->b == v1->b && v0->b == v2->b && v0->a == v1->a && v0->a == v2->a;
    /* T8 зі сталим кольором (і цілочисельний випадок теж) — двопрохідний цикл нижче з кешем запису CLUT */
    if (fast_int && !(te && cconst && tex->uscale == 1.0f)) {
        for (y = y0; y <= y1; y++) {
            float py = (float)y + 0.5f;
            int cur = -1;
            unsigned *row = 0;
            SSTile *trow = &s->tiles[(y >> SS_TILE_SHIFT) * s->tx];
            int xa = x0, xb = x1;
            if (!edge_span(&e0, py, &xa, &xb) || !edge_span(&e1, py, &xa, &xb) || !edge_span(&e2, py, &xa, &xb)) continue;
            if (oc.on && (!tex_span(oc.u0 + oc.uy * (py - oc.cy) - oc.ux * oc.cx, oc.ux, oc.ulo, oc.uhi, oc.ulo_inf, oc.uhi_inf, &xa, &xb) ||
                          !tex_span(oc.v0 + oc.vy * (py - oc.cy) - oc.vx * oc.cx, oc.vx, oc.vlo, oc.vhi, oc.vlo_inf, oc.vhi_inf, &xa, &xb))) continue;
            for (x = xa; x <= xb; x++) {
                float px = (float)x + 0.5f;
                float w0 = edge_eval(&e0, px, py), w1, w2, l1, l2;
                unsigned c, ca, *d;
                if (!edge_in(&e0, w0)) continue;
                w1 = edge_eval(&e1, px, py);
                if (!edge_in(&e1, w1)) continue;
                w2 = edge_eval(&e2, px, py);
                if (!edge_in(&e2, w2)) continue;
                l1 = w1 * inv; l2 = w2 * inv;
#define LERP(f) (v0->f + l1 * (v1->f - v0->f) + l2 * (v2->f - v0->f))
                {
                    int tu = itex(LERP(u) * tex->uscale), tv = itex(LERP(v) * tex->uscale);
                    if (te) {   /* = tex_texel для T8 */
                        if (tu < 0) tu = 0; else if (tu >= te->w) tu = te->w - 1;
                        if (tv < 0) tv = 0; else if (tv >= te->h) tv = te->h - 1;
                        c = te->clut[te->pixels[(unsigned)tv * te->stride + (unsigned)tu]];
                    } else {
                        c = tex->fetch(tex, tu, tv);
                    }
                }
#undef LERP
                ca = c >> 24;
                if (ca == 0u) continue;   /* тотожність (див. ss_draw_rect) */
                if ((x >> SS_TILE_SHIFT) != cur) {
                    cur = x >> SS_TILE_SHIFT;
                    row = tile_writable(&trow[cur]);
                    if (row) row += (y & (SS_TILE - 1)) << SS_TILE_SHIFT;
                }
                if (!row) continue;
                d = &row[x & (SS_TILE - 1)];
                s_drawn++;
                if (ca == 255u) { *d = (c & 0x00FFFFFFu) | (128u << 24); continue; }
                {
                    unsigned o = *d, ia = 255u - ca, da = tex_alpha_from_gs(o >> 24);
                    unsigned rr = tex_div255((c & 255u) * ca + (o & 255u) * ia + 127u);
                    unsigned gg = tex_div255(((c >> 8) & 255u) * ca + ((o >> 8) & 255u) * ia + 127u);
                    unsigned bb2 = tex_div255(((c >> 16) & 255u) * ca + ((o >> 16) & 255u) * ia + 127u);
                    unsigned aa = tex_div255(ca * ca + da * ia + 127u);
                    *d = rr | (gg << 8) | (bb2 << 16) | (tex_alpha_to_gs(aa) << 24);
                }
            }
        }
        return;
    }
    if (te && cconst && tex->uscale == 1.0f) {
        /* = загальний цикл нижче (те саме покриття, ті самі u/v і вибірка), shade і частина blend_px — з кешу */
        const float vr = v0->r, vg = v0->g, vb = v0->b, va = v0->a;
        const int use_lut = lut_ok(bl);
        if (++s_ent_gen == 0) {
            memset(s_ent, 0, sizeof s_ent);
            for (x = 0; x < NLUT; x++) s_lut[x].tri = 0;
            s_ent_gen = 1;
        }
        /* сталі трикутника: ті самі вирази, що в edge_eval / LERP, винесені з циклу (значення ті самі) */
        const float sg0 = e0.sign, dy0 = e0.dy, ax0 = e0.ax, sg1 = e1.sign, dy1 = e1.dy, ax1 = e1.ax;
        const float sg2 = e2.sign, dy2 = e2.dy, ax2 = e2.ax;
        /* знак ребра (±1) — у множнику: (±T)·inv = T·(±inv) точно; uscale = 1 (умова вище) — множення на 1 тотожне */
        const float inv1 = sg1 * inv, inv2 = sg2 * inv;
        const float bu = v0->u, du1 = v1->u - v0->u, du2 = v2->u - v0->u, bv = v0->v, dv1 = v1->v - v0->v, dv2 = v2->v - v0->v;
        const int tw = te->w, th = te->h;
        const unsigned stride = te->stride;
        const unsigned char *pix = te->pixels;
        unsigned eb0, el0, eb1, el1, eb2, el2;
        edge_bits(&e0, &eb0, &el0); edge_bits(&e1, &eb1, &el1); edge_bits(&e2, &eb2, &el2);
        for (y = y0; y <= y1; y++) {
            float py = (float)y + 0.5f, r0, r1, r2, px;
            int xa = x0, xb = x1, cur = -1;
            unsigned *row = 0;
            SSTile *trow = &s->tiles[(y >> SS_TILE_SHIFT) * s->tx];
            if (!edge_span(&e0, py, &xa, &xb) || !edge_span(&e1, py, &xa, &xb) || !edge_span(&e2, py, &xa, &xb)) continue;
            if (oc.on && (!tex_span(oc.u0 + oc.uy * (py - oc.cy) - oc.ux * oc.cx, oc.ux, oc.ulo, oc.uhi, oc.ulo_inf, oc.uhi_inf, &xa, &xb) ||
                          !tex_span(oc.v0 + oc.vy * (py - oc.cy) - oc.vx * oc.cx, oc.vx, oc.vlo, oc.vhi, oc.vlo_inf, oc.vhi_inf, &xa, &xb))) continue;
            r0 = e0.dx * (py - e0.ay); r1 = e1.dx * (py - e1.ay); r2 = e2.dx * (py - e2.ay);
            /* Точні краї рядка. Кожна w_i(px) = sg·(r − dy·(px − ax)) монотонна по px (віднімання, множення на сталу
             * й віднімання від сталої зберігають порядок при будь-якому монотонному округленні — і x86, і EE), тест
             * edge_in — поріг по w, тож пікселі рядка всередині трикутника — суцільний відрізок. Його краї шукаються
             * тим самим тестом від консервативних меж, усередині тест не потрібен (той самий набір пікселів). */
#define INSIDE(PX) (w0.f = sg0 * (r0 - dy0 * ((PX) - ax0)), w1.f = sg1 * (r1 - dy1 * ((PX) - ax1)), \
                    w2.f = sg2 * (r2 - dy2 * ((PX) - ax2)), !((w0.u - eb0 > el0) | (w1.u - eb1 > el1) | (w2.u - eb2 > el2)))
            {
                FBits w0, w1, w2;
                px = (float)xa + 0.5f;   /* +1 / −1: півцілі < 2^23 додаються точно — те саме, що (float)x + 0.5f */
                while (xa <= xb && !INSIDE(px)) { xa++; px += 1.0f; }
                if (xa > xb) continue;
                {
                    float pxb = (float)xb + 0.5f;
                    while (!INSIDE(pxb)) { xb--; pxb -= 1.0f; }   /* xa всередині — зупиниться не лівіше xa */
                }
            }
#undef INSIDE
            for (x = xa; x <= xb;) {
                /* прохід 1 (без викликів — значення циклу лишаються в регістрах): індекс CLUT пікселів відрізка до
                 * ROWBUF; прохід 2: кеш запису, тайл, запис — у тому самому порядку x */
                int xe = xb - x >= ROWBUF ? x + ROWBUF - 1 : xb, n = 0, k;
                for (; x <= xe; x++, px += 1.0f) {
                    float l1 = (r1 - dy1 * (px - ax1)) * inv1, l2 = (r2 - dy2 * (px - ax2)) * inv2;
                    int tu = itex(bu + l1 * du1 + l2 * du2), tv = itex(bv + l1 * dv1 + l2 * dv2);
                    if ((unsigned)tu >= (unsigned)tw) tu = tu < 0 ? 0 : tw - 1;
                    if ((unsigned)tv >= (unsigned)th) tv = tv < 0 ? 0 : th - 1;
                    s_rx[n] = (unsigned short)x;
                    s_ri[n] = pix[(unsigned)tv * stride + (unsigned)tu];
                    n++;
                }
                for (k = 0; k < n; k++) {
                    unsigned idx = s_ri[k];
                    int xx = s_rx[k];
                    ClutEnt *e = &s_ent[idx];
                    unsigned *d;
                    if (e->gen != s_ent_gen) ent_fill(e, te->clut[idx], vr, vg, vb, va, bl, normal, fast_int);
                    if (e->kind == ENT_SKIP) continue;
                    if ((xx >> SS_TILE_SHIFT) != cur) {
                        cur = xx >> SS_TILE_SHIFT;
                        row = tile_writable(&trow[cur]);
                        if (row) row += (y & (SS_TILE - 1)) << SS_TILE_SHIFT;
                    }
                    if (!row) continue;
                    d = &row[xx & (SS_TILE - 1)];
                    s_drawn++;
                    if (e->kind == ENT_CONST) { *d = e->px; continue; }
                    if (e->kind == ENT_INT) {   /* = цілочисельна гілка (часткова альфа текселя) */
                        unsigned c = e->px, ca = c >> 24, o = *d, ia = 255u - ca, da = tex_alpha_from_gs(o >> 24);
                        unsigned rr = tex_div255((c & 255u) * ca + (o & 255u) * ia + 127u);
                        unsigned gg = tex_div255(((c >> 8) & 255u) * ca + ((o >> 8) & 255u) * ia + 127u);
                        unsigned bb2 = tex_div255(((c >> 16) & 255u) * ca + ((o >> 16) & 255u) * ia + 127u);
                        unsigned aa = tex_div255(ca * ca + da * ia + 127u);
                        *d = rr | (gg << 8) | (bb2 << 16) | (tex_alpha_to_gs(aa) << 24);
                        continue;
                    }
                    if (!e->lut && use_lut && ++e->uses >= LUT_MIN) e->lut = lut_get(e, bl);
                    if (e->lut) {
                        const BlendLut *L = e->lut;
                        unsigned o = *d;
                        *d = (unsigned)L->r[o & 255u] | ((unsigned)L->g[(o >> 8) & 255u] << 8) |
                             ((unsigned)L->b[(o >> 16) & 255u] << 16) | ((unsigned)L->a[o >> 24] << 24);
                    } else {
                        blend_px(d, e->r, e->g, e->b, e->a, bl);
                    }
                }
            }
        }
        return;
    }
    for (y = y0; y <= y1; y++) {
        float py = (float)y + 0.5f;
        int xa = x0, xb = x1, cur = -1;
        unsigned *row = 0;
        SSTile *trow = &s->tiles[(y >> SS_TILE_SHIFT) * s->tx];
        if (!edge_span(&e0, py, &xa, &xb) || !edge_span(&e1, py, &xa, &xb) || !edge_span(&e2, py, &xa, &xb)) continue;
        if (oc.on && (!tex_span(oc.u0 + oc.uy * (py - oc.cy) - oc.ux * oc.cx, oc.ux, oc.ulo, oc.uhi, oc.ulo_inf, oc.uhi_inf, &xa, &xb) ||
                      !tex_span(oc.v0 + oc.vy * (py - oc.cy) - oc.vx * oc.cx, oc.vx, oc.vlo, oc.vhi, oc.vlo_inf, oc.vhi_inf, &xa, &xb))) continue;
        for (x = xa; x <= xb; x++) {
            float px = (float)x + 0.5f;
            float w0 = edge_eval(&e0, px, py), w1, w2, l1, l2, r, g, b, a, vr, vg, vb, va;
            if (!edge_in(&e0, w0)) continue;
            w1 = edge_eval(&e1, px, py);
            if (!edge_in(&e1, w1)) continue;
            w2 = edge_eval(&e2, px, py);
            if (!edge_in(&e2, w2)) continue;
            l1 = w1 * inv; l2 = w2 * inv;   /* ваги v1 і v2 */
#define LERP(f) (v0->f + l1 * (v1->f - v0->f) + l2 * (v2->f - v0->f))
            if (cconst) { vr = v0->r; vg = v0->g; vb = v0->b; va = v0->a; }
            else { vr = LERP(r); vg = LERP(g); vb = LERP(b); va = LERP(a); }
            if (tex) {   /* = shade(): альфа спершу, щоб пропустити прозорий фрагмент до решти роботи */
                const float k = 1.0f / 255.0f;
                int tu = itex(LERP(u) * tex->uscale), tv = itex(LERP(v) * tex->uscale);
                unsigned t;
                if (te) {
                    if (tu < 0) tu = 0; else if (tu >= te->w) tu = te->w - 1;
                    if (tv < 0) tv = 0; else if (tv >= te->h) tv = te->h - 1;
                    t = te->clut[te->pixels[(unsigned)tv * te->stride + (unsigned)tu]];
                } else {
                    t = tex->fetch(tex, tu, tv);
                }
                a = (float)(t >> 24) * k * va;
                /* bm_normal з альфою джерела 0 — тотожність, включно з альфою кадру (як у ss_draw_rect, де це
                 * перевірено перебором); штампи крові (повернуті спрайти) здебільшого прозорі */
                if (normal && a <= 0.0f) continue;
                r = (float)(t & 255u) * k * vr;
                g = (float)((t >> 8) & 255u) * k * vg;
                b = (float)((t >> 16) & 255u) * k * vb;
                if (bl->fog) {
                    r = (float)(bl->fog_color & 255u) * k;
                    g = (float)((bl->fog_color >> 8) & 255u) * k;
                    b = (float)((bl->fog_color >> 16) & 255u) * k;
                }
            } else {
                shade(0, 0.0f, 0.0f, vr, vg, vb, va, bl, &r, &g, &b, &a);
            }
#undef LERP
            /* = plot(): покажчик на тайл — раз на відрізок рядка в межах тайла */
            if ((x >> SS_TILE_SHIFT) != cur) {
                cur = x >> SS_TILE_SHIFT;
                row = tile_writable(&trow[cur]);
                if (row) row += (y & (SS_TILE - 1)) << SS_TILE_SHIFT;
            }
            if (!row) continue;
            blend_px(&row[x & (SS_TILE - 1)], r, g, b, a, bl);
            s_drawn++;
        }
    }
}

void ss_draw_tris(SoftSurf *s, const SSVert *v, int n, const SSampler *tex, const SSBlend *b, const int clip[4]) {
    int k;
    for (k = 0; k + 2 < n; k += 3) {
        if (b->src == 5 && b->dst == 6 && v[k].a <= 0.0f && v[k + 1].a <= 0.0f && v[k + 2].a <= 0.0f) continue;   /* тотожність, див. ss_draw_rect */
        tri(s, &v[k], &v[k + 1], &v[k + 2], tex, b, clip);
    }
}

/* Лінії шириною 1 піксель: крок по головній осі, піксель під центром кроку. [?R4] правило
 * растеризації ліній D3D8 (diamond exit) відтворене наближено; у поверхні гра лінії майже не малює. */
void ss_draw_lines(SoftSurf *s, const SSVert *v, int n, const SSBlend *b, const int clip[4]) {
    int k;
    for (k = 0; k + 1 < n; k += 2) {
        const SSVert *p = &v[k], *q = &v[k + 1];
        float dx = q->x - p->x, dy = q->y - p->y;
        int steps = (int)ceilf(fmaxf(fabsf(dx), fabsf(dy))), i;
        if (steps < 1) steps = 1;
        for (i = 0; i < steps; i++) {
            float t = ((float)i + 0.5f) / (float)steps;
            int x = (int)floorf(p->x + dx * t), y = (int)floorf(p->y + dy * t);
            float r, g, bb, a;
            if (x < clip[0] || y < clip[1] || x >= clip[2] || y >= clip[3] || x < 0 || y < 0 || x >= s->sw || y >= s->sh) continue;
            shade(0, 0, 0, p->r + (q->r - p->r) * t, p->g + (q->g - p->g) * t, p->b + (q->b - p->b) * t,
                  p->a + (q->a - p->a) * t, b, &r, &g, &bb, &a);
            plot(s, x, y, r, g, bb, a, b);
        }
    }
}

extern unsigned plat_gs_opt_off;   /* A/B тим самим ELF (plat_gs.c, --opt-off) */
/* Попередня вибірка рядка кешу (EE: pref 0): знімок читає тайли (64 КБ) потоком з основної пам'яті, кеш даних EE —
 * 8 КБ. --opt-off 2097152 — без неї. У ss_draw_rect (наступний сегмент) виміряно гірше — не використовується. */
#ifdef _EE
#define SS_PREF(p) __asm__ volatile("pref 0, 0(%0)" : : "r"(p))
#else
#define SS_PREF(p) ((void)(p))
#endif
/* = (int)floorf(v) для |v| < 2^31 (усічення, мінус 1 для від'ємних неціліх): floorf на EE — виклик бібліотеки
 * (кадр входу в кімнату: ≈ 2 % — стовпчики й рядки ss_draw_rect) */
static inline int ifloor(float v) { int i = (int)v; return (float)i > v ? i - 1 : i; }
/* Запис непрозорих / прозорих сегментів у ss_draw_rect (R1.9.4, запікання підлоги scrSurfaceTiles: surf1 ×3 у surf3 —
 * рестарт кімнати). Сегмент — частина рядка цілі в одному тайлі. Після заповнення кешу рядка джерела (s_rc) для
 * кожного сегмента відомо: усі тексели з альфою 255 (op) чи 0 (tr).
 *  tr — тотожність для кожного пікселя (як ca == 0 у циклі): тайл не чіпається (однорідний лишається однорідним).
 *  op — результат не залежить від попереднього вмісту: (c & 0xFFFFFF) | (128 << 24) без розгалужень; рядок цілі з тим
 *       самим рядком джерела, що й попередній (збільшення: сховище 2/3 від ×3 — кожен рядок джерела двічі), — копія
 *       щойно записаного сегмента попереднього рядка того самого тайла.
 * Новий тайл (однорідний до виклику) виділяється без заповнення кольором: рядок заповнюється перед першим записом,
 * якщо сегмент не перекриває його повністю непрозорими пікселями, а не зачеплені рядки — наприкінці виклику
 * (rect_pend_finish). Вміст той самий, що з заповненням одразу. --opt-off 131072 — колишній цикл. */
#define RECT_SEG_MAX 34          /* ширина виклику ≤ 4096 → ≤ 33 тайли */
#define RECT_PEND_MAX 1152
typedef struct { SSTile *t; unsigned rows[SS_TILE / 32]; } RectPend;
static RectPend s_rpend[RECT_PEND_MAX];
static int s_nrpend;
static void rect_pend_finish(void) {
    int k, r, i;
    for (k = 0; k < s_nrpend; k++) {
        RectPend *pe = &s_rpend[k];
        unsigned f = pe->t->fill, *px = pe->t->px;
        for (r = 0; r < SS_TILE; r++)
            if (!((pe->rows[r >> 5] >> (r & 31)) & 1u)) {
                unsigned *row = px + (r << SS_TILE_SHIFT);
                for (i = 0; i < SS_TILE; i++) row[i] = f;
            }
    }
    s_nrpend = 0;
}
/* Кеш рядка джерела (цілочисельний шлях ss_draw_rect): rc[i] = тексель стовпчика tx[i] рядка ty (справжня альфа),
 * i < n; *an / *orr — AND / OR альф усіх n текселів (лише на зміні стовпчика: той самий стовпчик — те саме значення).
 * = вибірка в циклі ss_draw_rect; той самий sx (збільшення) — те саме значення. Спосіб вибірки — один на виклик, тож
 * окремий цикл на кожен (без розгалуження за видом джерела на кожен піксель). CT32 — пряме читання, = tex_texel: sx,
 * sty уже обмежені тими самими межами; слово RGBA (порядок байтів EE — little endian, буфер memalign 64), альфа зі
 * шкали GS тією самою функцією (тайлсети плиток — CT32: запікання підлоги scrSurfaceTiles, ≈ 20 % кадру рестарту —
 * виклик tex_texel за вказівником). --opt-off 65536 — через fetch. */
static __attribute__((noinline)) void rc_fill(const SSampler *tex, const SSTile *srow, const TexEntry *te, int sty, int ty,
                           const int *tx, unsigned *rc, int n, unsigned *an_out, unsigned *or_out) {
    int i, psx = -1;
    unsigned pc = 0, an = 255u, orr = 0u;
    if (srow) {
        for (i = 0; i < n; i++) {
            int sx = tx[i];
            if (sx != psx) {
                const SSTile *st = &srow[sx >> SS_TILE_SHIFT];
                unsigned c = st->px ? st->px[(sty << SS_TILE_SHIFT) | (sx & (SS_TILE - 1))] : st->fill;
                unsigned ca = tex_alpha_from_gs(c >> 24);
                pc = (c & 0x00FFFFFFu) | (ca << 24);
                an &= ca;
                orr |= ca;
                psx = sx;
            }
            rc[i] = pc;
        }
    } else if (te && te->fmt == TEX_FMT_T8) {
        const unsigned char *pr = te->pixels + (unsigned)sty * te->stride;
        for (i = 0; i < n; i++) {
            int sx = tx[i];
            if (sx != psx) { pc = te->clut[pr[sx]]; an &= pc >> 24; orr |= pc >> 24; psx = sx; }
            rc[i] = pc;
        }
    } else if (te && te->fmt == TEX_FMT_CT32 && !(plat_gs_opt_off & 65536u)) {
        const unsigned *pr = (const unsigned *)(const void *)(te->pixels + 4u * ((unsigned)sty * te->stride));
        for (i = 0; i < n; i++) {
            int sx = tx[i];
            if (sx != psx) {
                unsigned w = pr[sx], ca = tex_alpha_from_gs(w >> 24);
                pc = (w & 0x00FFFFFFu) | (ca << 24);
                an &= ca;
                orr |= ca;
                psx = sx;
            }
            rc[i] = pc;
        }
    } else {
        for (i = 0; i < n; i++) {
            int sx = tx[i];
            if (sx != psx) { pc = tex->fetch(tex, sx, ty); an &= pc >> 24; orr |= pc >> 24; psx = sx; }
            rc[i] = pc;
        }
    }
    *an_out = an;
    *or_out = orr;
}
/* ---- точні копії рядків: 1:1 і рівно 2× (рішення автора 2026-12-21: прискорити ривок після смерті) ----
 * scrSurfaceTiles складає підлогу кімнати: плитки 16×16 (CT32) одна до однієї в surf1, далі surf1 ×3 у surf3 зі сховищем 2/3 —
 * тобто рівно 2×. Непрозорий тексель (альфа GS 0x80) за bm_normal перезаписує піксель без змін, прозорий (0) не міняє нічого, тож
 * рядок із самих непрозорих — копія слів (EE: 128-бітні lq / pextlw / sq, 16 текселів за прохід), а змішаний — поелементно тією
 * самою формулою, що й цикл ss_draw_rect. Обхід — за тайлами цілі, а не за рядками всієї поверхні. Вибірку не вгадано:
 * відповідність 1:1 / 2× перевіряється за обчисленими стовпчиками tx, рядки рахує та сама формула; решта — 0, тобто
 * загальним шляхом. ss_blit_off — лише загальний шлях (самоперевірка blit_selftest.c, тести). */
int ss_blit_off HM_BSS_TAIL = 0;
#ifdef _EE
/* AND і OR 4·n4 чотирислів; n4 ≥ 1, p — на 16 байтів. Цикли — довші за 6 інструкцій (помилка коротких циклів R5900) */
static inline void q_class(const unsigned *p, int n4, unsigned *an, unsigned *orr) {
    __asm__ volatile(
        ".set push\n\t.set noreorder\n\t"
        "pnor $8, $0, $0\n\tpor $9, $0, $0\n"
        "1:\tlq $10, 0(%0)\n\tlq $11, 16(%0)\n\tlq $12, 32(%0)\n\tlq $13, 48(%0)\n\t"
        "addiu %1, %1, -1\n\taddiu %0, %0, 64\n\t"
        "pand $8, $8, $10\n\tpor $9, $9, $10\n\tpand $8, $8, $11\n\tpor $9, $9, $11\n\t"
        "pand $8, $8, $12\n\tpor $9, $9, $12\n\tpand $8, $8, $13\n\tbgtz %1, 1b\n\tpor $9, $9, $13\n\t"
        "pcpyud $10, $8, $8\n\tpcpyud $11, $9, $9\n\tand $8, $8, $10\n\tor $9, $9, $11\n\t"
        "dsrl32 $10, $8, 0\n\tdsrl32 $11, $9, 0\n\tand $8, $8, $10\n\tor $9, $9, $11\n\t"
        "sll %2, $8, 0\n\tsll %3, $9, 0\n\t.set pop"
        : "+r"(p), "+r"(n4), "=r"(*an), "=r"(*orr) : : "$8", "$9", "$10", "$11", "$12", "$13", "memory");
}
static inline void q_copy1(unsigned *d, const unsigned *p, int n4) {
    __asm__ volatile(
        ".set push\n\t.set noreorder\n"
        "1:\tlq $8, 0(%1)\n\tlq $9, 16(%1)\n\tlq $10, 32(%1)\n\tlq $11, 48(%1)\n\t"
        "addiu %2, %2, -1\n\taddiu %1, %1, 64\n\t"
        "sq $8, 0(%0)\n\tsq $9, 16(%0)\n\tsq $10, 32(%0)\n\tsq $11, 48(%0)\n\tbgtz %2, 1b\n\taddiu %0, %0, 64\n\t.set pop"
        : "+r"(d), "+r"(p), "+r"(n4) : : "$8", "$9", "$10", "$11", "memory");
}
/* кожне слово двічі; e — другий такий самий рядок цілі (або той самий d) */
static inline void q_copy2(unsigned *d, unsigned *e, const unsigned *p, int n4) {
    __asm__ volatile(
        ".set push\n\t.set noreorder\n"
        "1:\tlq $8, 0(%2)\n\tlq $9, 16(%2)\n\tlq $10, 32(%2)\n\tlq $11, 48(%2)\n\t"
        "pextlw $12, $8, $8\n\tpextuw $13, $8, $8\n\tpextlw $14, $9, $9\n\tpextuw $15, $9, $9\n\t"
        "sq $12, 0(%0)\n\tsq $13, 16(%0)\n\tsq $14, 32(%0)\n\tsq $15, 48(%0)\n\t"
        "sq $12, 0(%1)\n\tsq $13, 16(%1)\n\tsq $14, 32(%1)\n\tsq $15, 48(%1)\n\t"
        "pextlw $12, $10, $10\n\tpextuw $13, $10, $10\n\tpextlw $14, $11, $11\n\tpextuw $15, $11, $11\n\t"
        "addiu %3, %3, -1\n\taddiu %2, %2, 64\n\t"
        "sq $12, 64(%0)\n\tsq $13, 80(%0)\n\tsq $14, 96(%0)\n\tsq $15, 112(%0)\n\taddiu %0, %0, 128\n\t"
        "sq $12, 64(%1)\n\tsq $13, 80(%1)\n\tsq $14, 96(%1)\n\tsq $15, 112(%1)\n\tbgtz %3, 1b\n\taddiu %1, %1, 128\n\t.set pop"
        : "+r"(d), "+r"(e), "+r"(p), "+r"(n4) : : "$8", "$9", "$10", "$11", "$12", "$13", "$14", "$15", "memory");
}
#else
static void q_class(const unsigned *p, int n4, unsigned *an, unsigned *orr) {
    unsigned a = ~0u, o = 0u;
    int i;
    for (i = 0; i < n4 * 16; i++) { a &= p[i]; o |= p[i]; }
    *an = a; *orr = o;
}
static void q_copy1(unsigned *d, const unsigned *p, int n4) { memcpy(d, p, (size_t)n4 * 64u); }
static void q_copy2(unsigned *d, unsigned *e, const unsigned *p, int n4) {
    int i;
    for (i = 0; i < n4 * 16; i++) d[2 * i] = d[2 * i + 1] = e[2 * i] = e[2 * i + 1] = p[i];
}
#endif
static inline void fill_row(unsigned *row, unsigned f) { int i; for (i = 0; i < SS_TILE; i++) row[i] = f; }
/* bm_normal одного текселя (альфа GS wa — не 0 і не ≥ 128) поверх *d: формула циклу ss_draw_rect */
static inline void blend_word(unsigned *d, unsigned cc, unsigned ca) {
    unsigned o = *d, ia = 255u - ca, da = tex_alpha_from_gs(o >> 24);
    unsigned rr = tex_div255((cc & 255u) * ca + (o & 255u) * ia + 127u);
    unsigned gg = tex_div255(((cc >> 8) & 255u) * ca + ((o >> 8) & 255u) * ia + 127u);
    unsigned bb = tex_div255(((cc >> 16) & 255u) * ca + ((o >> 16) & 255u) * ia + 127u);
    unsigned aa = tex_div255(ca * ca + da * ia + 127u);
    *d = rr | (gg << 8) | (bb << 16) | (tex_alpha_to_gs(aa) << 24);
}
/* змішаний рядок: n текселів, кожен — у (1 << up) пікселів рядка d */
static void row_mix(unsigned *d, const unsigned *p, int n, int up) {
    int i;
    for (i = 0; i < n; i++) {
        unsigned w = p[i], wa = w >> 24;
        if (wa == 0u) continue;
        if (wa >= 128u) {
            w = (w & 0x00FFFFFFu) | (128u << 24);
            d[i << up] = w;
            if (up) d[2 * i + 1] = w;
        } else {
            unsigned ca = tex_alpha_from_gs(wa);
            blend_word(&d[i << up], w, ca);
            if (up) blend_word(&d[2 * i + 1], w, ca);
        }
    }
}
/* Прямокутник [x0, x1) × [y0, y1) цілі; tx — стовпчики вибірки (уже обмежені), рядок y — ifloor((v0 + (y + 0.5 − ay)·dv)·uscale).
 * 1 — намальовано, 0 — не той випадок (ціль не змінено). */
static HM_TAIL int rect_blit(SoftSurf *s, const SSampler *tex, const int *tx, int x0, int y0, int x1, int y1, float v0, float ay, float dv) {
    const SoftSurf *ss = tex->kind == 1 ? (const SoftSurf *)tex->src : 0;
    const TexEntry *te = tex->kind == 2 ? (const TexEntry *)tex->src : 0;
    int n = x1 - x0, sx0 = tx[0], up, i, x, y, xb, yb, lim;
    int sty[SS_TILE];
    unsigned flat[SS_TILE] __attribute__((aligned(16)));   /* рядок однорідного тайла джерела */
    if (ss_blit_off || (!ss && !(te && te->fmt == TEX_FMT_CT32))) return 0;
    up = n > 1 && tx[1] == sx0;
    if (up && ((x0 | n) & 1)) return 0;
    if (ss && ((sx0 - (x0 >> up)) & ((SS_TILE >> up) - 1))) return 0;   /* сегмент цілі (тайл) читає один тайл джерела */
    for (i = 0; i < n; i++) if (tx[i] != sx0 + (i >> up)) return 0;
    lim = (ss ? ss->sh : te->h) - 1;
    s_pack_idle = 0; s_pack_keep = ss;
    for (y = y0; y < y1; y = yb) {
        yb = ((y >> SS_TILE_SHIFT) + 1) << SS_TILE_SHIFT;
        if (yb > y1) yb = y1;
        for (i = y; i < yb; i++) {
            int ty = ifloor((v0 + ((float)i + 0.5f - ay) * dv) * tex->uscale);
            sty[i - y] = ty < 0 ? 0 : ty > lim ? lim : ty;
        }
        for (x = x0; x < x1; x = xb) {
            SSTile *t = &s->tiles[(y >> SS_TILE_SHIFT) * s->tx + (x >> SS_TILE_SHIFT)];
            int sx = sx0 + ((x - x0) >> up), nt, r, fresh = 0;
            unsigned *px = 0, done[SS_TILE / 32] = { 0 };
            const SSTile *lt = 0;
            xb = ((x >> SS_TILE_SHIFT) + 1) << SS_TILE_SHIFT;
            if (xb > x1) xb = x1;
            nt = (xb - x) >> up;
            for (r = y; r < yb;) {
                int sy = sty[r - y], rep = r + 1 < yb && sty[r + 1 - y] == sy ? 2 : 1, op, k, n4;
                const unsigned *src;
                unsigned an, orr, *d;
                if (ss) {
                    const SSTile *st = &ss->tiles[(sy >> SS_TILE_SHIFT) * ss->tx + (sx >> SS_TILE_SHIFT)];
                    if (st->px) src = st->px + (((sy & (SS_TILE - 1)) << SS_TILE_SHIFT) | (sx & (SS_TILE - 1)));
                    else {
                        if ((st->fill >> 24) == 0u) { r += rep; continue; }
                        if (st != lt) { fill_row(flat, st->fill); lt = st; }
                        src = flat;
                    }
                } else src = (const unsigned *)(const void *)te->pixels + (unsigned)sy * te->stride + sx;
                /* ядра — по 16 текселів на вирівняних адресах; хвіст і невирівняні плитки — поелементно */
                n4 = !(((size_t)src & 15u) | ((unsigned)x & 3u)) ? nt >> 4 : 0;
                an = ~0u; orr = 0u;
                if (n4) q_class(src, n4, &an, &orr);
                for (k = n4 * 16; k < nt; k++) { an &= src[k]; orr |= src[k]; }
                if ((orr >> 24) == 0u) { r += rep; continue; }   /* увесь прозорий — тотожність */
                op = (an >> 24) == 128u && (orr >> 24) == 128u;
                if (!px) {
                    if (!t->px && !t->packed) {   /* новий тайл — без заповнення кольором одразу */
                        unsigned *p = tile_alloc();
                        if (!p) break;
                        t->px = p;
                        fresh = 1;
                    }
                    px = tile_writable(t);
                    if (!px) break;
                }
                d = px + (((r & (SS_TILE - 1)) << SS_TILE_SHIFT) | (x & (SS_TILE - 1)));
                if (fresh)
                    for (k = r & (SS_TILE - 1); k < (r & (SS_TILE - 1)) + rep; k++) {
                        if (!op || xb - x != SS_TILE) fill_row(px + (k << SS_TILE_SHIFT), t->fill);
                        done[k >> 5] |= 1u << (k & 31);
                    }
                if (op) {
                    unsigned *e = rep == 2 ? d + SS_TILE : d;
                    if (up) {
                        if (n4) q_copy2(d, e, src, n4);
                        for (k = n4 * 16; k < nt; k++) d[2 * k] = d[2 * k + 1] = e[2 * k] = e[2 * k + 1] = src[k];
                    } else {
                        if (n4) { q_copy1(d, src, n4); if (rep == 2) q_copy1(e, src, n4); }
                        for (k = n4 * 16; k < nt; k++) d[k] = e[k] = src[k];
                    }
                } else {
                    row_mix(d, src, nt, up);
                    if (rep == 2) row_mix(d + SS_TILE, src, nt, up);
                }
                s_fast += (unsigned long)((xb - x) * rep);
                r += rep;
            }
            if (fresh && px)
                for (r = 0; r < SS_TILE; r++) if (!((done[r >> 5] >> (r & 31)) & 1u)) fill_row(px + (r << SS_TILE_SHIFT), t->fill);
        }
    }
    s_pack_idle = 1; s_pack_keep = 0;
    return 1;
}
void ss_draw_rect(SoftSurf *s, const SSVert *a, const SSVert *b, const SSampler *tex, const SSBlend *bl, const int clip[4]) {
    float xmin = fminf(a->x, b->x), xmax = fmaxf(a->x, b->x), ymin = fminf(a->y, b->y), ymax = fmaxf(a->y, b->y);
    float du, dv;
    int x0 = (int)ceilf(xmin - 0.5f), x1 = (int)ceilf(xmax - 0.5f);   /* [x0, x1): xmin <= x+0.5 < xmax */
    int y0 = (int)ceilf(ymin - 0.5f), y1 = (int)ceilf(ymax - 0.5f);
    int x, y, fast_int, xs, xe, ov0, ov1, use_rc, rc_ty = -0x7fffffff, seg_on, seg_fused, rc_fresh = 0, cur_trow = -1;
    unsigned rc_an, rc_or;
    signed char seg_op[RECT_SEG_MAX], seg_tr[RECT_SEG_MAX];
    int last_op_y[RECT_SEG_MAX], cur_pend[RECT_SEG_MAX];
    static int s_tx[4096];
    static unsigned s_rc[4096];   /* цілочисельний шлях: тексели рядка джерела (справжня альфа) для поточного ty */
    if (xmax <= xmin || ymax <= ymin) return;
    /* bm_normal з альфою джерела 0 (альфа вершин 0) — тотожність, включно з альфою кадру: перетворення
     * шкал GS → 0..255 → GS тотожне для всіх 129 значень (перевірено перебором) */
    if (bl->src == 5 && bl->dst == 6 && a->a <= 0.0f) return;
    /* Джерело — програмна поверхня, уся прозора (кожен тайл однорідний з альфою 0, без буфера — як після
     * ss_clear з альфою 0): при bm_normal кожен фрагмент має альфу 0 — та сама тотожність. Запікання підлоги
     * (scrSurfaceTiles): Draw objSurfacer під screen_redraw малює щойно очищені surf2 / surf3 у surf1 — 2 × 51 мс
     * на EE при вході в кімнату. */
    if (tex && tex->kind == 1 && bl->src == 5 && bl->dst == 6) {
        const SoftSurf *ss = (const SoftSurf *)tex->src;
        int k, n = ss->tx * ss->ty;
        for (k = 0; k < n; k++) if (ss->tiles[k].px || (ss->tiles[k].fill >> 24) != 0u) break;
        if (k == n) return;
    }
    if (x0 < clip[0]) x0 = clip[0];
    if (y0 < clip[1]) y0 = clip[1];
    if (x1 > clip[2]) x1 = clip[2];
    if (y1 > clip[3]) y1 = clip[3];
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > s->sw) x1 = s->sw;
    if (y1 > s->sh) y1 = s->sh;
    if (x0 >= x1 || y0 >= y1 || x1 - x0 > 4096) return;
    /* колір вершини — 8-бітний (c/255), тож «білий» = r, g, b ≥ 254.5/255 (точна рівність 1.0 не тримається:
     * з -ffast-math на EE c/255 компілюється як c·(1/255) = 0.99999994); альфа GM — дійсне, тут потрібна 1 */
    fast_int = tex && !bl->fog && bl->src == 5 && bl->dst == 6 && a->r >= 254.5f / 255.0f && a->g >= 254.5f / 255.0f &&
               a->b >= 254.5f / 255.0f && a->a >= 1.0f;
    du = (b->u - a->u) / (b->x - a->x);
    dv = (b->v - a->v) / (b->y - a->y);
    if (tex) {
        /* для прямої вибірки (kind 1/2) стовпчики одразу обмежуються, як у ss_pixel / tex_texel */
        int lim = tex->kind == 1 ? ((const SoftSurf *)tex->src)->sw - 1 : tex->kind == 2 ? ((const TexEntry *)tex->src)->w - 1 : 0x7fffffff;
        for (x = x0; x < x1; x++) {
            int sx = ifloor((a->u + ((float)x + 0.5f - a->x) * du) * tex->uscale);
            if (tex->kind) sx = sx < 0 ? 0 : sx > lim ? lim : sx;
            s_tx[x - x0] = sx;
        }
    }
    /* bm_normal, T8 (kind 2): лише стовпчики й рядки, що вибирають тексели з непрозорої області (bbox текселів
     * з альфою > 0) — решта пікселів вибирала б тексель з альфою 0, а це тотожність. Координати вже обмежені. */
    xs = x0; xe = x1; ov0 = 0; ov1 = 0x7fffffff;
    if (tex && tex->kind == 2 && ((const TexEntry *)tex->src)->fmt == TEX_FMT_T8 && bl->src == 5 && bl->dst == 6) {
        int ou0, ou1, r = tex_opaque_bbox((TexEntry *)tex->src, &ou0, &ou1, &ov0, &ov1);
        if (r == 0) return;
        if (r == 1) {
            while (xs < xe && (s_tx[xs - x0] < ou0 || s_tx[xs - x0] > ou1)) xs++;
            while (xe > xs && (s_tx[xe - 1 - x0] < ou0 || s_tx[xe - 1 - x0] > ou1)) xe--;
            if (xs >= xe) return;
        } else { ov0 = 0; ov1 = 0x7fffffff; }
    }
    /* Кеш рядка джерела (цілочисельний шлях): при збільшенні той самий рядок текселів вибирається кількома рядками
     * цілі (запікання підлоги scrSurfaceTiles: surf1 ×3 у surf3 зі сховищем 2/3 — кожен рядок двічі). Тексели —
     * функція лише ty і стовпчиків s_tx, тож рядок вибирається раз; поверхня сама в себе — без кешу (джерело
     * змінюється під час виклику). */
    use_rc = fast_int && !(tex->kind == 1 && tex->src == (const void *)s);
    seg_on = use_rc && !(plat_gs_opt_off & 131072u);
    seg_fused = seg_on && !(plat_gs_opt_off & 4194304u);
    if (use_rc && xs == x0 && xe == x1 && rect_blit(s, tex, s_tx, x0, y0, x1, y1, a->v, a->y, dv)) goto drawn;
    s_nrpend = 0;
    for (y = y0; y < y1; y++) {
        int ty = tex ? ifloor((a->v + ((float)y + 0.5f - a->y) * dv) * tex->uscale) : 0;
        const SSTile *srow = 0;          /* kind 1: тайли рядка джерела */
        const TexEntry *te = 0;          /* kind 2 */
        int sty = 0;
        if (tex && tex->kind == 1) {
            const SoftSurf *ss = (const SoftSurf *)tex->src;
            sty = ty < 0 ? 0 : ty >= ss->sh ? ss->sh - 1 : ty;
            srow = &ss->tiles[(sty >> SS_TILE_SHIFT) * ss->tx];
            sty &= SS_TILE - 1;
        } else if (tex && tex->kind == 2) {
            te = (const TexEntry *)tex->src;
            sty = ty < 0 ? 0 : ty >= te->h ? te->h - 1 : ty;
            if (sty < ov0 || sty > ov1) continue;   /* рядок текселів поза непрозорою областю (див. вище) */
        }
        if (use_rc && ty != rc_ty) {
            /* кеш рядка — rc_fill; із сегментами — по сегменту в циклі запису нижче (s_rc широкого виклику — до 16 КБ,
             * більше за кеш даних EE: заповнення, прапорці й запис цілого рядка читали його з пам'яті тричі).
             * --opt-off 4194304 — цілий рядок тут і прапорці окремим проходом. */
            rc_ty = ty;
            rc_fresh = 1;
            if (!seg_fused) rc_fill(tex, srow, te, sty, ty, s_tx + (xs - x0), s_rc + (xs - x0), xe - xs, &rc_an, &rc_or);
        }
        if (seg_on) {
            int col0 = xs >> SS_TILE_SHIFT;
            if (rc_fresh && !seg_fused) {   /* прапорці сегментів для нового рядка джерела */
                for (x = xs; x < xe;) {
                    int end = ((x >> SS_TILE_SHIFT) + 1) << SS_TILE_SHIFT, c = (x >> SS_TILE_SHIFT) - col0;
                    unsigned an = 255u, orr = 0u;
                    if (end > xe) end = xe;
                    for (; x < end; x++) { unsigned ca = s_rc[x - x0] >> 24; an &= ca; orr |= ca; }
                    seg_op[c] = an == 255u;
                    seg_tr[c] = orr == 0u;
                    last_op_y[c] = -2;
                }
            }
            if ((y >> SS_TILE_SHIFT) != cur_trow) {
                int c;
                cur_trow = y >> SS_TILE_SHIFT;
                for (c = 0; c < RECT_SEG_MAX; c++) cur_pend[c] = -1;
            }
            for (x = xs; x < xe;) {
                SSTile *t = &s->tiles[(y >> SS_TILE_SHIFT) * s->tx + (x >> SS_TILE_SHIFT)];
                int end = ((x >> SS_TILE_SHIFT) + 1) << SS_TILE_SHIFT, c = (x >> SS_TILE_SHIFT) - col0, cnt;
                unsigned *row, *dr;
                const unsigned *rc;
                if (end > xe) end = xe;
                cnt = end - x;
                if (rc_fresh && seg_fused) {   /* кеш рядка й прапорці — для цього сегмента, поки він у кеші даних */
                    rc_fill(tex, srow, te, sty, ty, s_tx + (x - x0), s_rc + (x - x0), cnt, &rc_an, &rc_or);
                    seg_op[c] = rc_an == 255u;
                    seg_tr[c] = rc_or == 0u;
                    last_op_y[c] = -2;
                }
                if (seg_tr[c]) { x = end; continue; }   /* тотожність */
                if (!t->px && !t->packed && cur_pend[c] < 0 && s_nrpend < RECT_PEND_MAX) {   /* новий тайл — без заповнення */
                    unsigned *p = tile_alloc();
                    if (p) {
                        RectPend *pe = &s_rpend[s_nrpend];
                        t->px = p;
                        pe->t = t;
                        memset(pe->rows, 0, sizeof pe->rows);
                        cur_pend[c] = s_nrpend++;
                    }
                }
                row = tile_writable(t);
                if (!row) { x = end; continue; }
                row += (y & (SS_TILE - 1)) << SS_TILE_SHIFT;
                if (cur_pend[c] >= 0) {
                    RectPend *pe = &s_rpend[cur_pend[c]];
                    int r = y & (SS_TILE - 1);
                    if (!((pe->rows[r >> 5] >> (r & 31)) & 1u)) {
                        if (!(seg_op[c] && cnt == SS_TILE)) {   /* рядок перезапишеться не повністю — спершу колір тайла */
                            unsigned f = t->fill;
                            int i;
                            for (i = 0; i < SS_TILE; i++) row[i] = f;
                        }
                        pe->rows[r >> 5] |= 1u << (r & 31);
                    }
                }
                s_fast += (unsigned long)cnt;
                rc = &s_rc[x - x0];
                dr = &row[x & (SS_TILE - 1)];
                if (seg_op[c]) {
                    if (!rc_fresh && last_op_y[c] == y - 1 && (y & (SS_TILE - 1)) != 0) {
                        memcpy(dr, dr - SS_TILE, sizeof(unsigned) * (size_t)cnt);   /* той самий рядок джерела */
                    } else {
                        int i;
                        for (i = 0; i < cnt; i++) dr[i] = (rc[i] & 0x00FFFFFFu) | (128u << 24);
                    }
                    last_op_y[c] = y;
                } else {
                    int i;
                    for (i = 0; i < cnt; i++) {   /* = цикл use_rc нижче */
                        unsigned cc = rc[i], ca = cc >> 24;
                        if (ca == 255u) { dr[i] = (cc & 0x00FFFFFFu) | (128u << 24); continue; }
                        if (ca == 0u) continue;
                        {
                            unsigned o = dr[i], ia = 255u - ca, da = tex_alpha_from_gs(o >> 24);
                            unsigned rr = tex_div255((cc & 255u) * ca + (o & 255u) * ia + 127u);
                            unsigned gg = tex_div255(((cc >> 8) & 255u) * ca + ((o >> 8) & 255u) * ia + 127u);
                            unsigned bb2 = tex_div255(((cc >> 16) & 255u) * ca + ((o >> 16) & 255u) * ia + 127u);
                            unsigned aa = tex_div255(ca * ca + da * ia + 127u);
                            dr[i] = rr | (gg << 8) | (bb2 << 16) | (tex_alpha_to_gs(aa) << 24);
                        }
                    }
                }
                x = end;
            }
            rc_fresh = 0;
            continue;
        }
        for (x = xs; x < xe;) {
            SSTile *t = &s->tiles[(y >> SS_TILE_SHIFT) * s->tx + (x >> SS_TILE_SHIFT)];
            int end = ((x >> SS_TILE_SHIFT) + 1) << SS_TILE_SHIFT;
            unsigned *row = tile_writable(t);
            if (end > xe) end = xe;
            if (!row) { x = end; continue; }
            row += (y & (SS_TILE - 1)) << SS_TILE_SHIFT;
            if (fast_int) {
                s_fast += (unsigned long)(end - x);
                if (use_rc) {
                    /* = цикл нижче з вибіркою з кешу рядка: та сама арифметика (без від'ємних зсувів вказівника) */
                    const unsigned *rc = &s_rc[x - x0];
                    unsigned *dr = &row[x & (SS_TILE - 1)];
                    int i, cnt = end - x;
                    for (i = 0; i < cnt; i++) {
                        unsigned c = rc[i], ca = c >> 24;
                        if (ca == 255u) { dr[i] = (c & 0x00FFFFFFu) | (128u << 24); continue; }
                        if (ca == 0u) continue;
                        {
                            unsigned o = dr[i], ia = 255u - ca, da = tex_alpha_from_gs(o >> 24);
                            unsigned rr = tex_div255((c & 255u) * ca + (o & 255u) * ia + 127u);
                            unsigned gg = tex_div255(((c >> 8) & 255u) * ca + ((o >> 8) & 255u) * ia + 127u);
                            unsigned bb2 = tex_div255(((c >> 16) & 255u) * ca + ((o >> 16) & 255u) * ia + 127u);
                            unsigned aa = tex_div255(ca * ca + da * ia + 127u);
                            dr[i] = rr | (gg << 8) | (bb2 << 16) | (tex_alpha_to_gs(aa) << 24);
                        }
                    }
                    x = end;
                    continue;
                }
                /* bm_normal, білий колір вершини, альфа 1, без туману: цілочисельно, побітно як blend_px
                 * (дріб (c·a + d·(255−a))/255 ніколи не дорівнює 0.5 — округлення збігається з float) */
                for (; x < end; x++) {
                    unsigned c, ca, *d = &row[x & (SS_TILE - 1)];
                    int sx = s_tx[x - x0];
                    if (srow) {
                        const SSTile *st = &srow[sx >> SS_TILE_SHIFT];
                        c = st->px ? st->px[(sty << SS_TILE_SHIFT) | (sx & (SS_TILE - 1))] : st->fill;
                        c = (c & 0x00FFFFFFu) | (tex_alpha_from_gs(c >> 24) << 24);
                    } else if (te && te->fmt == TEX_FMT_T8) {
                        c = te->clut[te->pixels[(unsigned)sty * te->stride + (unsigned)sx]];
                    } else {
                        c = tex->fetch(tex, sx, ty);
                    }
                    ca = c >> 24;
                    if (ca == 255u) { *d = (c & 0x00FFFFFFu) | (128u << 24); continue; }
                    if (ca == 0u) continue;   /* тотожність: RGB не змінюється, альфа da·(1−0) = da (див. ss_draw_rect) */
                    {
                        unsigned o = *d, ia = 255u - ca, da = tex_alpha_from_gs(o >> 24);
                        unsigned rr = tex_div255((c & 255u) * ca + (o & 255u) * ia + 127u);
                        unsigned gg = tex_div255(((c >> 8) & 255u) * ca + ((o >> 8) & 255u) * ia + 127u);
                        unsigned bb2 = tex_div255(((c >> 16) & 255u) * ca + ((o >> 16) & 255u) * ia + 127u);
                        unsigned aa = tex_div255(ca * ca + da * ia + 127u);
                        *d = rr | (gg << 8) | (bb2 << 16) | (tex_alpha_to_gs(aa) << 24);
                    }
                }
                continue;
            }
            for (; x < end; x++) {
                float r, g, bb, al;
                if (tex) {
                    /* T8 (kind 2) — як у цілочисельній гілці вище: стовпчики вже обмежені, рядок — sty */
                    unsigned c = (te && te->fmt == TEX_FMT_T8) ? te->clut[te->pixels[(unsigned)sty * te->stride + (unsigned)s_tx[x - x0]]]
                                                                : tex->fetch(tex, s_tx[x - x0], ty);
                    const float k = 1.0f / 255.0f;
                    r = (float)(c & 255u) * k * a->r;
                    g = (float)((c >> 8) & 255u) * k * a->g;
                    bb = (float)((c >> 16) & 255u) * k * a->b;
                    al = (float)(c >> 24) * k * a->a;
                    if (bl->fog) {
                        r = (float)(bl->fog_color & 255u) * k;
                        g = (float)((bl->fog_color >> 8) & 255u) * k;
                        bb = (float)((bl->fog_color >> 16) & 255u) * k;
                    }
                } else {
                    shade(0, 0, 0, a->r, a->g, a->b, a->a, bl, &r, &g, &bb, &al);
                }
                blend_px(&row[x & (SS_TILE - 1)], r, g, bb, al, bl);
            }
        }
    }
    if (s_nrpend) rect_pend_finish();
drawn:
    s_drawn += (unsigned long)(x1 - x0) * (unsigned long)(y1 - y0);
}

#if defined(HM_DEBUG) || !defined(_EE)
/* Налагодження (--surf-hash): FNV-1a значень пікселів у порядку тайлів — однорідний тайл без буфера дає той
 * самий хеш, що й виділений з тим самим вмістом. Для перевірки, що оптимізація растеризатора не змінила вмісту. */
static const unsigned *pack_peek(const SSTile *t, unsigned *buf);
unsigned ss_hash(const SoftSurf *s, unsigned h) {
    static unsigned buf[TILE_PX];   /* стиснений тайл — сюди, а не на місце: вимір не має змінювати, скільки RAM зайнято */
    int k, i;
    for (k = 0; k < s->tx * s->ty; k++) {
        const SSTile *t = &s->tiles[k];
        const unsigned *px = t->packed ? pack_peek(t, buf) : t->px;
        for (i = 0; i < TILE_PX; i++) {
            unsigned c = px ? px[i] : t->fill;
            h = (h ^ (c & 255u)) * 16777619u; h = (h ^ ((c >> 8) & 255u)) * 16777619u;
            h = (h ^ ((c >> 16) & 255u)) * 16777619u; h = (h ^ (c >> 24)) * 16777619u;
        }
    }
    return h;
}

#endif

HM_TAIL void ss_recolor(SoftSurf *s, void (*fn)(int x, int y, int w, int h, unsigned *from, unsigned *to)) {
    int per = (int)(3.0f * s->scale + 0.5f), n = SS_TILE / per + 2, w = s->tx * SS_TILE / per + 2, tx, ty, i, j;   /* per — пікселів сховища
                                                                                                      на піксель кімнати: 2 або 3 */
    unsigned *from;
    if (s->fx || per < 1 || !(from = (unsigned *)malloc((size_t)(w * n) * 8u))) return;
    for (ty = 0; ty < s->ty; ty++) {
        fn(0, ty * SS_TILE / per, w, n, from, from + w * n);   /* цілий ряд: fn щоразу перебирає всі плитки кімнати */
        for (tx = 0; tx < s->tx; tx++) {
            SSTile *t = &s->tiles[ty * s->tx + tx];
            int x0 = tx * SS_TILE / per, y0 = ty * SS_TILE / per;
            unsigned *px = 0;
            if (t->packed && !ss_tile_unpack(t)) continue;
            if (!t->px && (t->fill >> 24) != 0x80u) continue;   /* порожній тайл */
            for (j = 0; j < SS_TILE; j++) {   /* відрізками по per пікселів, без ділення на кожен */
                const unsigned *f = from + ((ty * SS_TILE + j) / per - y0) * w + x0;
                int k = 0, end = per - tx * SS_TILE % per;
                for (i = 0; i < SS_TILE; i = end, end += per, k++) {
                    unsigned was = (f[k] & 0xFFFFFFu) | 0x80000000u, now = (f[k + w * n] & 0xFFFFFFu) | 0x80000000u;
                    int m;
                    if (end > SS_TILE) end = SS_TILE;
                    if (!(f[k] >> 24) || was == now) continue;
                    for (m = i; m < end; m++) {
                        if ((t->px ? t->px[j * SS_TILE + m] : t->fill) != was) continue;
                        if (!px && !(px = tile_writable(t))) goto next;
                        px[j * SS_TILE + m] = now;
                    }
                }
            }
        next:;
        }
    }
    free(from);
}

unsigned long ss_ram_used(void) { return s_used; }
unsigned long ss_ram_peak(void) { return s_peak; }
unsigned long ss_pixels_drawn(void) { return s_drawn; }
unsigned long ss_pixels_fast(void) { return s_fast; }
unsigned long ss_alloc_failures(void) { return s_fail; }

/* ---- знімок поверхні (sprite_create_from_surface, D-65; soft_surf.h) ---- */
typedef struct { unsigned fill; unsigned char *z; unsigned zlen; } SnapTile;   /* z == 0 — однорідний (fill) */
#define SNAP_CACHE 4
struct SSSnap {
    int lw, lh, sw, sh, tx, ty;
    float scale;
    SnapTile *t;
    unsigned long bytes;
    int cache_tile[SNAP_CACHE];       /* розпаковані тайли (вибірка на вимогу) */
    unsigned *cache_px[SNAP_CACHE];
    int cache_next;
};
static unsigned long s_snap_total;
static unsigned long s_snap_cache_bytes, s_snap_count, s_snap_cache_peak, s_snap_count_peak;   /* R1.9.3: розпакований кеш тайлів усіх знімків, кількість знімків */

static unsigned raw_pixel(const SoftSurf *s, int x, int y) {   /* сирий піксель сховища (альфа GS) */
    const SSTile *t = &s->tiles[(y >> SS_TILE_SHIFT) * s->tx + (x >> SS_TILE_SHIFT)];
    return t->px ? t->px[((y & (SS_TILE - 1)) << SS_TILE_SHIFT) | (x & (SS_TILE - 1))] : t->fill;
}

/* Швидкий стискач тайлів без втрат (pxlz: 32-бітні пікселі, RLE + рядок + хеш 2 пікселів).
 * Замінює zlib-1 у ss_snap_create (~505–564 мс на EE → одиниці мс) без залежності від zlib.
 * Формат: байт 0 == 0 → сирий тайл (TILE_BYTES); байт 0 == 1 → LZ4-потік токенів по 4-байтних пікселях. */
#define PXLZ_HBITS 11
#define PXLZ_HSIZE (1u << PXLZ_HBITS)
#define PXLZ_LONG 32u

static unsigned pxlz_hash(unsigned a, unsigned b) {
    return (((a * 2654435761u) ^ (b * 2246822519u)) >> (32 - PXLZ_HBITS)) & (PXLZ_HSIZE - 1u);
}

static unsigned char *pxlz_write_len(unsigned char *op, unsigned len) {
    while (len >= 255u) { *op++ = 255u; len -= 255u; }
    *op++ = (unsigned char)len;
    return op;
}

static unsigned pxlz_encode(const unsigned *src, unsigned char *dst, unsigned dst_cap, unsigned short *ht) {
    unsigned char *op = dst, *oend = dst + (dst_cap < TILE_BYTES ? dst_cap : TILE_BYTES);
    unsigned i = 0, anchor = 0;
    int pref = !(plat_gs_opt_off & 2097152u);
    memset(ht, 0, PXLZ_HSIZE * sizeof(unsigned short));
    if (oend - op < 2) goto raw;
    *op++ = 1;
    while (i + 1u < TILE_PX) {
        unsigned best_ml = 0, best_dist = 0;
        if (pref && i + 64u < TILE_PX) SS_PREF(src + i + 64u);
        if (i > 0u && src[i] == src[i - 1u] && src[i + 1u] == src[i - 1u]) {
            unsigned k = 2u;
            unsigned v = src[i - 1u];
            while (i + k < TILE_PX && src[i + k] == v) k++;
            best_ml = k;
            best_dist = 1u;
        }
        if (best_ml < 4u) {
            unsigned h = pxlz_hash(src[i], src[i + 1u]);
            unsigned ref = ht[h];
            ht[h] = (unsigned short)i;
            if (i >= (unsigned)SS_TILE && src[i - (unsigned)SS_TILE] == src[i] &&
                src[i - (unsigned)SS_TILE + 1u] == src[i + 1u]) {
                unsigned k = 2u;
                while (i + k < TILE_PX && src[i - (unsigned)SS_TILE + k] == src[i + k]) k++;
                if (k > best_ml) { best_ml = k; best_dist = (unsigned)SS_TILE; }
            }
            /* збіг з рядком вище вже довгий (збільшена підлога: кожен другий рядок — копія попереднього) — кандидат
             * за хешем не перевіряється (кадр входу в кімнату: друге порівняння того самого відрізка ≈ 4 % кадру).
             * Формат і розпаковані пікселі ті самі, змінюється лише вибір збігу. --opt-off 524288 — завжди обидва. */
            if (ref < i && (best_ml < PXLZ_LONG || (plat_gs_opt_off & 524288u)) && src[ref] == src[i] &&
                src[ref + 1u] == src[i + 1u]) {
                unsigned k = 2u;
                while (i + k < TILE_PX && src[ref + k] == src[i + k]) k++;
                if (k > best_ml) { best_ml = k; best_dist = i - ref; }
            }
        }
        if (best_ml < 2u) { i++; continue; }
        {
            unsigned lit = i - anchor;
            unsigned ml_code = best_ml - 2u;
            unsigned need = 3u + lit * 4u + (lit >= 15u ? 1u + (lit - 15u) / 255u : 0u)
                            + (ml_code >= 15u ? 1u + (ml_code - 15u) / 255u : 0u);
            if ((unsigned)(oend - op) <= need) goto raw;
            *op++ = (unsigned char)(((lit >= 15u ? 15u : lit) << 4) | (ml_code >= 15u ? 15u : ml_code));
            if (lit >= 15u) op = pxlz_write_len(op, lit - 15u);
            if (lit) { memcpy(op, &src[anchor], (size_t)lit * 4u); op += (size_t)lit * 4u; }
            *op++ = (unsigned char)(best_dist & 255u);
            *op++ = (unsigned char)(best_dist >> 8);
            if (ml_code >= 15u) op = pxlz_write_len(op, ml_code - 15u);
        }
        i += best_ml;
        anchor = i;
        if (i < TILE_PX) ht[pxlz_hash(src[i - 1u], src[i])] = (unsigned short)(i - 1u);
    }
    if (anchor < TILE_PX) {
        unsigned lit = TILE_PX - anchor;
        unsigned need = 1u + lit * 4u + (lit >= 15u ? 1u + (lit - 15u) / 255u : 0u);
        if ((unsigned)(oend - op) < need) goto raw;
        *op++ = (unsigned char)((lit >= 15u ? 15u : lit) << 4);
        if (lit >= 15u) op = pxlz_write_len(op, lit - 15u);
        memcpy(op, &src[anchor], (size_t)lit * 4u);
        op += (size_t)lit * 4u;
    }
    return (unsigned)(op - dst);
raw:
    if (dst_cap <= TILE_BYTES) return 0;   /* ss_pack_cold: не варте стискання */
    dst[0] = 0;
    memcpy(dst + 1, src, TILE_BYTES);
    return TILE_BYTES + 1u;
}

static int pxlz_decode(const unsigned char *src, unsigned slen, unsigned *dst) {
    const unsigned char *ip, *iend;
    unsigned *op = dst, *oend = dst + TILE_PX;
    if (!slen) return 0;
    if (src[0] == 0) {
        if (slen != TILE_BYTES + 1u) return 0;
        memcpy(dst, src + 1, TILE_BYTES);
        return 1;
    }
    if (src[0] != 1) return 0;
    ip = src + 1;
    iend = src + slen;
    while (ip < iend) {
        unsigned tok = *ip++;
        unsigned lit = tok >> 4;
        unsigned dist, ml, k;
        if (lit == 15u) {
            unsigned s;
            do {
                if (ip >= iend || lit > TILE_PX) return 0;
                s = *ip++;
                lit += s;
            } while (s == 255u);
        }
        if (lit > (unsigned)(oend - op) || (size_t)(iend - ip) < (size_t)lit * 4u) return 0;
        if (lit) {
            memcpy(op, ip, (size_t)lit * 4u);
            ip += (size_t)lit * 4u;
            op += lit;
        }
        if (op == oend) break;
        if ((size_t)(iend - ip) < 2u) return 0;
        dist = (unsigned)ip[0] | ((unsigned)ip[1] << 8);
        ip += 2;
        if (dist == 0u || dist > (unsigned)(op - dst)) return 0;
        ml = (tok & 15u) + 2u;
        if ((tok & 15u) == 15u) {
            unsigned s;
            do {
                if (ip >= iend || ml > TILE_PX) return 0;
                s = *ip++;
                ml += s;
            } while (s == 255u);
        }
        if (ml > (unsigned)(oend - op)) return 0;
        {
            /* джерело — вказівником: unsigned k − dist загорнувся б (на 64-біт ПК — читання за межами буфера);
             * копіювання поелементно вперед, бо збіг може перекриватися з виходом (dist < ml, RLE з dist = 1) */
            const unsigned *mp = op - dist;
            for (k = 0; k < ml; k++) op[k] = mp[k];
        }
        op += ml;
    }
    return op == oend && ip == iend;
}

/* ---- холодні тайли, стиснені в купі (ss_pack_cold; soft_surf.h) ----
 * Буфери сталі (28 КБ): за нестачі RAM виділяти нічим. Тайл, що стискається гірше ніж до PACK_CAP, лишається як є. Не чіпаються
 * тайли, вжиті в поточному кадрі (растеризатор тримає вказівники на їхні рядки), і ті, що їх ще читає DMA. */
#define PACK_MAX 1024
#define PACK_CAP (24u * 1024u)
typedef struct { unsigned char *z; unsigned zlen; int pg; } PackedTile;   /* pg: 0 — купа, інакше сторінка pg − 1 */
static PackedTile s_pk[PACK_MAX] HM_BSS_TAIL = { { 0, 0, 0 } };
/* Копія лягає у вільне місце всередині купи (ra_malloc_inside), а немає — у сторінку: нею стає сам стиснений тайл, і далі туди влазить ще
 * кілька копій. Раніше копію брав malloc: коли купі нікуди рости, він повертав 0, і стискання спинялось саме тоді, коли потрібне
 * (rmEurogamer, 2026-12-22: 34 відмови, діри в підлозі, купі лишався 1 КБ). Сторінка звільняється, коли в ній не лишилось копій. */
#define PACK_PAGES 64
typedef struct { unsigned char *base; unsigned used; int live; } PackPage;
static PackPage s_pg[PACK_PAGES] HM_BSS_TAIL = { { 0, 0, 0 } };
static unsigned char s_pk_buf[PACK_CAP] HM_BSS_TAIL = { 0 };
static unsigned short s_pk_ht[PXLZ_HSIZE] HM_BSS_TAIL = { 0 };
static unsigned s_pk_n HM_BSS_TAIL = 0;
static unsigned long s_pk_bytes HM_BSS_TAIL = 0, s_pk_packs HM_BSS_TAIL = 0, s_pk_unpacks HM_BSS_TAIL = 0;

static HM_TAIL void pack_drop(SSTile *t) {
    PackedTile *k = &s_pk[t->fill & 0xFFFFFFu];
    s_pk_bytes -= k->zlen;
    s_pk_n--;
    if (k->pg) {
        PackPage *g = &s_pg[k->pg - 1];
        if (--g->live == 0) { tile_raw_free((unsigned *)g->base); s_used -= TILE_BYTES; g->base = 0; }
    } else free(k->z);
    k->z = 0;
    t->packed = 0;
}
/* Місце для копії zl байтів у сторінках; нова сторінка — сам тайл t (його вміст уже в s_pk_buf): тоді t->px = 0 */
static HM_TAIL unsigned char *page_put(SSTile *t, unsigned zl, int *pg) {
    unsigned n = (zl + 15u) & ~15u;
    int i, e = -1;
    for (i = 0; i < PACK_PAGES; i++) {
        if (!s_pg[i].base) { if (e < 0) e = i; }
        else if (s_pg[i].used + n <= TILE_BYTES) break;
    }
    if (i == PACK_PAGES) {
        if (e < 0) return 0;
        i = e;
        s_pg[i].base = (unsigned char *)t->px;
        s_pg[i].used = 0;
        s_pg[i].live = 0;
        t->px = 0;
    }
    s_pg[i].used += n;
    s_pg[i].live++;
    *pg = i + 1;
    return s_pg[i].base + s_pg[i].used - n;
}
/* Ущільнення (ss_compact): сторінка на найнижчому місці — на вільне вище */
static HM_TAIL int page_compact(void) {
    int i, k;
    for (i = 0; i < PACK_PAGES; i++) {
        unsigned char *old = s_pg[i].base, *p;
        if (!old || !ra_tile_lowest_movable((unsigned *)old)) continue;
        p = (unsigned char *)tile_raw_alloc();
        if (!p) return 0;
        memcpy(p, old, s_pg[i].used);
        tile_raw_free((unsigned *)old);
        s_pg[i].base = p;
        for (k = 0; k < PACK_MAX; k++) if (s_pk[k].z && s_pk[k].pg == i + 1) s_pk[k].z = p + (s_pk[k].z - old);
        return 1;
    }
    return 0;
}
#if defined(HM_DEBUG) || !defined(_EE)
static const unsigned *pack_peek(const SSTile *t, unsigned *buf) {
    const PackedTile *k = &s_pk[t->fill & 0xFFFFFFu];
    return pxlz_decode(k->z, k->zlen, buf) ? buf : 0;
}
#endif
HM_TAIL int ss_tile_unpack(SSTile *t) {
    PackedTile *k = &s_pk[t->fill & 0xFFFFFFu];
    unsigned *p = tile_alloc();
    if (!p) return 0;
    if (!pxlz_decode(k->z, k->zlen, p)) printf("[gs] packed tile: corrupt\n");   /* не трапляється: дані свої */
    pack_drop(t);
    t->px = p;
    t->sync_ok = 0;
    t->dma_batch = 0;
    t->dma_frame = s_frame;
    s_pk_unpacks++;
    return 1;
}
static HM_TAIL int pack_cold(long idle, int in_malloc) {
    for (;;) {
        SoftSurf *s;
        SSTile *best = 0;
        unsigned char *z;
        unsigned zl;
        int k, slot, pg = 0;
        for (s = s_all; s; s = s->next)
            for (k = 0; k < s->tx * s->ty && s != s_pack_keep; k++) {
                SSTile *t = &s->tiles[k];
                if (t->px && t->dma_frame + idle <= s_frame && t->dma_batch < s_waited &&
                    (!best || t->dma_frame < best->dma_frame)) best = t;
            }
        if (!best) return 0;
        for (slot = 0; slot < PACK_MAX && s_pk[slot].z; slot++) ;
        if (slot == PACK_MAX) return 0;
        zl = pxlz_encode(best->px, s_pk_buf, PACK_CAP, s_pk_ht);
        if (!zl) {   /* не стискається — наступна спроба не раніше, ніж знову охолоне */
            best->dma_frame = s_frame + 1;
            continue;
        }
        z = in_malloc ? 0 : (unsigned char *)ra_malloc_inside(zl);
        if (!z) z = page_put(best, zl, &pg);
        if (!z) return 0;
        memcpy(z, s_pk_buf, zl);
        s_pk[slot].z = z; s_pk[slot].zlen = zl; s_pk[slot].pg = pg;
        s_pk_bytes += zl; s_pk_n++; s_pk_packs++;
        if (best->px) { tile_raw_free(best->px); s_used -= TILE_BYTES; }   /* інакше тайл став сторінкою */
        best->px = 0;
        best->packed = 1;
        best->fill = 0xFF000000u | (unsigned)slot;
        return 1;
    }
}
HM_TAIL int ss_pack_cold(long idle) { return pack_cold(idle, 0); }
HM_TAIL int ss_pack_for_heap(void) { return pack_cold(1, 1); }
HM_TAIL void ss_pack_stats(unsigned *n, unsigned *kb, unsigned long *packs, unsigned long *unpacks) {
    *n = s_pk_n; *kb = (unsigned)(s_pk_bytes / 1024ul); *packs = s_pk_packs; *unpacks = s_pk_unpacks;
}

/* Пам'ять знімка: коли купі нікуди рости, стиснути холодні тайли інших поверхонь (malloc сам ущільнить решту — brk_reclaim) і
 * повторити. Без цього кімната, з якої вийшли за нестачі RAM, лишалась без знімка підлоги (play15, rmBossClubFloor3: забракло
 * 64 КБ). Стискати можна й тайли цього кадру, і самої поверхні: під час виклику ніхто не тримає вказівника на їхні пікселі. */
static HM_TAIL void *snap_malloc(size_t n) {
    void *p = malloc(n);
    while (!p && ss_pack_cold(0)) p = malloc(n);
    return p;
}
SSSnap *ss_snap_create(const SoftSurf *s, int colorkey) {
    SSSnap *p = (SSSnap *)calloc(1, sizeof(SSSnap));
    unsigned *buf = 0, *pb = 0, key = 0;   /* pb — розпакований стиснений тайл */
    unsigned char *zb = 0;
    unsigned short *ht = 0;
    unsigned zcap = TILE_BYTES + 256u;
    int k, n, ky;
#ifdef SS_SNAP_CHECK
    int nhit = 0;   /* тайли, де ключ змінює пікселі (копія в buf) */
#endif
    if (!p) { gm_alloc_fail("surface snapshot", (unsigned long)sizeof(SSSnap)); return 0; }
    p->lw = s->lw; p->lh = s->lh; p->scale = s->scale; p->sw = s->sw; p->sh = s->sh; p->tx = s->tx; p->ty = s->ty;
    n = s->tx * s->ty;
    p->t = (SnapTile *)calloc((size_t)n, sizeof(SnapTile));
    if (colorkey) buf = (unsigned *)snap_malloc(TILE_BYTES);
    zb = (unsigned char *)snap_malloc(zcap);
    ht = (unsigned short *)snap_malloc(PXLZ_HSIZE * sizeof(unsigned short));
    for (k = 0; k < SNAP_CACHE; k++) p->cache_tile[k] = -1;
    if (!p->t || (colorkey && !buf) || !zb || !ht) goto fail;
    /* ключ — RGB пікселя сховища, у який потрапляє логічний (0, lh − 1) */
    ky = (int)((float)(s->lh - 1) * s->scale);
    if (ky >= s->sh) ky = s->sh - 1;
    if (ky < 0) ky = 0;
    k = (ky >> SS_TILE_SHIFT) * s->tx;
    if (s->tiles[k].packed && !ss_tile_unpack(&s->tiles[k])) goto fail;
    key = raw_pixel(s, 0, ky) & 0x00FFFFFFu;
    for (k = 0; k < n; k++) {
        const SSTile *t = &s->tiles[k];
        SnapTile *o = &p->t[k];
        const unsigned *tp = t->px;
        const PackedTile *pk = 0;
        if (t->packed) {   /* не на місці: усієї підлоги найбільших кімнат розпакованою RAM не вміщує (play17, пауза в rmEurogamer) */
            if (!pb && !(pb = (unsigned *)snap_malloc(TILE_BYTES))) goto fail;
            pk = &s_pk[t->fill & 0xFFFFFFu];
            if (!pxlz_decode(pk->z, pk->zlen, pb)) goto fail;
            tp = pb;
        }
        if (!tp) {
            o->fill = (colorkey && (t->fill & 0x00FFFFFFu) == key) ? (t->fill & 0x00FFFFFFu) : t->fill;
            continue;
        }
        {
            const unsigned *src_px;
            unsigned first = 0, zl;
            int same = 1, i, raw = 0;
            if (colorkey && !(plat_gs_opt_off & 262144u)) {
                /* Ключ змінює лише пікселі з RGB ключа й альфою ≠ 0. Якщо таких у тайлі немає (звичайно: ключ — колір
                 * очищення з альфою 0), знімок = сирі пікселі без копії в buf (кадр входу в кімнату: копія 64 КБ на
                 * тайл ≈ 20 % кадру); однорідність — за сирими пікселями (без змін вони ті самі). Інакше — копія, як
                 * була. --opt-off 262144 — завжди копія. */
                unsigned f0 = tp[0], diff = 0u, hit = 0u;
                for (i = 0; i < (int)TILE_PX; i += 16) {   /* 16 пікселів — рядок кешу EE (64 байти) */
                    const unsigned *q = tp + i;
                    int j;
                    if (i + 64 < (int)TILE_PX && !(plat_gs_opt_off & 2097152u)) SS_PREF(q + 64);
                    for (j = 0; j < 16; j++) {
                        unsigned v = q[j];
                        diff |= v ^ f0;
                        hit |= (((v ^ key) << 8) == 0u) & ((v >> 24) != 0u);
                    }
                }
                if (!hit) { raw = 1; first = f0; same = !diff; src_px = tp; }
#ifdef SS_SNAP_CHECK
                else nhit++;
#endif
            }
            if (raw) {
                /* src_px, first, same — вище */
            } else if (colorkey) {
                for (i = 0; i < (int)TILE_PX; i++) {
                    unsigned v = tp[i];
                    if ((v & 0x00FFFFFFu) == key) v &= 0x00FFFFFFu;
                    buf[i] = v;
                    if (i == 0) first = v;
                    else if (v != first) same = 0;
                }
                src_px = buf;
            } else {
                first = tp[0];
                for (i = 1; i < (int)TILE_PX; i++) {
                    if (tp[i] != first) { same = 0; break; }
                }
                src_px = tp;
            }
            if (same) { o->fill = first; continue; }
            if (src_px != pb) pk = 0;   /* ключ змінив пікселі — стискати знову */
            zl = pk ? pk->zlen : pxlz_encode(src_px, zb, zcap, ht);
            o->z = (unsigned char *)snap_malloc(zl);   /* може стиснути й тайли самої s: src_px уже не потрібен */
            if (!o->z) goto fail;
            memcpy(o->z, pk ? pk->z : zb, zl);
            o->zlen = zl;
            p->bytes += zl;
        }
    }
    p->bytes += sizeof(SSSnap) + sizeof(SnapTile) * (size_t)n;
    s_snap_total += p->bytes;
    if (++s_snap_count > s_snap_count_peak) s_snap_count_peak = s_snap_count;
#ifdef SS_SNAP_CHECK
    /* Самоперевірка (збірка hm_gssim з -DSS_SNAP_CHECK): кожен піксель знімка (розпакований тайл або fill) = піксель
     * поверхні після колірного ключа; хеш вмісту не залежить від кодування — для порівняння збірок. */
    {
        unsigned *dec = (unsigned *)malloc(TILE_BYTES), h = 2166136261u;
        int bad = 0, i;
        for (k = 0; k < n && dec; k++) {
            const SSTile *t = &s->tiles[k];
            const SnapTile *o = &p->t[k];
            if (t->packed && !ss_tile_unpack(&s->tiles[k])) continue;
            if (o->z && !pxlz_decode(o->z, o->zlen, dec)) { bad++; continue; }
            for (i = 0; i < (int)TILE_PX; i++) {
                unsigned v = t->px ? t->px[i] : t->fill, w = o->z ? dec[i] : o->fill;
                if (colorkey && (v & 0x00FFFFFFu) == key) v &= 0x00FFFFFFu;
                if (w != v) { bad++; break; }
                h = (h ^ w) * 16777619u;
            }
        }
        printf("[snapcheck] %dx%d tiles=%d bad=%d h=%08x hit=%d bytes=%lu\n", s->sw, s->sh, n, bad, h, nhit, p->bytes);
        free(dec);
    }
#endif
    free(buf);
    free(pb);
    free(zb);
    free(ht);
    return p;
fail:   /* сюди — лише з відмов розподілу */
    gm_alloc_fail("surface snapshot", (unsigned long)zcap);
    free(buf);
    free(pb);
    free(zb);
    free(ht);
    if (p->t) for (k = 0; k < n; k++) free(p->t[k].z);
    free(p->t);
    free(p);
    return 0;
}

void ss_snap_free(SSSnap *p) {
    int k;
    if (!p) return;
    for (k = 0; k < p->tx * p->ty; k++) free(p->t[k].z);
    for (k = 0; k < SNAP_CACHE; k++) if (p->cache_px[k]) { s_snap_cache_bytes -= TILE_BYTES; tile_raw_free(p->cache_px[k]); }
    s_snap_total -= p->bytes;
    s_snap_count--;
    free(p->t);
    free(p);
}
void ss_snap_size(const SSSnap *p, int *lw, int *lh) { *lw = p->lw; *lh = p->lh; }
unsigned long ss_snap_bytes(const SSSnap *p) { return p ? p->bytes : 0; }
unsigned long ss_snap_total_bytes(void) { return s_snap_total; }
unsigned long ss_snap_cache_bytes(void) { return s_snap_cache_bytes; }
unsigned long ss_snap_count(void) { return s_snap_count; }
unsigned long ss_snap_cache_peak(void) { return s_snap_cache_peak; }
unsigned long ss_snap_count_peak(void) { return s_snap_count_peak; }

static const unsigned *snap_tile_px(SSSnap *p, int k) {
    int i;
    for (i = 0; i < SNAP_CACHE; i++) if (p->cache_tile[i] == k) return p->cache_px[i];
    i = p->cache_next;
    p->cache_next = (p->cache_next + 1) % SNAP_CACHE;
    if (!p->cache_px[i]) {
        p->cache_px[i] = tile_raw_alloc();
        while (!p->cache_px[i] && ss_oom_hook && ss_oom_hook()) p->cache_px[i] = tile_raw_alloc();
        if (!p->cache_px[i]) { gm_alloc_fail("snapshot tile cache", (unsigned long)TILE_BYTES); return 0; }
        if ((s_snap_cache_bytes += TILE_BYTES) > s_snap_cache_peak) s_snap_cache_peak = s_snap_cache_bytes;
    }
    p->cache_tile[i] = -1;
    if (!pxlz_decode(p->t[k].z, p->t[k].zlen, p->cache_px[i]))
        return 0;
    p->cache_tile[i] = k;
    return p->cache_px[i];
}
/* Те саме, що ss_pixel для поверхні, з якої зроблено знімок: обрізання координат, альфа GS → 0..255. */
static unsigned fetch_snap(const SSampler *sm, int x, int y) {
    SSSnap *p = (SSSnap *)sm->src;
    const SnapTile *t;
    const unsigned *px;
    int k;
    if (x < 0) x = 0; else if (x >= p->sw) x = p->sw - 1;
    if (y < 0) y = 0; else if (y >= p->sh) y = p->sh - 1;
    k = (y >> SS_TILE_SHIFT) * p->tx + (x >> SS_TILE_SHIFT);
    t = &p->t[k];
    if (!t->z) return to_true(t->fill);
    px = snap_tile_px(p, k);
    if (!px) return 0;   /* немає пам'яті на розпакування — прозорий тексель */
    return to_true(px[((y & (SS_TILE - 1)) << SS_TILE_SHIFT) | (x & (SS_TILE - 1))]);
}
void ss_snap_sampler(SSSnap *p, SSampler *out) {
    out->fetch = fetch_snap;
    out->src = p;
    out->uscale = p->scale;
    out->kind = 0;
}

/* Знімок такого самого розміру, намальований у (0, 0) білим, альфа 1, bm_normal (scrSurfaceTiles після паузи чи повернення з поверху):
 * тайл знімка → той самий тайл цілі ядром rect_blit, вибірка — цілими координатами. Загальний шлях читав кожен тексель через fetch_snap
 * (EE: rmEurogamer — 1.9 с, звичайні рівні — 0.5…0.77 с на повернення з паузи). Поверхня-посередник тримає один розпакований тайл.
 * 1 — намальовано, 0 — не той випадок. */
HM_TAIL int ss_snap_draw_same(SoftSurf *s, const SSSnap *p) {
    SoftSurf *w;
    SSampler sm;
    int tx[SS_TILE], k, i, cur = -1;
    if (ss_blit_off || p->sw != s->sw || p->sh != s->sh || p->scale != s->scale || !(w = ss_create(p->lw, p->lh, p->scale))) return 0;
    ss_sampler(w, &sm);
    sm.uscale = 1.0f;
    for (k = 0; k < p->tx * p->ty; k++) {
        const SnapTile *t = &p->t[k];
        int x0 = k % p->tx * SS_TILE, y0 = k / p->tx * SS_TILE, x1 = x0 + SS_TILE, y1 = y0 + SS_TILE;
        if (!t->z) {
            if ((t->fill >> 24) == 0u) continue;
            w->tiles[k].fill = t->fill;
        } else {
            unsigned *px = 0;
            if (cur >= 0) { px = w->tiles[cur].px; w->tiles[cur].px = 0; cur = -1; }
            s_pack_idle = 0;   /* вказівників на тайли тут ніхто не тримає */
            if (!px) px = tile_alloc();
            s_pack_idle = 1;
            if (!px) continue;   /* немає пам'яті — тайла не видно, як і в загальному шляху */
            w->tiles[k].px = px;
            w->tiles[k].dma_frame = s_frame;
            cur = k;
            if (!pxlz_decode(t->z, t->zlen, px)) continue;
        }
        if (x1 > s->sw) x1 = s->sw;
        if (y1 > s->sh) y1 = s->sh;
        for (i = 0; i < x1 - x0; i++) tx[i] = x0 + i;
        rect_blit(s, &sm, tx, x0, y0, x1, y1, 0.0f, 0.0f, 1.0f);
    }
    ss_free(w);
    return 1;
}
SoftSurf *ss_snap_expand(const SSSnap *p) {
    SoftSurf *s = ss_create(p->lw, p->lh, p->scale);
    int k;
    if (!s) return 0;
    for (k = 0; k < p->tx * p->ty; k++) {
        if (!p->t[k].z) { s->tiles[k].fill = p->t[k].fill; continue; }
        {
            s->tiles[k].px = tile_alloc();
            if (!s->tiles[k].px || !pxlz_decode(p->t[k].z, p->t[k].zlen, s->tiles[k].px)) {
                ss_free(s);
                return 0;
            }
        }
    }
    return s;
}
