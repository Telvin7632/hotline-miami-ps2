/*
 * plat_gs.c — графічна платформа PS2: gm_platform.h поверх gsKit (черга ONESHOT, пакети A+D).
 *
 * Що де:
 *  - текстури гри: texstore.c (T8 + CLUT / CT32 у RAM) → власний менеджер VRAM (кільце з
 *    витісненням найстаріших) → завантаження в черзі кадру (gsKit_texture_send_inline, DMA REF);
 *  - перетворення view/проєкції — на EE (GS не має матриць), формули ті самі, що в plat_gl.c;
 *  - змішування GM → регістр ALPHA GS (A−B)·C+D; фактори з кольором джерела (bm_subtract,
 *    bm_max, bm_src_color) — проходи з маскою каналу кадру (FBMSK), де альфа джерела = канал
 *    кольору джерела (для текстур T8 — варіант CLUT); результат точний до 7 біт альфи GS;
 *  - d3d_set_fog → туман GS (FGE, FOG = 0, FOGCOL);
 *  - поверхні: малі — рендер-цілі GS у VRAM (CT32), великі (room×3) — програмні тайли в RAM
 *    (soft_surf.c, рішення 7.2 (б)).
 *
 * Пам'ять EE, на яку посилається черга кадру, живе до наступного plat_frame_begin (dmaKit_wait_fast).
 */
#include <tamtypes.h>
#include <kernel.h>
#include <limits.h>
#include <malloc.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "alloc_log.h"
#include <gsKit.h>
#include <gsInline.h>
#include <dmaKit.h>

#include "gm_platform.h"
#include "rt.h"
#include "plat_ps2.h"
#include "soft_surf.h"
#include "soft_fx.h"
#include "blobz.h"
#include "ram_split.h"
#include "texstore.h"

#define ALPHA_REG(A, B, C, D, FIX) (((u64)(A)) | ((u64)(B) << 2) | ((u64)(C) << 4) | ((u64)(D) << 6) | ((u64)(FIX) << 32))
/* Операнди ALPHA: A, B, D — 0 Cs, 1 Cd, 2 нуль; C — 0 As, 1 Ad, 2 FIX */
enum { AB_CS = 0, AB_CD = 1, AB_ZERO = 2, C_AS = 0, C_AD = 1, C_FIX = 2 };

static GSGLOBAL *s_gs;
static long s_pf;              /* лічильник кадрів платформи */
static long s_pin_pf;          /* мінімальний кадр ресурсів, ще закріплених у DMA (s_pf - 1, якщо Step писав у чергу) */
static PlatGsStats s_st;
static unsigned long s_up_total;   /* байтів передач у GS з початку роботи (для відправлення частинами) */
static int s_owed;   /* кінець кадру не відправлено: GS ще малював частину (див. plat_frame_end) */

static void once(const char *what, int *seen) {
    if (!*seen) { *seen = 1; printf("[gs] unsupported: %s\n", what); }
}

/* =================================================================== пакети A+D */
/* Без GSKIT_DEBUG gsKit не перевіряє межі пулу черги: перевіряємо самі. Пулу кадру бракує — черга
 * виконується посеред кадру (як у lose_idle_soft): GS виконує вже записані команди, EE чекає кінця DMA й
 * пише далі в порожній пул. Відкидати команди не можна: відкинуте завантаження лишало слот VRAM «валідним»
 * зі сміттям назавжди (кадр входу в квартиру: ~1350 відкинутих команд → зниклі диван, столик, піца, значок ×).
 * Відкидання (queue_drops) лишилося тільки для запиту, більшого за весь порожній пул. */
static u64 s_scratch[2 * 4096] __attribute__((aligned(64)));
static void pend_flush(void);   /* відкладений пакет об'єднаних викликів (див. draw_pv) */
static unsigned long s_queue_drops, s_queue_flushes;
static unsigned long s_abin_skips, s_abin_rebuilds, s_cb_draws;   /* бінарні пакети / відновлення P (p_batch_prep) */
static void dma_wait_all(void) { dmaKit_wait_fast(); }
/* Канал GIF ще передає (STR у D2_CHCR). hm_gssim (DMA синхронний): plat_gs_cow_test = 1 — завжди «зайнятий», щоб
 * звірка кадрів перевіряла гілку з копією тайла. --opt-off 16 — завжди «вільний» (колишня поведінка: очікування). */
int plat_gs_cow_test;
static int dma_busy(void) {
    if (plat_gs_opt_off & 16u) return 0;
#ifdef _EE
    return (*(volatile u32 *)0x1000A000 & 0x100u) != 0;
#else
    return plat_gs_cow_test;
#endif
}
/* Розклад однієї події GML (налагодження: main_ps2.c --sample-ev вмикає plat_gs_focus на час події): такти й PCR1
 * за ділянками платформи; читає plat_gs_focus_take. Без фокуса — лише перевірка прапорця. */
int plat_gs_focus;
#if (defined(HM_DEBUG) && !defined(HM_NO_PROF)) || !defined(_EE)   /* release: ні фокуса, ні лічильників PCR у коді малювання (HM_NO_PROF — так само в DEBUG, для виміру) */
#define PLAT_PROF 1
#endif
static unsigned long s_fc_cyc[PLAT_FOCUS_N], s_fc_pc1[PLAT_FOCUS_N], s_fc_n[PLAT_FOCUS_N];
/* Лічильники подій EE (PCR0 / PCR1, налаштовує perfctr.c за --pcr): поточні значення; на ПК — 0 */
static void pcr_now(unsigned *c0, unsigned *c1) {
#if defined(_EE) && defined(PLAT_PROF)
    unsigned a, b;
    __asm__ volatile("mfpc %0, 0\n\tmfpc %1, 1" : "=r"(a), "=r"(b));
    *c0 = a; *c1 = b;
#else
    *c0 = *c1 = 0;
#endif
}
#ifndef PLAT_PROF
#define FOCUS_BEGIN_VAR(pfx) (void)0
#define FOCUS_END_VAR(pfx, i) (void)0
#else
#define FOCUS_BEGIN_VAR(pfx) unsigned pfx##_t0 = 0, pfx##_p0 = 0, pfx##_px = 0; \
    if (plat_gs_focus) { pfx##_t0 = plat_cycles(); pcr_now(&pfx##_px, &pfx##_p0); }
#define FOCUS_END_VAR(pfx, i) do { if (plat_gs_focus) { unsigned a_, b_; pcr_now(&a_, &b_); \
        s_fc_cyc[i] += plat_cycles() - pfx##_t0; s_fc_pc1[i] += b_ - pfx##_p0; s_fc_n[i]++; } (void)pfx##_px; } while (0)
#endif
#define FOCUS_BEGIN() FOCUS_BEGIN_VAR(fc)
#define FOCUS_END(i) FOCUS_END_VAR(fc, i)
void plat_gs_focus_add(int i, unsigned cyc, unsigned pc1) { s_fc_cyc[i] += cyc; s_fc_pc1[i] += pc1; s_fc_n[i]++; }
void plat_gs_focus_take(unsigned long cyc[PLAT_FOCUS_N], unsigned long pc1[PLAT_FOCUS_N], unsigned long n[PLAT_FOCUS_N]) {
    int i;
    for (i = 0; i < PLAT_FOCUS_N; i++) { cyc[i] = s_fc_cyc[i]; pc1[i] = s_fc_pc1[i]; n[i] = s_fc_n[i]; s_fc_cyc[i] = s_fc_pc1[i] = s_fc_n[i] = 0; }
}
static unsigned clock_fn(void) { return plat_cycles(); }
static int queue_has_data(void) {
    GSQUEUE *q = s_gs->CurQueue;
#ifdef _EE
    return q->tag_size != 0 || (u8 *)q->pool_cur > (u8 *)q->pool[q->dbuf] + 16;
#else
    return (u8 *)q->pool_cur > (u8 *)q->pool[q->dbuf];
#endif
}
/* На EE gsKit_queue_exec мовчки виходить при tag_size == 0, навіть якщо в пулі вже є DMA_REF / upload_rows /
 * GS_CLUT_TEXTURE (_gsKit_heap_alloc_dma скидає tag_size = 0). Дописуємо 1-регістровий TEXFLUSH, щоб черга
 * виконалася гарантовано. */
static void queue_exec_shown(GSGLOBAL *gs);   /* gsKit_queue_exec після показу відкладеного кадру (конвеєр кадрів, біля pace) */
static void gs_queue_exec_safe(void) {
#ifdef _EE
    GSQUEUE *q = s_gs->CurQueue;
    /* Порожня черга: gsKit_queue_exec не надішле нічого (і FINISH теж), але безумовно скине FirstFrame = 0
     * (дизасемблер gsKit_queue_exec: sb zero,50(gsGlobal)), і наступне виконання вічно чекатиме CSR.FINISH
     * (gsKit_queue_exec_real: цикл на *GS_CSR & 2 при FirstFrame == 0). Аудит 2026-12-16, P0.3. */
    if (!queue_has_data()) return;
    if (q->tag_size == 0 && (u8 *)q->pool_cur > (u8 *)q->pool[q->dbuf] + 16 &&
        (u8 *)q->pool_cur + 64 < (u8 *)q->pool_max[q->dbuf]) {
        u64 *p = (u64 *)gsKit_heap_alloc(s_gs, 1, 16, GIF_AD);
        p[0] = GIF_TAG_AD(1);
        p[1] = GIF_AD;
        p[2] = 0;
        p[3] = GS_TEXFLUSH;
    }
#endif
    queue_exec_shown(s_gs);
}
static int queue_room(unsigned bytes) {
    GSQUEUE *q = s_gs->CurQueue;
    unsigned long used;
    if ((u8 *)q->pool_cur + bytes + 1024 < (u8 *)q->pool_max[q->dbuf]) return 1;
    if ((u8 *)q->pool[q->dbuf] + bytes + 1024 >= (u8 *)q->pool_max[q->dbuf]) return 0;
    used = (unsigned long)((u8 *)q->pool_cur - (u8 *)q->pool[q->dbuf]);
    if (used > s_st.queue_peak) s_st.queue_peak = used;
    gs_queue_exec_safe();
    ss_queue_kicked();
    s_owed = 0;
    dmaKit_wait_fast();
    s_pin_pf = s_pf;
    tex_set_pin_from(s_pin_pf);
    s_queue_flushes++;
    q = s_gs->CurQueue;
    return (u8 *)q->pool_cur + bytes + 1024 < (u8 *)q->pool_max[q->dbuf];
}
static u64 *ad_begin(int n) {
    u64 *p;
    if (n + 1 > 4096 || !queue_room((unsigned)(n + 1) * 16u)) { s_queue_drops++; return s_scratch; }
    p = (u64 *)gsKit_heap_alloc(s_gs, n, n * 16, GIF_AD);
    *p++ = GIF_TAG_AD(n);
    *p++ = GIF_AD;
    return p;
}
#define AD(p, reg, val) do { *(p)++ = (u64)(val); *(p)++ = (u64)(reg); } while (0)

/* =================================================================== VRAM */
#define VBLK 256u
typedef struct GsSlot {
    unsigned addr, bytes;
    int valid;
    unsigned gen;               /* для тайлів: gen тайла на момент завантаження */
    unsigned pin;               /* == s_pin_id: потрібен поточному примітиву, витісняти не можна */
    int tc;                     /* тайл: номер слоту кешу тайлів + 1 (0 — смуга / немає) */
    int sticky;                 /* шматок надвеликої текстури, який кільце оминає, поки текстуру малюють (sticky_live) */
    long used_pf;               /* s_pf останньої прив'язки (шматки текстур) */
} GsSlot;
static unsigned s_pin_id = 1;   /* новий ідентифікатор — на кожну групу прив'язок одного примітива */
static GsSlot **s_owner;        /* власник кожного 256-байтового блоку пулу */
static unsigned s_pool_lo, s_pool_hi, s_rt_lo, s_ring;
/* Смуга VRAM для тайлів програмних поверхонь: STREAM_N слотів на початку пулу, по колу. Видима підлога
 * (десятки тайлів по 64 КБ) у VRAM резидентною не вміщується; раніше тайли йшли через спільне кільце й щокадру
 * витісняли текстури спрайтів (кімната сну, квартира: ~3.6 МБ завантажень на кадр, прив'язка ~7 мс). Тепер
 * тайли ходять лише по смузі (GS виконує завантаження й малювання по черзі — перезапис слоту після малювання
 * попереднього тайла безпечний), а кільце текстур — вище, з s_tex_lo. */
#define STREAM_N 2
static unsigned s_tex_lo;
static GsSlot *s_stream_owner[STREAM_N];
static int s_stream_next;

typedef struct { unsigned addr, bytes; int used; } RtRegion;
#define MAX_RT 16
static RtRegion s_rt[MAX_RT];

static void vram_evict_range(unsigned lo, unsigned hi) {
    unsigned b;
    for (b = (lo - s_pool_lo) / VBLK; b < (hi - s_pool_lo) / VBLK; b++) {
        GsSlot *o = s_owner[b];
        if (o) {
            unsigned k, b0 = (o->addr - s_pool_lo) / VBLK, nb = o->bytes / VBLK;
            for (k = 0; k < nb; k++) s_owner[b0 + k] = 0;
            o->valid = 0;
            s_st.vram_evictions++;
        }
    }
}
/* Липкий шматок ще потрібен: текстуру прив'язували в цьому або попередньому кадрі. Інакше (текстуру більше не
 * малюють) кільце витісняє його як звичайний — VRAM не губиться на решту гри. --opt-off 32768 — липкості немає. */
static int s_sticky_off;   /* 1 — кільце зараз ігнорує липкість (запасна спроба vram_alloc_tex) */
static int sticky_live(const GsSlot *o) {
    return o->sticky && !s_sticky_off && o->used_pf + 1 >= s_pf && !(plat_gs_opt_off & 32768u);
}
/* Перший слот у діапазоні, який кільце мусить оминути (закріплений поточним примітивом або живий липкий), або NULL */
static GsSlot *pinned_in(unsigned lo, unsigned hi) {
    unsigned b;
    for (b = (lo - s_pool_lo) / VBLK; b < (hi - s_pool_lo) / VBLK; b++)
        if (s_owner[b] && (s_owner[b]->pin == s_pin_id || sticky_live(s_owner[b]))) return s_owner[b];
    return 0;
}
static int lose_idle_rt(void);
static int vram_alloc_tex_ring(GsSlot *sl, unsigned bytes);
static int vram_alloc_tex(GsSlot *sl, unsigned bytes) {
    int ok;
    if (vram_alloc_tex_ring(sl, bytes)) return 1;
    /* липкі шматки (bind_piece) не мають забрати місце в іншої текстури: друга спроба — без липкості */
    s_sticky_off = 1;
    ok = vram_alloc_tex_ring(sl, bytes);
    s_sticky_off = 0;
    return ok;
}
static int vram_alloc_tex_ring(GsSlot *sl, unsigned bytes) {
    unsigned k, b0, tries;
    int lost = 0;
    bytes = (bytes + VBLK - 1) & ~(VBLK - 1);
    if (bytes > s_rt_lo - s_tex_lo) return 0;
    /* кільце оминає слоти, закріплені поточним примітивом (текстура + варіанти CLUT) */
    for (tries = 0;; tries++) {
        GsSlot *p;
        if (s_ring + bytes > s_rt_lo) {
            /* D-72: кільце текстур на початку — далі витіснення; спершу віддати VRAM рендер-цілей, не
             * використаних у цій кімнаті (напр. освітлення кімнати сну в квартирі): тоді кільце ширшає */
            if (!lost && lose_idle_rt()) { lost = 1; continue; }
            s_ring = s_tex_lo;
        }
        if (!(p = pinned_in(s_ring, s_ring + bytes))) break;
        if (tries > 64) return 0;
        s_ring = p->addr + p->bytes;
    }
    vram_evict_range(s_ring, s_ring + bytes);
    sl->addr = s_ring; sl->bytes = bytes; sl->valid = 1; sl->pin = s_pin_id; sl->sticky = 0;
    b0 = (s_ring - s_pool_lo) / VBLK;
    for (k = 0; k < bytes / VBLK; k++) s_owner[b0 + k] = sl;
    s_ring += bytes;
    return 1;
}
/* Рендер-ціль: з верху пулу вниз, вирівнювання 8 КБ (FBP). */
static unsigned s_rt_reserve HM_BSS_TAIL = 256u * 1024u;   /* скільки VRAM vram_alloc_rt лишає текстурам */
static int vram_alloc_rt(unsigned bytes, unsigned *addr) {
    int k, free_k = -1;
    bytes = (bytes + 8191u) & ~8191u;
    for (k = 0; k < MAX_RT; k++)
        if (!s_rt[k].used && s_rt[k].bytes >= bytes && s_rt[k].bytes) { s_rt[k].used = 1; *addr = s_rt[k].addr; return 1; }
    for (k = 0; k < MAX_RT; k++) if (!s_rt[k].bytes) { free_k = k; break; }
    if (free_k < 0) return 0;
    {
        unsigned lo = (s_rt_lo - bytes) & ~8191u;
        /* лишаємо текстурам щонайменше s_rt_reserve (256 КБ) */
        if (lo < s_tex_lo + s_rt_reserve || lo > s_rt_lo) return 0;
        vram_evict_range(lo, s_rt_lo);
        s_rt_lo = lo;
        if (s_ring > s_rt_lo) s_ring = s_tex_lo;
        s_rt[free_k].addr = lo; s_rt[free_k].bytes = s_pool_hi - lo;
        { int j; for (j = 0; j < MAX_RT; j++) if (j != free_k && s_rt[j].bytes) s_rt[free_k].bytes -= s_rt[j].bytes; }
        s_rt[free_k].used = 1;
        *addr = lo;
        return 1;
    }
}
static void vram_free_rt(unsigned addr) {
    int k, again = 1;
    for (k = 0; k < MAX_RT; k++) if (s_rt[k].bytes && s_rt[k].addr == addr) s_rt[k].used = 0;
    /* вільні регіони на межі s_rt_lo повертаються кільцю текстур (раніше VRAM рендер-цілей не поверталась) */
    while (again) {
        again = 0;
        for (k = 0; k < MAX_RT; k++)
            if (s_rt[k].bytes && !s_rt[k].used && s_rt[k].addr == s_rt_lo) {
                s_rt_lo += s_rt[k].bytes;
                s_rt[k].bytes = 0;
                again = 1;
            }
    }
}
unsigned long plat_gs_vram_free(void) { return s_rt_lo - s_tex_lo; }

/* Слот смуги для тайла: наступний по колу; попередній власник слоту стає недійсним. */
static unsigned stream_tile_bytes(void) { return gsKit_texture_size(SS_TILE, SS_TILE, GS_PSM_CT32); }
static void stream_take(GsSlot *sl) {
    int k = s_stream_next;
    s_stream_next = (s_stream_next + 1) % STREAM_N;
    if (s_stream_owner[k] && s_stream_owner[k] != sl) s_stream_owner[k]->valid = 0;
    sl->addr = s_pool_lo + (unsigned)k * stream_tile_bytes();
    sl->bytes = stream_tile_bytes();
    sl->valid = 1;
    sl->pin = s_pin_id;
    s_stream_owner[k] = sl;
}
/* ---- R1.9.1 (б): кеш тайлів програмних поверхонь у VRAM ----
 * Смуга з 2 слотів передає кожен видимий тайл підлоги щокадру (≈ 30 × 64 КБ ≈ 1.9 МБ на кадр). Кеш: окремі слоти
 * між смугою й кільцем текстур; тайл, що отримав слот, тримає його, поки використовується (щокадру), тож без змін
 * не передається. Слот віддається новому тайлу, лише якщо його власник не використаний ні в цьому, ні в минулому
 * кадрі, — тоді видимий набір стабільний (LRU при циклічному обході більшого набору не давав би влучань). Решта
 * тайлів — через смугу, як раніше. Розмір — лише VRAM понад пул режиму 448i (у CRT-режимі буфери кадру менші,
 * ≈ 15 тайлів); у 448i кеш порожній: пул текстур і рендер-цілей не зменшується. Вміст і порядок малювання ті
 * самі — змінюється лише адреса тайла у VRAM. */
#define TCACHE_MAX 32
#define POOL_448I (4u * 1024u * 1024u - 0x230000u)   /* пул після буферів кадру 640×448 CT24 (журнал PS2) */
static GsSlot *s_tc_owner[TCACHE_MAX];
static long s_tc_last[TCACHE_MAX];   /* s_pf останнього використання */
static unsigned s_tc_lo;
static int s_tc_n, s_tc_on = 1;
static unsigned long s_tc_hits, s_tc_uploads;
static void stream_forget(GsSlot *sl) {
    int k;
    for (k = 0; k < STREAM_N; k++) if (s_stream_owner[k] == sl) s_stream_owner[k] = 0;
    if (sl->tc) { s_tc_owner[sl->tc - 1] = 0; sl->tc = 0; }
}
/* слот для тайла, якого немає у VRAM: вільний / застарілий слот кешу або смуга */
static void tile_slot(GsSlot *sl) {
    int k, pick = -1;
    if (s_tc_on)
        for (k = 0; k < s_tc_n; k++) {
            if (!s_tc_owner[k]) { pick = k; break; }
            if (pick < 0 && s_tc_last[k] + 1 < s_pf) pick = k;
        }
    if (pick < 0) { stream_take(sl); return; }
    if (s_tc_owner[pick]) { s_tc_owner[pick]->valid = 0; s_tc_owner[pick]->tc = 0; }
    stream_forget(sl);
    s_tc_owner[pick] = sl;
    sl->tc = pick + 1;
    sl->addr = s_tc_lo + (unsigned)pick * stream_tile_bytes();
    sl->bytes = stream_tile_bytes();
    sl->valid = 1;
    sl->pin = s_pin_id;
    s_tc_last[pick] = s_pf;
}
void plat_gs_tile_cache(int on) {
    int k;
    for (k = 0; k < s_tc_n; k++) if (s_tc_owner[k]) { s_tc_owner[k]->valid = 0; s_tc_owner[k]->tc = 0; s_tc_owner[k] = 0; }
    s_tc_on = on;
}
int plat_gs_tile_cache_state(int *slots, unsigned long *hits, unsigned long *uploads) {
    if (slots) *slots = s_tc_n;
    if (hits) *hits = s_tc_hits;
    if (uploads) *uploads = s_tc_uploads;
    return s_tc_on;
}

static int log2ceil(int v) { int k = 0; while ((1 << k) < v) k++; return k; }

/* Передача в GS у черзі кадру; пам'ять mem має жити до кінця DMA кадру. */
static void upload_ex(void *mem, int w, int h, unsigned addr, int psm, int tbw, int clut, int sync) {
    unsigned bytes = (unsigned)gsKit_texture_size_ee(w, h, psm);
    if (!queue_room(((bytes / 16u) / 32767u + 4u) * 48u + 256u)) { s_queue_drops++; return; }
    if (sync) SyncDCache(mem, (u8 *)mem + bytes);
    gsKit_texture_send_inline(s_gs, (u32 *)mem, w, h, addr, (u32)psm, (u32)tbw, (u8)clut);
    s_st.upload_bytes += bytes;
    s_up_total += bytes;
    s_st.uploads++;
}
static void upload(void *mem, int w, int h, unsigned addr, int psm, int tbw, int clut) { upload_ex(mem, w, h, addr, psm, tbw, clut, 1); }

/* Прямокутник w×h з більшого зображення (крок рядка stride байт) — без копіювання в окремий буфер: заголовок
 * передачі (BITBLTBUF/TRXPOS/TRXREG/TRXDIR + тег GIF IMAGE), по DMA REF на кожен рядок прямо в зображенні,
 * TEXFLUSH. Раніше рядки шматка щоразу копіювались memcpy (заставка Devolver: 3.5 МБ на кадр, 44 % часу EE),
 * а копія жила в RAM назавжди. Рядок і його початок мають бути кратні 16 байтам (pack_data.py: stride CT32
 * кратний 4 пікселям, T8 — 16; шматки починаються з кратних 256/512 пікселів). Пам'ять зображення закріплена
 * до кінця DMA кадру (tex_use). */
static int upload_rows(const unsigned char *base, unsigned stride, int w, int h, unsigned addr, int psm, int tbw) {
    unsigned row = (unsigned)w * (psm == GS_PSM_T8 ? 1u : psm == GS_PSM_CT24 ? 3u : 4u), rowq = row / 16u, total = rowq * (unsigned)h;
    if ((row & 15u) || (stride & 15u) || ((unsigned)(uintptr_t)base & 15u) || total > 32767u) return 0;
    if (!queue_room((unsigned)(10 + h) * 16u + 64u)) { s_queue_drops++; return 1; }
    SyncDCache((void *)base, (void *)(base + (size_t)stride * (h - 1) + row));
#ifdef _EE
    {
        u64 *p = (u64 *)gsKit_heap_alloc_dma(s_gs, 1, (10 + h) * 16);
        int y;
        p[0] = DMA_TAG(6, 0, DMA_CNT, 0, 0, 0); p[1] = 0;
        p[2] = GIF_TAG_AD(4); p[3] = GIF_AD;
        p[4] = GS_SETREG_BITBLTBUF(0, 0, 0, addr / 256u, tbw, psm); p[5] = GS_BITBLTBUF;
        p[6] = GS_SETREG_TRXPOS(0, 0, 0, 0, 0); p[7] = GS_TRXPOS;
        p[8] = GS_SETREG_TRXREG(w, h); p[9] = GS_TRXREG;
        p[10] = GS_SETREG_TRXDIR(0); p[11] = GS_TRXDIR;
        p[12] = GIF_TAG(total, 1, 0, 0, GSKIT_GIF_FLG_IMAGE, 0); p[13] = 0;
        p += 14;
        for (y = 0; y < h; y++, p += 2) {
            p[0] = DMA_TAG(rowq, 0, DMA_REF, 0, (u32)(base + (size_t)y * stride), 0);
            p[1] = 0;
        }
        p[0] = DMA_TAG(2, 0, DMA_CNT, 0, 0, 0); p[1] = 0;
        p[2] = GIF_TAG_AD(1); p[3] = GIF_AD;
        p[4] = 0; p[5] = GS_TEXFLUSH;
    }
#else
    gssim_upload_rows(s_gs, base, stride, w, h, addr, psm, tbw);
#endif
    s_st.upload_bytes += total * 16u;
    s_up_total += total * 16u;
    s_st.uploads++;
    return 1;
}

/* =================================================================== стан малювання */
typedef struct {
    int kind;                   /* 0 — екран, 1 — рендер-ціль GS, 2 — програмна */
    int w, h;                   /* логічний розмір */
    unsigned addr; int fbw;     /* GS RT */
    int alpha_lost;             /* альфу RT зіпсовано перенесенням каналу (D-67) */
    unsigned paddr;             /* площина альфи P (CT32, той самий розмір): точна альфа D3D8 у RGB; 0 — немає */
    int p_valid;                /* P відповідає вмісту поверхні */
    int alpha_dirty;            /* альфа RT ще не оновлена з P */
    unsigned room_used;         /* s_room_epoch останнього використання (ціль або джерело) */
    int alpha_read;             /* поверхню вже малювали як джерело зі змішуванням, що читає її альфу (P потрібна) */
    int dtrack;                 /* 1: P справжня лише в області d; поза нею альфа RT точна й бінарна (p_batch_prep) */
    int d[4];                   /* x0, y0, x1, y1 (x1, y1 не включно); порожня, якщо d[0] >= d[2] */
    int pstale;                 /* dtrack: прохід P уже пропускали — поза d вона застаріла (інакше справжня скрізь) */
    int cb_ok, cb[4];           /* поза прямокутником cb альфа поверхні 0 (від очищення; cb_draw_rect) */
    SoftSurf *soft;
} Surf;
#ifndef MAX_SURF   /* перевизначення — лише для перевірки заповнення таблиці (R1.9.4, D-72) */
#define MAX_SURF 64
#endif
static Surf s_surf[MAX_SURF];
static int s_target = -1;
/* Епоха вмісту рендер-цілей: зростає, коли будь-яка RT може змінитися (стала ціллю, створена, звільнена,
 * перемішана rt_shuffle). Копія RT у RAM (rt_download) дійсна лише в тій самій епосі. */
static unsigned s_rt_epoch = 1;
static void rtdl_forget(int id);

static int s_ref_w = 1200, s_ref_h = 768, s_mode = HM_SCREEN_DEFAULT;
/* view, що відповідає порту s_ref (CRT-режим). Типово — стандартний view гри: 145 з 152 кімнат мають view
 * 399×255 у порту 1200×768 (build/extracted/rooms) */
static int s_world_w = 399, s_world_h = 255;
static float s_vx, s_vy, s_vw, s_vh;            /* viewport у пікселях цілі */
static float s_m[6];                            /* світ → пікселі цілі */
static int s_sc[4];                             /* scissor {x0, y0, x1, y1}, x1/y1 не включно */
static int s_blend_src = 5, s_blend_dst = 6, s_fog, s_interp;
static unsigned s_fog_col;
static u64 s_frame_reg;                         /* FRAME_1 поточної цілі (без маски) */
static int s_frame_w, s_frame_h;                /* розмір цілі в пікселях GS */
/* кеш регістрів GS */
static u64 s_cur_tex0 = ~0ull, s_cur_clamp = ~0ull, s_cur_alpha = ~0ull, s_cur_tex1 = ~0ull, s_cur_test = ~0ull;

/* DEVIATION(D-69, звужено): GS записує в альфу рендер-цілі альфу джерела, а D3D8 (GM8) змішує альфу тими
 * самими факторами. Найгірший наслідок — прозорі текселі (As = 0) стирали альфу вже намальованого в поверхні
 * (зникав слід заголовка й контури тексту в меню). Тест альфи As > 0 з AFAIL = KEEP точно відтворює D3D8
 * для As = 0 у режимах, де нульова альфа джерела — тотожність (bm_normal, bm_add, zero/one, проходи по
 * каналах); для часткової альфи GS пише As замість As·As + Ad·(1−As) — лишається D-69. */
static void set_test(int on) {
    u64 t = on ? GS_SETREG_TEST(1, 6, 0, 0, 0, 0, 1, 1) : GS_SETREG_TEST(0, 0, 0, 0, 0, 0, 1, 1);
    if (t != s_cur_test) { u64 *p = ad_begin(1); AD(p, GS_TEST_1, t); s_cur_test = t; }
}
static int target_is_rt(void) { return s_target >= 0 && s_surf[s_target].kind == 1; }
/* нульова альфа джерела — тотожність для пари факторів GM */
static int zero_alpha_identity(int s, int d) { return (s == 5 && (d == 6 || d == 2)) || (s == 1 && d == 2); }

static int s_tv_wide;
static int s_mode_set HM_BSS_TAIL = 0;   /* режим задано (--mode) — типовий не застосовувати */
void plat_gs_set_screen_mode(int mode) { s_mode_set = 1; if (mode >= 0 && mode < PS2_SCREEN_MODES) s_mode = mode; }
void plat_gs_set_tv_wide(int wide) { s_tv_wide = wide ? 1 : 0; }
int plat_gs_screen_mode(void) { return s_mode; }
void plat_gs_set_ref(int w, int h) { if (w > 0 && h > 0) { s_ref_w = w; s_ref_h = h; } }
void plat_gs_set_world(int w, int h) { if (w > 0 && h > 0) { s_world_w = w; s_world_h = h; } }

/* Порт (референсні координати) → пікселі екрана 640×448 за режимом 7.1 */
static void screen_map(float *kx, float *ky, float *ox, float *oy) {
    float sw = (float)s_gs->Width, sh = (float)s_gs->Height;
    float ax = sw / (float)s_ref_w, ay = sh / (float)s_ref_h;
    if (s_mode == PS2_SCREEN_CRT || s_mode == PS2_SCREEN_INT2) {
        /* D-78: піксель світу = 2 пікселі кадру по горизонталі (на 4:3 при 640×240 піксель кадру має пропорцію 1:2)
         * і 1 рядок; D-80 (448i): 2 × 2. view, вужчий за видиму ширину (збільшені кімнати, напр. 199×127), береться
         * в стандартному масштабі порту (399×255 у 1200×768), щоб картинка лишалась на весь екран, як в оригіналі. */
        float wx = (float)s_world_w, wy = (float)s_world_h, w, ly = s_mode == PS2_SCREEN_INT2 ? 2.0f : 1.0f;
        if (wx * 2.0f < sw) { wx = (float)s_ref_w * (399.0f / 1200.0f); wy = (float)s_ref_h * (255.0f / 768.0f); }
        *kx = 2.0f * wx / (float)s_ref_w;
        *ky = ly * wy / (float)s_ref_h;
        w = (float)s_ref_w * *kx;
        *ox = 2.0f * floorf((sw - w) * 0.25f);   /* парний зсув: межі пікселів світу на парних стовпчиках */
        /* рівномірно згори й знизу (рішення автора 2026-11-20): 255 рядків → 240, обрізано 7 зверху і 8 знизу;
         * D-80: 510 рядків → 448, парний зсув (межі пікселів світу на парних рядках) — обрізано 16 зверху і 15 знизу */
        if (s_mode == PS2_SCREEN_INT2) *oy = 2.0f * floorf((sh - floorf((float)s_ref_h * *ky + 0.5f)) * 0.25f);
        else *oy = floorf((sh - floorf((float)s_ref_h * *ky + 0.5f)) * 0.5f + 0.5f);
        return;
    }
    if (s_mode == PS2_SCREEN_ASPECT) {
        /* Піксель екрана PS2 неквадратний: ширина/висота пікселя PAR = (пропорція ТВ) / (Width/Height),
         * для 640×448 на 4:3 — 0.933, на 16:9 — 1.244. Порт view має квадратні пікселі (1200×768 на ПК),
         * тож показана пропорція зберігається при ky = kx·PAR; вписуємо в екран. */
        float par = (s_tv_wide ? 16.0f / 9.0f : 4.0f / 3.0f) / (sw / sh);
        float k = fminf(ax, ay / par);
        *kx = k; *ky = k * par;
    } else {
        float k = s_mode == PS2_SCREEN_CROP ? fmaxf(ax, ay) : fminf(ax, ay);   /* лише рівномірний масштаб */
        *kx = k; *ky = k;
    }
    /* Початок порту — на цілому пікселі, як вікно раннера (D3D8). GS, як і D3D8, малює піксель, якщо в примітив
     * входить його ціла координата; з дробовим зсувом (1200×768 → 640×448: oy = 19.2) край view y = 0 припадав на
     * 19.2, і прямокутник від 0 (смуги діалогу objEffector: draw_rectangle(0,0,view_wview[0],blackx,0)) не закривав
     * рядок 19, а ножиці (floorf(19.2 + 0.5) = 19) пускали туди світ — на консолі просвічувала смужка. */
    *ox = floorf((sw - (float)s_ref_w * *kx) * 0.5f + 0.5f);
    *oy = floorf((sh - (float)s_ref_h * *ky) * 0.5f + 0.5f);
}

static float target_scale(void) {
    return (s_target >= 0 && s_surf[s_target].kind == 2) ? s_surf[s_target].soft->scale : 1.0f;
}

/* Матриця: (xr, yr) = R(−angle)·(p − c); X = vx + (xr + w/2)·vw/w (як glOrtho + glRotated у plat_gl.c) */
static void set_matrix(float x, float y, float w, float h, float angle) {
    float a = -angle * (3.14159265f / 180.0f), c = cosf(a), s = sinf(a);
    float cx = x + w * 0.5f, cy = y + h * 0.5f, kx = s_vw / w, ky = s_vh / h, k = target_scale();
    /* xr = c·(px−cx) − s·(py−cy); yr = s·(px−cx) + c·(py−cy) */
    s_m[0] = c * kx * k;  s_m[1] = -s * kx * k; s_m[2] = (s_vx + (-c * cx + s * cy + w * 0.5f) * kx) * k;
    s_m[3] = s * ky * k;  s_m[4] = c * ky * k;  s_m[5] = (s_vy + (-s * cx - c * cy + h * 0.5f) * ky) * k;
}

#ifndef GS_TEXA
#define GS_TEXA 0x3b
#endif
#ifndef GS_SETREG_TEXA   /* як у gsKit gsTexture.h (макети gsKit для hm_gssim його не мають) */
#define GS_SETREG_TEXA(ta0, aem, ta1) ((u64)(ta0) | ((u64)(aem) << 15) | ((u64)(ta1) << 32))
#endif
static void emit_target_regs(u64 fbmsk) {
    u64 *p = ad_begin(4);
    AD(p, GS_FRAME_1, s_frame_reg | (fbmsk << 32));
    AD(p, GS_SCISSOR_1, GS_SETREG_SCISSOR(s_sc[0], s_sc[2] - 1, s_sc[1], s_sc[3] - 1));
    /* альфа текселя PSMCT24 = TA0 (AEM = 0): 0x80 = 1.0 — як непрозорий тексель CT32 (texstore: TEX_FMT_CT24).
     * Тут, а не раз при старті, — щоб жоден виклик gsKit між кадрами не лишив інше значення. */
    AD(p, GS_TEXA, GS_SETREG_TEXA(0x80, 0, 0x80));
    AD(p, GS_TEXFLUSH, 0);
}

void plat_set_view(int sx, int sy, int sw, int sh, gm_real angle, int px, int py, int pw, int ph) {
    pend_flush();
    float k = target_scale();
    if (s_target >= 0) {
        s_vx = 0; s_vy = 0; s_vw = (float)s_surf[s_target].w; s_vh = (float)s_surf[s_target].h;
    } else {
        float kx, ky, ox, oy;
        screen_map(&kx, &ky, &ox, &oy);
        s_vx = ox + (float)px * kx; s_vy = oy + (float)py * ky; s_vw = (float)pw * kx; s_vh = (float)ph * ky;
    }
    s_sc[0] = (int)floorf(s_vx * k + 0.5f); s_sc[1] = (int)floorf(s_vy * k + 0.5f);
    s_sc[2] = (int)floorf((s_vx + s_vw) * k + 0.5f); s_sc[3] = (int)floorf((s_vy + s_vh) * k + 0.5f);
    if (s_sc[0] < 0) s_sc[0] = 0;
    if (s_sc[1] < 0) s_sc[1] = 0;
    if (s_sc[2] > s_frame_w) s_sc[2] = s_frame_w;
    if (s_sc[3] > s_frame_h) s_sc[3] = s_frame_h;
    if (s_sc[2] <= s_sc[0]) s_sc[2] = s_sc[0] + 1;
    if (s_sc[3] <= s_sc[1]) s_sc[3] = s_sc[1] + 1;
    set_matrix((float)sx, (float)sy, (float)sw, (float)sh, (float)angle);
    if (s_target < 0 || s_surf[s_target].kind == 1) emit_target_regs(0);
}
void plat_set_projection(gm_real x, gm_real y, gm_real w, gm_real h, gm_real angle) {
    pend_flush();
    set_matrix((float)x, (float)y, (float)w, (float)h, (float)angle);
}

/* Інтерфейс біля видимого краю (D-80; draw.c: hm_anchor, накладка tools/gmlc/hud_anchor.py). Обрізане екраном поле
 * порту в пікселях світу стандартного view; 0 — нічого не обрізано. Ціле 2×: 40 / 16 / 39 / 15. */
static HM_TAIL int hud_crop(int m[4]) {
    float kx, ky, ox, oy, px, py;
    screen_map(&kx, &ky, &ox, &oy);
    px = kx * (float)s_ref_w / (float)s_world_w;   /* пікселів кадру на піксель світу */
    py = ky * (float)s_ref_h / (float)s_world_h;
    m[0] = (int)ceilf(-ox / px - 0.01f);
    m[1] = (int)ceilf(-oy / py - 0.01f);
    m[2] = (int)ceilf((ox + kx * (float)s_ref_w - (float)s_gs->Width) / px - 0.01f);
    m[3] = (int)ceilf((oy + ky * (float)s_ref_h - (float)s_gs->Height) / py - 0.01f);
    for (int k = 0; k < 4; k++) if (m[k] < 0) m[k] = 0;
    return m[0] + m[1] + m[2] + m[3] > 0;
}
/* Зсув (dx, dy) і масштаб k відносно (cx, cy) поверх матриці, яку поставила гра. Якщо матриця — досі наша, база та
 * сама (зсуви не накопичуються); інакше (новий view / проєкція / ціль) база — поточна. */
static float s_hud_base[6] HM_BSS_TAIL = { 0 }, s_hud_cur[6] HM_BSS_TAIL = { 0 };
static HM_TAIL void hud_xform(gm_real gdx, gm_real gdy, gm_real gk, gm_real gcx, gm_real gcy) {
    float tx = (float)gdx + (float)gcx * (1.0f - (float)gk), ty = (float)gdy + (float)gcy * (1.0f - (float)gk), k = (float)gk;
    int r;
    pend_flush();
    if (memcmp(s_m, s_hud_cur, sizeof s_m)) memcpy(s_hud_base, s_m, sizeof s_m);
    for (r = 0; r < 6; r += 3) {
        const float *b = s_hud_base + r;
        s_m[r] = b[0] * k; s_m[r + 1] = b[1] * k; s_m[r + 2] = b[0] * tx + b[1] * ty + b[2];
    }
    memcpy(s_hud_cur, s_m, sizeof s_m);
}
#ifndef _EE
/* Лише ПК (--text-log): матриця «світ → піксель view», якою б ціллю зараз не малювали; поверхня — на весь view (room_width · k) */
void plat_gs_view_matrix(float m[6], int crop[4]) {
    float kx, ky, ox, oy, k;
    int r;
    memcpy(m, s_m, sizeof s_m);
    screen_map(&kx, &ky, &ox, &oy);
    kx *= (float)s_ref_w / (float)s_world_w;
    ky *= (float)s_ref_h / (float)s_world_h;
    if (s_target >= 0) {
        k = floorf((float)s_surf[s_target].w / (float)s_world_w + 0.5f);
        kx = ky = (k < 1.0f ? 1.0f : k) * target_scale();
        ox = oy = 0.0f;
    }
    for (r = 0; r < 3; r++) { m[r] /= kx; m[r + 3] /= ky; }
    m[2] -= ox / kx;
    m[5] -= oy / ky;
    hud_crop(crop);
}
#endif
extern int (*gm_hud_crop)(int m[4]);
static int sprite_fast(int index, int frame, const GMSpriteQuad *q);
extern void (*gm_hud_xform)(gm_real dx, gm_real dy, gm_real k, gm_real cx, gm_real cy);
HM_TAIL void plat_gs_hooks_init(void) {
    gm_poll_hook = plat_gs_poll;   /* R1.9.1 (б): відкладений кінець кадру — щойно GS вільний */
#ifdef HM_SCREEN_INT2_DEFAULT
    if (!s_mode_set) s_mode = PS2_SCREEN_INT2;   /* тут, а не ініціалізатором: s_mode лишається в .bss, дані не зсуваються */
#endif
    gm_pause_surf_max = 256 * 1024;   /* SOFT_MIN_AREA: більша поверхня — програмна */
    gm_hud_crop = hud_crop;
    gm_hud_xform = hud_xform;
    gm_sprite_fast = sprite_fast;
    if (gm_screen_item < 0) gm_screen_item = 1;   /* D-90; відтворення запису вже вирішило саме (рядки C) */
    if (gm_card_item < 0) gm_card_item = 1;       /* D-96; так само (HMREC 14) */
    gm_screen = s_mode == PS2_SCREEN_CRT;
}

/* =================================================================== вершини й відсікання */
typedef struct { float x, y, u, v, r, g, b, a; } PV;   /* x, y — пікселі цілі; r..a — 0..1 */

/* to_pv = to_pv_xy + to_pv_rest (ті самі вирази): спершу координати — щоб невидимий виклик відкинути
 * до перетворення кольорів (у туторіалі ~240 повністю невидимих викликів на кадр) */
static void to_pv_xy(const GMVert *v, PV *o) {
    float x = (float)v->x, y = (float)v->y;
    o->x = s_m[0] * x + s_m[1] * y + s_m[2];
    o->y = s_m[3] * x + s_m[4] * y + s_m[5];
}
/* R1.9.6 п.5: останній перетворений колір — у квада (гліфа, спрайта) усі 4 вершини зазвичай одного кольору, і
 * сусідні виклики теж; ті самі біти color — ті самі r, g, b (ті самі вирази). --opt-off 1048576 — без кешу. */
static unsigned s_lc_col;
static int s_lc_ok;
static float s_lc_r, s_lc_g, s_lc_b;
static void to_pv_rest(const GMVert *v, PV *o) {
    o->u = (float)v->u; o->v = (float)v->v;
    if (!s_lc_ok || v->color != s_lc_col || (plat_gs_opt_off & 1048576u)) {
        s_lc_r = (float)(v->color & 255u) / 255.0f;
        s_lc_g = (float)((v->color >> 8) & 255u) / 255.0f;
        s_lc_b = (float)((v->color >> 16) & 255u) / 255.0f;
        s_lc_col = v->color;
        s_lc_ok = 1;
    }
    o->r = s_lc_r; o->g = s_lc_g; o->b = s_lc_b;
    o->a = v->alpha < 0 ? 0.0f : v->alpha > 1 ? 1.0f : (float)v->alpha;
}
static void to_pv(const GMVert *v, PV *o) {
    float x = (float)v->x, y = (float)v->y;
    o->x = s_m[0] * x + s_m[1] * y + s_m[2];
    o->y = s_m[3] * x + s_m[4] * y + s_m[5];
    o->u = (float)v->u; o->v = (float)v->v;
    /* c/255 (з -ffast-math на EE може стати c·(1/255) = 0.99999994 для 255 — швидкий шлях soft_surf
     * тому порівнює з порогом 254.5/255, а не з 1.0) */
    o->r = (float)(v->color & 255u) / 255.0f;
    o->g = (float)((v->color >> 8) & 255u) / 255.0f;
    o->b = (float)((v->color >> 16) & 255u) / 255.0f;
    o->a = v->alpha < 0 ? 0.0f : v->alpha > 1 ? 1.0f : (float)v->alpha;
}

/* Відсікання опуклого многокутника півплощиною dot(attr, plane) + d ≥ 0 (Сазерленд — Ходжмен).
 * axis: 0 — x, 1 — y, 2 — u, 3 — v; sign ±1; lim — межа. Атрибути лінійні — відсікання точне. */
#define MAXPOLY 16
static float pv_at(const PV *p, int axis) { return axis == 0 ? p->x : axis == 1 ? p->y : axis == 2 ? p->u : p->v; }
static int clip_poly(PV *in, int n, PV *out, int axis, float sign, float lim) {
    int k, m = 0;
    for (k = 0; k < n; k++) {
        /* наступна вершина по колу — без (k + 1) % n: ділення на EE (div) — десятки тактів на ребро */
        const PV *a = &in[k], *b = k + 1 < n ? &in[k + 1] : &in[0];
        float da = sign * (pv_at(a, axis) - lim), db = sign * (pv_at(b, axis) - lim);
        if (da >= 0) { if (m < MAXPOLY) out[m++] = *a; }
        if ((da >= 0) != (db >= 0) && m < MAXPOLY) {
            float t = da / (da - db);
            PV *o = &out[m++];
            o->x = a->x + (b->x - a->x) * t; o->y = a->y + (b->y - a->y) * t;
            o->u = a->u + (b->u - a->u) * t; o->v = a->v + (b->v - a->v) * t;
            o->r = a->r + (b->r - a->r) * t; o->g = a->g + (b->g - a->g) * t;
            o->b = a->b + (b->b - a->b) * t; o->a = a->a + (b->a - a->a) * t;
        }
    }
    return m;
}
/* Прямокутник у просторі axis0/axis0+1 (x/y або u/v) */
static int clip_rect(PV *poly, int n, int axis, float x0, float y0, float x1, float y1) {
    PV tmp[MAXPOLY];
    n = clip_poly(poly, n, tmp, axis, 1.0f, x0);
    n = clip_poly(tmp, n, poly, axis, -1.0f, x1);
    n = clip_poly(poly, n, tmp, axis + 1, 1.0f, y0);
    n = clip_poly(tmp, n, poly, axis + 1, -1.0f, y1);
    return n;
}

/* =================================================================== примітиви GS */
/* Межі координат GS: XYZ — 12.4 з OffsetX/OffsetY = 2048; тримаємо запас (guard band). */
#define GUARD_LO (-1536.0f)
#define GUARD_HI (2047.0f)

typedef struct {
    const GsSlot *slot;
    int psm, tbw, tw, th, w, h;       /* w, h — для REGION_CLAMP */
    unsigned clut_addr;               /* 0 — немає */
    float uoff, voff, uscale;         /* u_gs = (u − uoff)·uscale */
} GsTexBind;

static void set_tex(const GsTexBind *t) {
    u64 tex0 = GS_SETREG_TEX0(t->slot->addr / 256, t->tbw, t->psm, t->tw, t->th, 1, 0,
                              t->clut_addr / 256, GS_PSM_CT32, 0, 0, t->clut_addr ? 1 : 0);
    u64 clamp = GS_SETREG_CLAMP(2, 2, 0, t->w - 1, 0, t->h - 1);
    u64 tex1 = GS_SETREG_TEX1(0, 0, s_interp ? 1 : 0, s_interp ? 1 : 0, 0, 0, 0);
    if (tex0 != s_cur_tex0 || clamp != s_cur_clamp || tex1 != s_cur_tex1) {
        u64 *p = ad_begin(3);
        AD(p, GS_TEX0_1, tex0);
        AD(p, GS_CLAMP_1, clamp);
        AD(p, GS_TEX1_1, tex1);
        s_cur_tex0 = tex0; s_cur_clamp = clamp; s_cur_tex1 = tex1;
    }
}
static void set_alpha(u64 a) {
    if (a != s_cur_alpha) { u64 *p = ad_begin(1); AD(p, GS_ALPHA_1, a); s_cur_alpha = a; }
}

/* Канал 0..1 → ціле з насиченням. Аргумент — колір / альфа вершини в [0, 1] (to_pv_rest обмежує альфу, байт/255) або
 * їх опукла комбінація після відсікання, тож c·k + 0.5 вміщується в int: c ≤ 0 → (int) ≤ 0 → 0, c ≥ 1 → ≥ k → k,
 * між ними — те саме, що (unsigned). Значення ті самі, що й у варіанті з порівняннями float (по три на канал з
 * розгалуженнями — гарячі рядки batch_emit_range у семплюванні туторіалу). */
static unsigned col_k(float c, float k, int top) { int i = (int)(c * k + 0.5f); return i <= 0 ? 0u : i >= top ? (unsigned)top : (unsigned)i; }
static unsigned col8(float c) { return col_k(c, 255.0f, 255); }
static unsigned a_gs(float a) { return col_k(a, 128.0f, 128); }
/* Колір вершини для MODULATE: 0x80 = «без модуляції» (docs/ARCHITECTURE.md, розділ 4) */
static unsigned col_mod(float c) { return col_k(c, 128.0f, 128); }

/* chan: −1 — звичайно; 0..2 — альфа вершини = канал кольору (проходи з FBMSK) */
static void __attribute__((noinline)) emit_poly(const PV *poly, int n, const GsTexBind *t, int chan) {
    int k, nreg, per = t ? 3 : 2;
    u64 *p;
    if (n < 3) return;
    nreg = 1 + (n - 2) * 3 * (per + (s_fog ? 1 : 0));
    p = ad_begin(nreg);
    AD(p, GS_PRIM, GS_SETREG_PRIM(3, 1, t ? 1 : 0, s_fog ? 1 : 0, 1, 0, 1, 0, 0));
    for (k = 1; k + 1 < n; k++) {
        const PV *tv[3] = { &poly[0], &poly[k], &poly[k + 1] };
        int j;
        for (j = 0; j < 3; j++) {
            const PV *v = tv[j];
            float x = v->x < GUARD_LO ? GUARD_LO : v->x > GUARD_HI ? GUARD_HI : v->x;
            float y = v->y < GUARD_LO ? GUARD_LO : v->y > GUARD_HI ? GUARD_HI : v->y;
            unsigned r, g, b, a;
            if (chan == 3) { r = g = b = t ? col_mod(v->a) : col8(v->a); }   /* площина P: колір = альфа */
            else if (t) { r = col_mod(v->r); g = col_mod(v->g); b = col_mod(v->b); }
            else { r = col8(v->r); g = col8(v->g); b = col8(v->b); }
            a = (chan < 0 || chan == 3) ? a_gs(v->a) : a_gs(chan == 0 ? v->r : chan == 1 ? v->g : v->b);
            AD(p, GS_RGBAQ, GS_SETREG_RGBAQ(r, g, b, a, 0));
            if (t) {
                int iu = (int)((v->u - t->uoff) * t->uscale * 16.0f), iv = (int)((v->v - t->voff) * t->uscale * 16.0f);
                if (iu < 0) iu = 0;
                if (iv < 0) iv = 0;
                if (iu > 16383) iu = 16383;
                if (iv > 16383) iv = 16383;
                AD(p, GS_UV, GS_SETREG_UV(iu, iv));
            }
            if (s_fog) AD(p, GS_FOG, 0);
            AD(p, GS_XYZ2, GS_SETREG_XYZ2((unsigned)((int)(x * 16.0f) + s_gs->OffsetX),
                                          (unsigned)((int)(y * 16.0f) + s_gs->OffsetY), 0));
        }
        s_st.tris++;
    }
}

/* Варіанти CLUT (альфа = канал R/G/B, шкала GS) для багатопрохідного змішування */
typedef struct { GsSlot slot; unsigned *mem; } ClutVar;

static int gs_blend_passes(int src, int dst, u64 *alpha, int *chan_mode) {
    /* повертає 1 — один прохід (alpha[0]); 2 — проходи по каналах; chan_mode: 1 — subtract, 2 — max, 3 — src_color+one */
    *chan_mode = 0;
    if (src == 5 && dst == 6) { alpha[0] = ALPHA_REG(AB_CS, AB_CD, C_AS, AB_CD, 0); return 1; }
    if (src == 5 && dst == 2) { alpha[0] = ALPHA_REG(AB_CS, AB_ZERO, C_AS, AB_CD, 0); return 1; }
    if (src == 2 && dst == 1) { alpha[0] = ALPHA_REG(AB_CS, AB_ZERO, C_FIX, AB_ZERO, 128); return 1; }
    if (src == 2 && dst == 2) { alpha[0] = ALPHA_REG(AB_CS, AB_ZERO, C_FIX, AB_CD, 128); return 1; }
    if (src == 1 && dst == 2) { alpha[0] = ALPHA_REG(AB_ZERO, AB_ZERO, C_FIX, AB_CD, 0); return 1; }
    if (src == 1 && dst == 4) { *chan_mode = 1; return 2; }   /* bm_subtract: Cd·(1−Cs) */
    if (src == 5 && dst == 4) { *chan_mode = 2; return 2; }   /* bm_max: Cs·As + Cd·(1−Cs) */
    if (src == 3 && dst == 2) { *chan_mode = 3; return 2; }   /* bm_src_color, bm_one: Cs·Cs + Cd */
    {
        static int seen;
        once("blend factors -> bm_normal", &seen);
        alpha[0] = ALPHA_REG(AB_CS, AB_CD, C_AS, AB_CD, 0);
        return 1;
    }
}

/* ---- пакет многокутників одного виклику малювання: стани GS (FRAME/ALPHA/TEX0) задаються один раз
 * на пакет, проходи по каналах — зовнішнім циклом (раніше — на кожен трикутник). */
#define BATCH_V_RAM 4096
#define BATCH_P_RAM 1024
static PV s_bv_ram[BATCH_V_RAM] __attribute__((aligned(64)));   /* PV — 32 байти: вершина не перетинає рядок кешу EE (64) */
static int s_bc_ram[BATCH_P_RAM];
/* Пакет у scratchpad EE (R1.9.6, бій Overdose: злиття квада в пакет ≈ 1000 тактів — промахи D-кешу 8 КБ на записі
 * 192 байтів вершин у пакет 128 КБ і на повторному читанні під час пакування для GS). Scratchpad — 16 КБ за
 * 0x70000000, доступ без кешу; gsKit / dmaKit його не використовують (у libgskit.a / libdmakit.a немає звертань
 * 0x7000xxxx). 480 вершин (15 360 Б) + 160 лічильників многокутників (640 Б). Пакет скидається частіше — ті самі
 * примітиви в тому самому порядку (як і при переповненні великого пакета). hm_gssim — той самий ліміт у RAM (хеші
 * кадрів). --opt-off 268435456 — колишній пакет 4096 вершин у RAM (A/B тим самим ELF). */
#ifndef BATCH_V_SPR   /* перевизначення — лише для перевірки переїзду (hm_gssim з крихітним пакетом) */
#define BATCH_V_SPR 480
#define BATCH_P_SPR 160
#endif
static PV *s_bv = s_bv_ram;
static int *s_bc = s_bc_ram, s_bnv, s_bnp;
static int s_batch_v = BATCH_V_RAM, s_batch_p = BATCH_P_RAM;
static int s_spr_on;            /* пакет починається в scratchpad (batch_mem_select) */
unsigned long plat_gs_bgrow;    /* скільки разів пакет переїхав у RAM (рядок [ps2] plat) */
#define BATCH_V s_batch_v
#define BATCH_P s_batch_p
static PV *spr_bv(void) {
#ifdef _EE
    return (PV *)0x70000000;
#else
    static PV a[BATCH_V_SPR + (BATCH_P_SPR * sizeof(int) + sizeof(PV) - 1) / sizeof(PV)] __attribute__((aligned(64)));   /* вгору */   /* hm_gssim: та сама логіка */
    return a;
#endif
}
static void batch_use_spr(void) {
    s_bv = spr_bv(); s_bc = (int *)(void *)(s_bv + BATCH_V_SPR);
    s_batch_v = BATCH_V_SPR; s_batch_p = BATCH_P_SPR;
}
static void batch_use_ram(void) { s_bv = s_bv_ram; s_bc = s_bc_ram; s_batch_v = BATCH_V_RAM; s_batch_p = BATCH_P_RAM; }
/* Пакет у scratchpad заповнений: перенести вміст у RAM і додавати далі там — жоден многокутник не губиться (той самий
 * пакет, що й без scratchpad). Вказівники всередину пакета тримає лише пакування для GS, яке нічого не додає. */
static int batch_grow(void) {
    if (s_bv == s_bv_ram) return 0;
    memcpy(s_bv_ram, s_bv, sizeof(PV) * (size_t)s_bnv);
    memcpy(s_bc_ram, s_bc, sizeof(int) * (size_t)s_bnp);
    batch_use_ram();
    plat_gs_bgrow++;
    return 1;
}
static void batch_reset(void) {
    s_bnv = 0; s_bnp = 0;
    if (s_spr_on && s_bv == s_bv_ram) batch_use_spr();
}
static int batch_add(const PV *poly, int m) {
    if (m < 3) return 1;
    if ((s_bnv + m > BATCH_V || s_bnp == BATCH_P) && (!batch_grow() || s_bnv + m > BATCH_V || s_bnp == BATCH_P)) return 0;
    memcpy(&s_bv[s_bnv], poly, sizeof(PV) * (size_t)m);
    s_bnv += m;
    s_bc[s_bnp++] = m;
    return 1;
}
/* «жодна вершина не за межею» ⟺ min ≥ LO і max ≤ HI (min.s / max.s на EE замість чотирьох порівнянь на вершину) */
static int guard_inside(const PV *p, int n) {
    float x0 = p[0].x, x1 = p[0].x, y0 = p[0].y, y1 = p[0].y;
    int k;
    for (k = 1; k < n; k++) {
        x0 = fminf(x0, p[k].x); x1 = fmaxf(x1, p[k].x);
        y0 = fminf(y0, p[k].y); y1 = fmaxf(y1, p[k].y);
    }
    return x0 >= GUARD_LO && x1 <= GUARD_HI && y0 >= GUARD_LO && y1 <= GUARD_HI;
}
/* Сірий колір вершин усього пакета (r = g = b): тоді змішування з кольором джерела — один прохід */
static int batch_grey(void) {
    int k;
    for (k = 0; k < s_bnv; k++) if (s_bv[k].r != s_bv[k].g || s_bv[k].g != s_bv[k].b) return 0;
    return 1;
}
/* Холодний запасний шлях A+D для A/B-тесту одним ELF (--opt-off 32); noinline і окреме ім'я,
 * щоб tools/ps2_linkfile.py не тягнув його в гарячий I-кеш 0x100000. */
static void __attribute__((noinline)) batch_emit_range_ad(const GsTexBind *t, int chan, int k, int kend, int off) {
    int per = (t ? 3 : 2) + (s_fog ? 1 : 0);
    while (k < kend) {
        int j = k, nreg = 1;
        u64 *p;
        while (j < kend && nreg + (s_bc[j] - 2) * 3 * per < 4000) { nreg += (s_bc[j] - 2) * 3 * per; j++; }
        if (j == k) { emit_poly(&s_bv[off], s_bc[k], t, chan); off += s_bc[k]; k++; continue; }
        p = ad_begin(nreg);
        AD(p, GS_PRIM, GS_SETREG_PRIM(3, 1, t ? 1 : 0, s_fog ? 1 : 0, 1, 0, 1, 0, 0));
        {
            unsigned lr = 0xBF800000u, lg = 0xBF800000u, lb = 0xBF800000u, la = 0xBF800000u;
            u64 lrgba = 0;
            for (; k < j; k++) {
                const PV *poly = &s_bv[off];
                int n = s_bc[k], q;
                for (q = 1; q + 1 < n; q++) {
                    const PV *tv[3] = { &poly[0], &poly[q], &poly[q + 1] };
                    int i;
                    for (i = 0; i < 3; i++) {
                        const PV *v = tv[i];
                        float x = v->x < GUARD_LO ? GUARD_LO : v->x > GUARD_HI ? GUARD_HI : v->x;
                        float y = v->y < GUARD_LO ? GUARD_LO : v->y > GUARD_HI ? GUARD_HI : v->y;
                        unsigned br, bg, bb, ba;
                        memcpy(&br, &v->r, 4); memcpy(&bg, &v->g, 4); memcpy(&bb, &v->b, 4); memcpy(&ba, &v->a, 4);
                        if ((br ^ lr) | (bg ^ lg) | (bb ^ lb) | (ba ^ la)) {
                            unsigned r, g, bb_, a;
                            if (chan == 3) { r = g = bb_ = t ? col_mod(v->a) : col8(v->a); }
                            else if (t) { r = col_mod(v->r); g = col_mod(v->g); bb_ = col_mod(v->b); }
                            else { r = col8(v->r); g = col8(v->g); bb_ = col8(v->b); }
                            a = (chan < 0 || chan == 3) ? a_gs(v->a) : a_gs(chan == 0 ? v->r : chan == 1 ? v->g : v->b);
                            lrgba = GS_SETREG_RGBAQ(r, g, bb_, a, 0);
                            lr = br; lg = bg; lb = bb; la = ba;
                        }
                        AD(p, GS_RGBAQ, lrgba);
                        if (t) {
                            int iu = (int)((v->u - t->uoff) * t->uscale * 16.0f), iv = (int)((v->v - t->voff) * t->uscale * 16.0f);
                            if (iu < 0) iu = 0;
                            if (iv < 0) iv = 0;
                            if (iu > 16383) iu = 16383;
                            if (iv > 16383) iv = 16383;
                            AD(p, GS_UV, GS_SETREG_UV(iu, iv));
                        }
                        if (s_fog) AD(p, GS_FOG, 0);
                        AD(p, GS_XYZ2, GS_SETREG_XYZ2((unsigned)((int)(x * 16.0f) + s_gs->OffsetX),
                                                      (unsigned)((int)(y * 16.0f) + s_gs->OffsetY), 0));
                    }
                    s_st.tris++;
                }
                off += n;
            }
        }
    }
}
/* Виділяє тег A+D з регістром PRIM (EOP=0) і за ним пакет GIF REGLIST (FLG=1) з EOP=1 і NLOOP=nvert — одним
 * виділенням, щоб між PRIM і вершинами нічого не вклинилось. PRIM — окремим A+D, а не полем PRE тегу: PRE діє лише
 * в режимі PACKED, у REGLIST GS його ігнорує (на консолі вершини малювались із PRIM попереднього примітива).
 * GIF_AD у gsKit_heap_alloc вимикає злиття тегів gsKit, тож gsKit не чіпає наші GIFtag. */
static u64 * __attribute__((noinline)) reglist_begin(int nvert, int per, u64 prim, u64 regs) {
    int nwords = nvert * per;
    int qwc = (nwords + 1) >> 1;
    u64 *p;
    if (nvert > 32767 || qwc + 3 > 4096 || !queue_room((unsigned)(qwc + 3) * 16u)) {
        s_queue_drops++;
        return 0;
    }
    /* дані: 1 QW PRIM + 1 QW тегу REGLIST + qwc QW вершин; перший тег (A+D) gsKit додає сам */
    p = (u64 *)gsKit_heap_alloc(s_gs, qwc + 2, (qwc + 2) * 16, GIF_AD);
    *p++ = (u64)1 | ((u64)1 << 60);   /* NLOOP=1, EOP=0, PRE=0, FLG=0 (PACKED), NREG=1 */
    *p++ = GIF_AD;
    AD(p, GS_PRIM, prim);
    *p++ = (u64)(unsigned)nvert | ((u64)1 << 15) | ((u64)1 << 58) | ((u64)(unsigned)per << 60);
    *p++ = regs;
    return p;
}
/* Увесь пакет — у кількох пакетах GIF REGLIST (FLG=1, PRE=1): по 8 байт на регістр замість 16 в A+D
 * (−50 % записів у некешований UCAB і трафіку DMA GIF). Значення регістрів ті самі, що й в emit_poly. */
/* Слова GIF однієї вершини (колір, UV, XYZ2) — ті самі вирази, що й у загальному циклі batch_emit_range.
 * lc — кеш кольору попередньої вершини (біти float); з always_inline і локальним lc усе лишається в регістрах. */
typedef struct { unsigned r, g, b, a; u64 rgba; } LastCol;
static inline __attribute__((always_inline)) void pv_words(const PV *v, const GsTexBind *t, int chan, float uoff,
                                                           float voff, float uscale, int ox, int oy, LastCol *lc,
                                                           u64 *rgba, u64 *uv, u64 *xyz) {
    float x = v->x < GUARD_LO ? GUARD_LO : v->x > GUARD_HI ? GUARD_HI : v->x;
    float y = v->y < GUARD_LO ? GUARD_LO : v->y > GUARD_HI ? GUARD_HI : v->y;
    unsigned br, bg, bb, ba;
    memcpy(&br, &v->r, 4); memcpy(&bg, &v->g, 4); memcpy(&bb, &v->b, 4); memcpy(&ba, &v->a, 4);
    if ((br ^ lc->r) | (bg ^ lc->g) | (bb ^ lc->b) | (ba ^ lc->a)) {
        unsigned r, g, b_, a;
        if (chan == 3) { r = g = b_ = t ? col_mod(v->a) : col8(v->a); }
        else if (t) { r = col_mod(v->r); g = col_mod(v->g); b_ = col_mod(v->b); }
        else { r = col8(v->r); g = col8(v->g); b_ = col8(v->b); }
        a = (chan < 0 || chan == 3) ? a_gs(v->a) : a_gs(chan == 0 ? v->r : chan == 1 ? v->g : v->b);
        lc->rgba = GS_SETREG_RGBAQ(r, g, b_, a, 0);
        lc->r = br; lc->g = bg; lc->b = bb; lc->a = ba;
    }
    *rgba = lc->rgba;
    if (t) {
        int iu = (int)((v->u - uoff) * uscale * 16.0f), iv = (int)((v->v - voff) * uscale * 16.0f);
        if (iu < 0) iu = 0;
        if (iv < 0) iv = 0;
        if (iu > 16383) iu = 16383;
        if (iv > 16383) iv = 16383;
        *uv = GS_SETREG_UV(iu, iv);
    } else *uv = 0;
    *xyz = GS_SETREG_XYZ2((unsigned)((int)(x * 16.0f) + ox), (unsigned)((int)(y * 16.0f) + oy), 0);
}

/* многокутники [k, kend) пакета; off — індекс першої вершини многокутника k у s_bv */
static void batch_emit_range(const GsTexBind *t, int chan, int k, int kend, int off) {
    int fog, per;
    u64 prim, regs;
    float uoff, voff, uscale;
    int ox, oy, quad4;
    if (plat_gs_opt_off & 32u) { batch_emit_range_ad(t, chan, k, kend, off); return; }
    fog = s_fog;
    per = (t ? 3 : 2) + (fog ? 1 : 0);
    prim = GS_SETREG_PRIM(3, 1, t ? 1 : 0, fog ? 1 : 0, 1, 0, 1, 0, 0);
    if (t) regs = fog ? ((u64)GS_RGBAQ | ((u64)GS_UV << 4) | ((u64)GS_FOG << 8) | ((u64)GS_XYZ2 << 12))
                      : ((u64)GS_RGBAQ | ((u64)GS_UV << 4) | ((u64)GS_XYZ2 << 8));
    else   regs = fog ? ((u64)GS_RGBAQ | ((u64)GS_FOG << 4) | ((u64)GS_XYZ2 << 8))
                      : ((u64)GS_RGBAQ | ((u64)GS_XYZ2 << 4));
    uoff = t ? t->uoff : 0.0f;
    voff = t ? t->voff : 0.0f;
    uscale = t ? t->uscale : 0.0f;
    ox = s_gs->OffsetX;
    oy = s_gs->OffsetY;
    quad4 = !(plat_gs_opt_off & 134217728u);
    while (k < kend) {
        int j = k, nvert = 0;
        u64 *p;
        /* скільки многокутників уміщається в один пакет (до 4096 QW = 8192 слів у черзі) */
        while (j < kend && (nvert + (s_bc[j] - 2) * 3) * per < 7990) { nvert += (s_bc[j] - 2) * 3; j++; }
        if (j == k) { emit_poly(&s_bv[off], s_bc[k], t, chan); off += s_bc[k]; k++; continue; }
        p = reglist_begin(nvert, per, prim, regs);
        if (!p) {
            for (; k < j; k++) off += s_bc[k];
            continue;
        }
        {
            /* колір попередньої вершини — бітами float (цілі завантаження й одне розгалуження замість чотирьох
             * порівнянь FPU). Ті самі біти — те саме значення, тож і той самий результат; інші біти з тим самим
             * значенням (±0) лише перераховуються. Початкові біти — −1.0f, як і раніше (колір вершини ≥ 0). */
            unsigned lr = 0xBF800000u, lg = 0xBF800000u, lb = 0xBF800000u, la = 0xBF800000u;
            u64 lrgba = 0;
            for (; k < j; k++) {
                const PV *poly = &s_bv[off];
                int n = s_bc[k], q;
                if (n == 4 && quad4) {
                    /* R1.9.6 п.5: чотирикутник (злитий квад, quad_merge) — віяло (0,1,2),(0,2,3): слова чотирьох вершин
                     * рахуються один раз і тримаються в регістрах, а не шість разів (вершини 0 і 2 — двічі). Ті самі
                     * значення в тому самому порядку — пакет GIF побітно той самий. Варіант із масивом слів на весь
                     * пакет відхилено (+82 мкс, R1.9.6). --opt-off 134217728 — колишнє. */
                    LastCol lc = { lr, lg, lb, la, lrgba };
                    u64 c0, c1, c2, c3, t0, t1, t2, t3, z0, z1, z2, z3;
                    pv_words(&poly[0], t, chan, uoff, voff, uscale, ox, oy, &lc, &c0, &t0, &z0);
                    pv_words(&poly[1], t, chan, uoff, voff, uscale, ox, oy, &lc, &c1, &t1, &z1);
                    pv_words(&poly[2], t, chan, uoff, voff, uscale, ox, oy, &lc, &c2, &t2, &z2);
                    pv_words(&poly[3], t, chan, uoff, voff, uscale, ox, oy, &lc, &c3, &t3, &z3);
                    lr = lc.r; lg = lc.g; lb = lc.b; la = lc.a; lrgba = lc.rgba;
#define Q4_PUT(c_, t_, z_) do { *p++ = (c_); if (t) *p++ = (t_); if (fog) *p++ = 0; *p++ = (z_); } while (0)
                    Q4_PUT(c0, t0, z0); Q4_PUT(c1, t1, z1); Q4_PUT(c2, t2, z2);
                    Q4_PUT(c0, t0, z0); Q4_PUT(c2, t2, z2); Q4_PUT(c3, t3, z3);
#undef Q4_PUT
                    s_st.tris += 2;
                    off += 4;
                    continue;
                }
                for (q = 1; q + 1 < n; q++) {
                    const PV *tv[3] = { &poly[0], &poly[q], &poly[q + 1] };
                    int i;
                    for (i = 0; i < 3; i++) {
                        const PV *v = tv[i];
                        float x = v->x < GUARD_LO ? GUARD_LO : v->x > GUARD_HI ? GUARD_HI : v->x;
                        float y = v->y < GUARD_LO ? GUARD_LO : v->y > GUARD_HI ? GUARD_HI : v->y;
                        unsigned br, bg, bb, ba;
                        memcpy(&br, &v->r, 4); memcpy(&bg, &v->g, 4); memcpy(&bb, &v->b, 4); memcpy(&ba, &v->a, 4);
                        if ((br ^ lr) | (bg ^ lg) | (bb ^ lb) | (ba ^ la)) {   /* колір як в emit_poly */
                            unsigned r, g, bb_, a;
                            if (chan == 3) { r = g = bb_ = t ? col_mod(v->a) : col8(v->a); }
                            else if (t) { r = col_mod(v->r); g = col_mod(v->g); bb_ = col_mod(v->b); }
                            else { r = col8(v->r); g = col8(v->g); bb_ = col8(v->b); }
                            a = (chan < 0 || chan == 3) ? a_gs(v->a) : a_gs(chan == 0 ? v->r : chan == 1 ? v->g : v->b);
                            lrgba = GS_SETREG_RGBAQ(r, g, bb_, a, 0);
                            lr = br; lg = bg; lb = bb; la = ba;
                        }
                        *p++ = lrgba;
                        if (t) {
                            int iu = (int)((v->u - uoff) * uscale * 16.0f), iv = (int)((v->v - voff) * uscale * 16.0f);
                            if (iu < 0) iu = 0;
                            if (iv < 0) iv = 0;
                            if (iu > 16383) iu = 16383;
                            if (iv > 16383) iv = 16383;
                            *p++ = GS_SETREG_UV(iu, iv);
                        }
                        if (fog) *p++ = 0;
                        *p++ = GS_SETREG_XYZ2((unsigned)((int)(x * 16.0f) + ox),
                                              (unsigned)((int)(y * 16.0f) + oy), 0);
                    }
                    s_st.tris++;
                }
                off += n;
            }
            if ((nvert * per) & 1) *p++ = 0;
        }
    }
}

static void batch_emit(const GsTexBind *t, int chan) { batch_emit_range(t, chan, 0, s_bnp, 0); }

/* Малювання пакета на GS з поточним змішуванням. t_ch — прив'язки текстури з альфою каналу 0..2
 * (для T8 — варіант CLUT) або NULL, якщо текстури немає / варіант неможливий. tex_grey — усі кольори
 * текстури сірі (або текстури немає). */
/* Площина P (точна альфа D3D8 для рендер-цілей, D-69): прив'язка текстури з RGB = альфа (варіант CLUT 3)
 * для поточного пакета; s_pbind_ok = 0 — джерело не має такого варіанта (CT32, поверхні), P стає недійсною. */
static const GsTexBind *s_pbind;
static int s_pbind_ok;
static void gs_draw_batch_s(const GsTexBind *t, const GsTexBind *t_ch[3], int tex_grey);
static void p_pass(void);
static int s_src_abin;   /* джерело пакета має лише альфу 0 / 1 (одноколірне або tex_abin); 0 — невідомо */
static int s_psc_on, s_psc[4];   /* ножиці проходу P / перенесення каналу замість s_sc (p_batch_prep) */
static int rt_batch_prep(int src_abin, int p_ok);
static void gs_draw_batch(const GsTexBind *t, const GsTexBind *t_ch[3], int tex_grey) {
    if (s_bnp) {
        int pm = target_is_rt() ? rt_batch_prep(s_src_abin, s_pbind_ok) : 0;
        gs_draw_batch_s(t, t_ch, tex_grey);
        if (target_is_rt() && pm != 2) p_pass();
        s_psc_on = 0;
    }
    s_pbind = 0; s_pbind_ok = 0;   /* і при порожньому пакеті: s_pbind може вказувати на локальну змінну викликача */
    s_src_abin = 0;
}
static void gs_draw_batch_s(const GsTexBind *t, const GsTexBind *t_ch[3], int tex_grey) {
    u64 alpha[1];
    int mode, k, grey;
    if (!s_bnp) return;
    if (gs_blend_passes(s_blend_src, s_blend_dst, alpha, &mode) == 1) {
        set_test(target_is_rt() && zero_alpha_identity(s_blend_src, s_blend_dst));
        set_alpha(alpha[0]);
        if (t) set_tex(t);
        batch_emit(t, -1);
        return;
    }
    set_test(target_is_rt());   /* проходи по каналах: As = 0 — канал джерела 0, кадр не змінюється */
    if (t && (!t_ch || !t_ch[0])) {
        /* [R1.7-open] D-67: колір джерела з текстури CT32 / поверхні в альфу GS напряму не переноситься
         * (потрібна переінтерпретація пам'яті, «channel shuffle»). Поки не малюємо, а не підміняємо
         * іншим змішуванням. Головний випадок — освітлення: draw_surface(surf1) з bm_subtract. */
        static int seen;
        once("src-colour blend with CT32/surface source skipped (D-67)", &seen);
        return;
    }
    /* Сіре джерело (r = g = b у вершин і текстури): канали однакові — один прохід з альфою = сірий
     * (результат той самий, що й трьох проходів). Альфа кадру маскується, як і в проходах по каналах. */
    grey = tex_grey && batch_grey();
    for (k = 0; k < (grey ? 1 : 3); k++) {
        u64 msk = grey ? 0xFF000000ull : (0xFF000000ull | (0x00FFFFFFull & ~(0xFFull << (8 * k))));
        emit_target_regs(msk);
        if (mode == 3) set_alpha(ALPHA_REG(AB_CS, AB_ZERO, C_AS, AB_CD, 0));
        else set_alpha(ALPHA_REG(AB_ZERO, AB_CD, C_AS, AB_CD, 0));
        if (t) set_tex(t_ch[k]);
        /* альфа вершини = канал k кольору вершини; для текстури варіант CLUT дає At = канал k
         * текселя, MODULATE: As = At·Av — канал k кольору джерела */
        batch_emit(t ? t_ch[k] : 0, k);
        s_st.passes++;
    }
    emit_target_regs(0);
    if (mode == 2) {   /* + Cs·As */
        set_alpha(ALPHA_REG(AB_CS, AB_ZERO, C_AS, AB_CD, 0));
        if (t) set_tex(t);
        batch_emit(t, -1);
        s_st.passes++;
    }
}
/* Той самий пакет — у площину P поточної рендер-цілі: колір = альфа джерела, те саме змішування.
 * Тоді P.RGB = As·Fs + Pd·Fd — формула альфи D3D8 для цієї пари факторів (фактори «колір джерела»
 * для альфа-каналу D3D8 беруть альфу — тут колір джерела і є альфою). Туман на альфу не впливає. */
static void p_pass(void) {
    Surf *S = &s_surf[s_target];
    u64 al[1], reg, *p;
    int mode, fog = s_fog;
    S->alpha_dirty = 1;
    if (!S->paddr || !S->p_valid) return;
    if (!s_pbind_ok) {
        static int seen;
        once("surface alpha plane: source without alpha->rgb variant (alpha approximate, D-69)", &seen);
        S->p_valid = 0;
        return;
    }
    if (gs_blend_passes(s_blend_src, s_blend_dst, al, &mode) == 1) reg = al[0];
    else if (mode == 1) reg = ALPHA_REG(AB_ZERO, AB_CD, C_AS, AB_CD, 0);
    else if (mode == 2) reg = ALPHA_REG(AB_CS, AB_CD, C_AS, AB_CD, 0);
    else reg = ALPHA_REG(AB_CS, AB_ZERO, C_AS, AB_CD, 0);
    p = ad_begin(3);
    AD(p, GS_FRAME_1, GS_SETREG_FRAME(S->paddr / 8192, S->fbw, GS_PSM_CT32, 0));
    {
        const int *sc = s_psc_on ? s_psc : s_sc;
        AD(p, GS_SCISSOR_1, GS_SETREG_SCISSOR(sc[0], sc[2] - 1, sc[1], sc[3] - 1));
    }
    AD(p, GS_TEXFLUSH, 0);
    set_test(0);
    set_alpha(reg);
    s_fog = 0;
    if (s_pbind) set_tex(s_pbind);
    batch_emit(s_pbind, 3);
    s_fog = fog;
    emit_target_regs(0);
    s_st.passes++;
}

/* Один многокутник (тайли програмних поверхонь) */
static void gs_draw(const PV *poly, int n, const GsTexBind *t, const GsTexBind *t_ch[3]) {
    batch_reset();
    batch_add(poly, n);
    s_pbind = 0; s_pbind_ok = (t == 0);
    gs_draw_batch(t, t_ch, t == 0);
}
/* Усі вершини з одного боку за межею scissor (із запасом 1 піксель) — многокутник не дає жодного пікселя:
 * його можна не надсилати в GS (GM малює всі інстанси кімнати, а draw_sprite_tiled заповнює всю кімнату,
 * а не вид — розгортка sprScanlines у туторіалі 640×480 проти виду 399×255). */
static int outside_scissor(const PV *p, int n) {
    float x0 = (float)s_sc[0] - 1.0f, y0 = (float)s_sc[1] - 1.0f, x1 = (float)s_sc[2] + 1.0f, y1 = (float)s_sc[3] + 1.0f;
    float mnx, mxx, mny, mxy;
    int k;
    if (n <= 0) return 1;   /* як раніше: без вершин l = r = t = b = 1 */
    /* «усі x < x0» ⟺ max x < x0 тощо — ті самі рішення, порівнянь 4 на многокутник (min.s / max.s на EE) */
    mnx = mxx = p[0].x; mny = mxy = p[0].y;
    for (k = 1; k < n; k++) {
        mnx = fminf(mnx, p[k].x); mxx = fmaxf(mxx, p[k].x);
        mny = fminf(mny, p[k].y); mxy = fmaxf(mxy, p[k].y);
    }
    return mxx < x0 || mnx > x1 || mxy < y0 || mny > y1;
}
/* Трикутник у пакет: відсікання guard band лише якщо потрібне; uv — відсікання прямокутником шматка */
static void add_tri(const PV *a, const PV *b, const PV *c, const float *uv) {
    PV poly[MAXPOLY];
    int m = 3;
    if (!uv) {
        /* звичайний випадок: ті самі рішення, що outside_scissor / guard_inside нижче (min / max не залежать від
         * порядку), але без проміжної копії многокутника й виклику memcpy (batch_add) */
        float mnx = fminf(a->x, fminf(b->x, c->x)), mxx = fmaxf(a->x, fmaxf(b->x, c->x));
        float mny = fminf(a->y, fminf(b->y, c->y)), mxy = fmaxf(a->y, fmaxf(b->y, c->y));
        if (mxx < (float)s_sc[0] - 1.0f || mnx > (float)s_sc[2] + 1.0f || mxy < (float)s_sc[1] - 1.0f || mny > (float)s_sc[3] + 1.0f) {
            s_st.culled_tris++;
            return;
        }
        if (mnx >= GUARD_LO && mxx <= GUARD_HI && mny >= GUARD_LO && mxy <= GUARD_HI) {
            if ((s_bnv + 3 > BATCH_V || s_bnp == BATCH_P) && (!batch_grow() || s_bnv + 3 > BATCH_V || s_bnp == BATCH_P))
                return;   /* = batch_add, що повертає 0 */
            s_bv[s_bnv] = *a; s_bv[s_bnv + 1] = *b; s_bv[s_bnv + 2] = *c;
            s_bnv += 3;
            s_bc[s_bnp++] = 3;
            return;
        }
    }
    poly[0] = *a; poly[1] = *b; poly[2] = *c;
    if (outside_scissor(poly, 3)) { s_st.culled_tris++; return; }
    if (uv) m = clip_rect(poly, m, 2, uv[0], uv[1], uv[2], uv[3]);
    if (m >= 3 && !guard_inside(poly, m)) m = clip_rect(poly, m, 0, GUARD_LO, GUARD_LO, GUARD_HI, GUARD_HI);
    batch_add(poly, m);
}

/* =================================================================== перенесення каналу в альфу
 * Пам'ять рендер-цілі CT32, прочитана як PSMT8 (TBP той самий, TBW_T8 = 2·FBW), дає доступ до окремих
 * байтів пікселя: байт k пікселя (x, y) лежить у текселі
 *   u = 16·bx + 8·(k>>1) + ((cx + 4·(((cy>>1) ^ k) & 1)) & 7),  v = 16·by + 4·(cy>>1) + (cy&1) + 2·(k&1)
 * (bx, by — блок 8×8, cx, cy — піксель у блоці). Формулу перевірено перебором на моделі пам'яті GS
 * (src/platform/gssim, таблиці PCSX2 GSTables.cpp): 0 невідповідностей на 432×288, 448×320, 640×480.
 * Спрайти з цією вибіркою і CLUT «індекс → альфа» пишуть байт k у альфу цілі (FBMSK лишає RGB):
 * 6 спрайтів на блок. Пакет будується раз на (розмір, k) і ставиться в чергу як DMA REF. */
#define SHUF_CACHE 8
/* Пакет 432x272 — ~344 КБ. Кеш без звільнення тримав пакети розмірів попередніх кімнат (меню 400x320,
 * туторіал 432x288) — на PS2 бракувало RAM на пакет кімнати сну, і освітлення мовчки пропускалося.
 * Тож пакет, не потрібний SHUF_IDLE кадрів, звільняється в plat_frame_begin (DMA його кадрів уже завершено). */
#define SHUF_IDLE 60
/* Кожен рядок блоків — окреме виділення (≈ 10 КБ, свій GIF-тег і REF). Одним шматком (300–376 КБ) пакет щокімнати звільнявся і
 * просив місце знову, а суцільного вже не було: купа росла на 304 КБ за кімнату, і за 1.5 години гри RAM скінчилася (play24,
 * 2026-12-29: 8.4 → 18.6 МБ, зайнято 7.5). row[by] — те, що дав malloc; дані — з SHUF_AL; qw[by] — розмір рядка. */
typedef struct { int w, h, k, nby; long last; u64 *row[64]; unsigned short qw[64]; } ShufPkt;
#define SHUF_AL(p) ((u64 *)(((uintptr_t)(p) + 15u) & ~(uintptr_t)15u))   /* DMA REF — межа 16 байтів */
static ShufPkt s_shuf[SHUF_CACHE];
static unsigned s_idclut_addr;          /* CLUT: індекс i → (0, 0, 0, альфа i у шкалі GS) */
static unsigned *s_idclut_mem;          /* 2 таблиці: [0..255] — «індекс → альфа», [256..511] — для s_aclut_addr */
static unsigned s_aclut_addr;           /* CLUT: індекс i (альфа RT у шкалі GS) → сірий tex_alpha_from_gs(i) (p_rebuild_rect) */
static int s_idclut_uploaded;

static void queue_ref(const void *pkt, unsigned qwc) {
#ifdef _EE
    u64 *p;
    if (!queue_room(64)) { s_queue_drops++; return; }
    p = (u64 *)gsKit_heap_alloc_dma(s_gs, 1, 16);
    p[0] = DMA_TAG(qwc, 0, DMA_REF, 0, (u32)pkt, 0);
    p[1] = 0;
#else
    if (!queue_room(64)) { s_queue_drops++; return; }
    gssim_queue_ref(s_gs, pkt, qwc);
#endif
}

static HM_TAIL void shuf_free(ShufPkt *e) {
    int by;
    for (by = 0; by < e->nby; by++) free(e->row[by]);
    e->nby = 0;
}
static void shuf_release_idle(void) {
    int i;
    for (i = 0; i < SHUF_CACHE; i++)
        if (s_shuf[i].nby && s_pf - s_shuf[i].last > SHUF_IDLE) shuf_free(&s_shuf[i]);
}
/* Рядки пакета e (w, h, k задано) → 1; бракує RAM — 0, і нічого не лишилось */
static HM_TAIL int shuf_rows(ShufPkt *e, int nbx, int nby) {
    int by, r;
    for (by = 0; by < nby; by++) {
        unsigned n = 0;
        for (r = 0; r < 4; r++) if (by * 8 + 2 * r < e->h) n += (unsigned)nbx * ((((r ^ e->k) & 1)) ? 2u : 1u);
        e->qw[by] = (unsigned short)(1u + 2u * n);   /* GIF-тег і 2 qw на спрайт; ≤ 64 · 6 спрайтів */
        if (!(e->row[by] = (u64 *)malloc(e->qw[by] * 16u + 15u))) { e->nby = by; shuf_free(e); return 0; }
    }
    e->nby = nby;
    return 1;
}

static const ShufPkt *shuf_packet(int w, int h, int k) {
    int i, bx, by, r, nbx = (w + 7) / 8, nby = (h + 7) / 8;
    u64 *p;
    ShufPkt *e = 0;
    for (i = 0; i < SHUF_CACHE; i++)
        if (s_shuf[i].nby && s_shuf[i].w == w && s_shuf[i].h == h && s_shuf[i].k == k) { s_shuf[i].last = s_pf; return &s_shuf[i]; }
    for (i = 0; i < SHUF_CACHE; i++) if (!s_shuf[i].nby) { e = &s_shuf[i]; break; }
    if (!e) {   /* витісняємо найдавніший, але не той, що вже стоїть у DMA цього кадру / Step */
        for (i = 0; i < SHUF_CACHE; i++) if (s_shuf[i].last < s_pin_pf && (!e || s_shuf[i].last < e->last)) e = &s_shuf[i];
        if (!e) return 0;
        shuf_free(e);
    }
    if (nby > 64) return 0;   /* rt_shuffle — лише поверхні до 512 */
    e->w = w; e->h = h; e->k = k; e->last = s_pf;
    if (!shuf_rows(e, nbx, nby)) {   /* бракує RAM: звільнити всі пакети, не потрібні поточному DMA, і повторити */
        for (i = 0; i < SHUF_CACHE; i++) if (s_shuf[i].nby && s_shuf[i].last < s_pin_pf) shuf_free(&s_shuf[i]);
        if (!shuf_rows(e, nbx, nby)) {
            static int seen;
            gm_alloc_fail("shuffle packet", (unsigned long)nbx * (unsigned long)nby * 192ul);
            if (!seen) { seen = 1; printf("[gs] shuffle packet %dx%d k=%d: out of memory\n", w, h, k); }
            return 0;
        }
    }
#define SPR(x0, y0, x1, y1, u0, v0) do { \
        *p++ = GS_SETREG_UV((u0) * 16, (v0) * 16); \
        *p++ = GS_SETREG_XYZ2((unsigned)((x0) * 16 + s_gs->OffsetX), (unsigned)((y0) * 16 + s_gs->OffsetY), 0); \
        *p++ = GS_SETREG_UV(((u0) + (x1) - (x0)) * 16, ((v0) + (y1) - (y0)) * 16); \
        *p++ = GS_SETREG_XYZ2((unsigned)((x1) * 16 + s_gs->OffsetX), (unsigned)((y1) * 16 + s_gs->OffsetY), 0); \
        } while (0)
    for (by = 0; by < nby; by++) {
        unsigned rs = (e->qw[by] - 1u) / 2u;
        p = SHUF_AL(e->row[by]);
        *p++ = (u64)rs | ((u64)1 << 46) | ((u64)GS_SETREG_PRIM(6, 0, 1, 0, 0, 0, 1, 0, 0) << 47) | ((u64)1 << 58) | ((u64)4 << 60);
        *p++ = 0x5353ull;   /* REGLIST: UV, XYZ2, UV, XYZ2 */
        for (r = 0; r < 4; r++) {
            int y0 = by * 8 + 2 * r, v0 = 16 * by + 4 * r + 2 * (k & 1);
            if (y0 >= h) continue;
            for (bx = 0; bx < nbx; bx++) {
                int x0 = bx * 8, ub = 16 * bx + 8 * (k >> 1);
                if (!(((r ^ k) & 1))) SPR(x0, y0, x0 + 8, y0 + 2, ub, v0);
                else { SPR(x0, y0, x0 + 4, y0 + 2, ub + 4, v0); SPR(x0 + 4, y0, x0 + 8, y0 + 2, ub, v0); }
            }
        }
    }
#undef SPR
#ifdef _EE
    FlushCache(0);   /* пакет читає DMA: з кешу даних — у пам'ять */
#endif
    return e;
}

/* Лише рядки блоків пакета, що перетинають [y0, y1) (решту однаково відкинули б ножиці) */
static void shuf_ref_rows(const ShufPkt *sp, int y0, int y1) {
    int by = y0 / 8, b1 = (y1 + 7) / 8;
    if (by < 0) by = 0;
    if (b1 > sp->nby) b1 = sp->nby;
    for (; by < b1; by++) queue_ref(SHUF_AL(sp->row[by]), sp->qw[by]);
}
/* Байт k рендер-цілі src (CT32, той самий розмір і FBW, що в dst) → альфа dst. RGB dst не змінюється. */
static void gsc(int cat);
static void rt_shuffle(const Surf *dst, unsigned src_addr, int k) {
    const ShufPkt *sp;
    u64 *p;
    s_rt_epoch++;   /* змінює альфу RT */
    gsc(4);   /* GSC_LIGHT: перенесення каналу в альфу (освітлення, D-67) */
    if (dst->w > 512 || dst->h > 512) { static int seen; once("channel shuffle for surface > 512 px", &seen); return; }
    if (!s_idclut_uploaded) {
        upload(s_idclut_mem, 16, 16, s_idclut_addr, GS_PSM_CT32, 1, GS_CLUT_PALLETE);
        upload(s_idclut_mem + 256, 16, 16, s_aclut_addr, GS_PSM_CT32, 1, GS_CLUT_PALLETE);
        s_idclut_uploaded = 1;
    }
    if (!(sp = shuf_packet(dst->w, dst->h, k))) return;
    p = ad_begin(9);
    AD(p, GS_TEXFLUSH, 0);
    AD(p, GS_FRAME_1, GS_SETREG_FRAME(dst->addr / 8192, dst->fbw, GS_PSM_CT32, 0x00FFFFFFull));
    AD(p, GS_SCISSOR_1, s_psc_on ? GS_SETREG_SCISSOR(s_psc[0], s_psc[2] - 1, s_psc[1], s_psc[3] - 1)
                                 : GS_SETREG_SCISSOR(0, dst->w - 1, 0, dst->h - 1));
    AD(p, GS_TEST_1, GS_SETREG_TEST(0, 0, 0, 0, 0, 0, 1, 1));
    AD(p, GS_TEX0_1, GS_SETREG_TEX0(src_addr / 256, dst->fbw * 2, GS_PSM_T8, 10, 10, 1, 0, s_idclut_addr / 256, GS_PSM_CT32, 0, 0, 1));
    AD(p, GS_TEX1_1, GS_SETREG_TEX1(0, 0, 0, 0, 0, 0, 0));
    AD(p, GS_CLAMP_1, GS_SETREG_CLAMP(1, 1, 0, 0, 0, 0));
    AD(p, GS_RGBAQ, GS_SETREG_RGBAQ(128, 128, 128, 128, 0));
    AD(p, GS_PRIM, GS_SETREG_PRIM(6, 0, 1, 0, 0, 0, 1, 0, 0));
    if (s_psc_on) shuf_ref_rows(sp, s_psc[1], s_psc[3]);   /* перенесення лише в області d (p_batch_prep) */
    else shuf_ref_rows(sp, 0, sp->h);
    p = ad_begin(1);
    AD(p, GS_TEXFLUSH, 0);
    s_cur_tex0 = s_cur_clamp = s_cur_tex1 = s_cur_test = ~0ull;
    s_st.passes++;
}

/* Площина P лише там, де вона потрібна (R1.9.2, меню: шлейф назви — до 40 спрайтів sprTitle щокадру в global.surf1,
 * кожен двічі — у ціль і в P, плюс перенесення P.R → альфа перед малюванням поверхні; GS меню 12–13 мс на консолі).
 * Після draw_clear_alpha усієї поверхні з альфою 0 / 1 альфа RT точна й бінарна (dtrack = 1, область d порожня).
 * Пакет bm_normal з альфою вершин 1, без фільтрації, з джерелом лише з альфою 0 / 1 («бінарний») пише в альфу RT
 * те саме, що D3D8: As = 1 → 1·1 + Ad·0 = 1; As = 0 — тест альфи (KEEP) лишає Ad = 0·0 + Ad·1. Тому поза d прохід P
 * не потрібен: там P не оновлюється (застаріла), а альфа RT точна й бінарна. Усередині d (куди малювали небінарне
 * джерело, напр. згладжений шрифт) — прохід P як раніше, лише з ножицями d. Небінарний пакет спершу розширює d до
 * прямокутника, що містить і пакет, і відновлює P у прирості з альфи RT (p_rebuild_rect: 0 → 0, 0x80 → 255 — рівно те,
 * що записали б пропущені проходи, бо поза d альфа бінарна); перенесення P.R → альфа — лише в d. Вміст обох площин
 * усередині d і альфа RT поза d — ті самі, що без пропуску; P поза d нікому не потрібна (rt_download бере там альфу
 * RT). Вимкнення для порівняння — ключ --abin-off (plat_gs_abin_off; вільних бітів --opt-off немає). */
int plat_gs_abin_off;
void plat_gs_abin_counts(unsigned long *skips, unsigned long *rebuilds) { *skips = s_abin_skips; *rebuilds = s_abin_rebuilds + (s_cb_draws << 16); }
static void __attribute__((noinline)) p_rebuild_rect(Surf *S, int x0, int y0, int x1, int y1) {
    const ShufPkt *sp;
    u64 *p;
    if (x0 >= x1 || y0 >= y1) return;
    if (!(sp = shuf_packet(S->w, S->h, 3))) { S->p_valid = 0; S->dtrack = 0; return; }
    if (!s_idclut_uploaded) {
        upload(s_idclut_mem, 16, 16, s_idclut_addr, GS_PSM_CT32, 1, GS_CLUT_PALLETE);
        upload(s_idclut_mem + 256, 16, 16, s_aclut_addr, GS_PSM_CT32, 1, GS_CLUT_PALLETE);
        s_idclut_uploaded = 1;
    }
    s_rt_epoch++;
    gsc(4);
    p = ad_begin(9);
    AD(p, GS_TEXFLUSH, 0);
    AD(p, GS_FRAME_1, GS_SETREG_FRAME(S->paddr / 8192, S->fbw, GS_PSM_CT32, 0xFF000000ull));
    AD(p, GS_SCISSOR_1, GS_SETREG_SCISSOR(x0, x1 - 1, y0, y1 - 1));
    AD(p, GS_TEST_1, GS_SETREG_TEST(0, 0, 0, 0, 0, 0, 1, 1));
    AD(p, GS_TEX0_1, GS_SETREG_TEX0(S->addr / 256, S->fbw * 2, GS_PSM_T8, 10, 10, 1, 0, s_aclut_addr / 256, GS_PSM_CT32, 0, 0, 1));
    AD(p, GS_TEX1_1, GS_SETREG_TEX1(0, 0, 0, 0, 0, 0, 0));
    AD(p, GS_CLAMP_1, GS_SETREG_CLAMP(1, 1, 0, 0, 0, 0));
    AD(p, GS_RGBAQ, GS_SETREG_RGBAQ(128, 128, 128, 128, 0));
    AD(p, GS_PRIM, GS_SETREG_PRIM(6, 0, 1, 0, 0, 0, 1, 0, 0));
    shuf_ref_rows(sp, y0, y1);
    p = ad_begin(1);
    AD(p, GS_TEXFLUSH, 0);
    s_cur_tex0 = s_cur_clamp = s_cur_tex1 = s_cur_test = ~0ull;
    emit_target_regs(0);
    s_st.passes++;
    s_abin_rebuilds++;
}
/* d := найменший прямокутник, що містить d і b; P у прирості — з альфи RT (там вона бінарна) */
static void __attribute__((noinline)) d_grow(Surf *S, const int *b) {
    int n[4], *d = S->d;
    if (d[0] >= d[2]) { n[0] = b[0]; n[1] = b[1]; n[2] = b[2]; n[3] = b[3]; }
    else {
        n[0] = d[0] < b[0] ? d[0] : b[0]; n[1] = d[1] < b[1] ? d[1] : b[1];
        n[2] = d[2] > b[2] ? d[2] : b[2]; n[3] = d[3] > b[3] ? d[3] : b[3];
    }
    if (S->paddr && S->p_valid && S->pstale) {
        if (d[0] >= d[2]) p_rebuild_rect(S, n[0], n[1], n[2], n[3]);
        else {   /* n \ d — до 4 прямокутників */
            p_rebuild_rect(S, n[0], n[1], n[2], d[1]);
            p_rebuild_rect(S, n[0], d[3], n[2], n[3]);
            p_rebuild_rect(S, n[0], d[1], d[0], d[3]);
            p_rebuild_rect(S, d[2], d[1], n[2], d[3]);
        }
    }
    d[0] = n[0]; d[1] = n[1]; d[2] = n[2]; d[3] = n[3];
}
/* Кінець відстеження: P справжня скрізь (перед операцією, що читає або змінює альфу поверхні інакше) */
static void __attribute__((noinline)) d_full(Surf *S) {
    if (S->dtrack) { int b[4] = { 0, 0, S->w, S->h }; d_grow(S, b); }
    S->dtrack = 0;
}
/* Пакет у рендер-ціль з dtrack: 2 — прохід P не потрібен; 1 — прохід P з ножицями s_psc (перетин із d); 0 — як раніше
 * (небінарний пакет: d розширено, P у прирості відновлено). p_ok = 0 — p_pass однаково зробить P недійсною. */
/* Прямокутник пікселів цілі, які пакет s_bv може змінити (із запасом: піксель (i, j) — лише якщо x0 − 1 < i < x1 + 1,
 * те саме для y), у межах ножиць і поверхні; 0 — порожній */
static int batch_bbox(const Surf *S, int *b) {
    int k;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (k = 0; k < s_bnv; k++) {
        float x = s_bv[k].x, y = s_bv[k].y;
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
        if (y < y0) y0 = y;
        if (y > y1) y1 = y;
    }
    b[0] = (int)floorf(x0) - 1; b[1] = (int)floorf(y0) - 1; b[2] = (int)floorf(x1) + 2; b[3] = (int)floorf(y1) + 2;
    if (b[0] < s_sc[0]) b[0] = s_sc[0];
    if (b[1] < s_sc[1]) b[1] = s_sc[1];
    if (b[2] > s_sc[2]) b[2] = s_sc[2];
    if (b[3] > s_sc[3]) b[3] = s_sc[3];
    if (b[0] < 0) b[0] = 0;
    if (b[1] < 0) b[1] = 0;
    if (b[2] > S->w) b[2] = S->w;
    if (b[3] > S->h) b[3] = S->h;
    return b[0] < b[2] && b[1] < b[3];
}
static void rect_union(int *d, const int *b) {
    if (d[0] >= d[2] || d[1] >= d[3]) { d[0] = b[0]; d[1] = b[1]; d[2] = b[2]; d[3] = b[3]; return; }
    if (b[0] < d[0]) d[0] = b[0];
    if (b[1] < d[1]) d[1] = b[1];
    if (b[2] > d[2]) d[2] = b[2];
    if (b[3] > d[3]) d[3] = b[3];
}
static int __attribute__((noinline)) p_batch_prep(Surf *S, const int *b, int src_abin, int p_ok) {
    int k;
    if (!S->paddr || !S->p_valid || !p_ok) { S->dtrack = 0; return 0; }
    if (src_abin && !plat_gs_abin_off && s_blend_src == 5 && s_blend_dst == 6 && !s_interp) {
        /* альфа вершини так, як її отримає GS (a_gs, 0x80 = 1): на EE (FPU з округленням до нуля) 1 може прийти як 0.99999994 */
        for (k = 0; k < s_bnv; k++) if (a_gs(s_bv[k].a) != 128u) break;
        if (k == s_bnv) {
            const int *d = S->d;
            s_psc[0] = b[0] > d[0] ? b[0] : d[0]; s_psc[1] = b[1] > d[1] ? b[1] : d[1];
            s_psc[2] = b[2] < d[2] ? b[2] : d[2]; s_psc[3] = b[3] < d[3] ? b[3] : d[3];
            s_abin_skips++;
            if (b[0] < d[0] || b[1] < d[1] || b[2] > d[2] || b[3] > d[3]) S->pstale = 1;   /* частина пакета поза d */
            if (s_psc[0] >= s_psc[2] || s_psc[1] >= s_psc[3]) return 2;
            s_psc_on = 1;
            return 1;
        }
    }
    d_grow(S, b);
    return 0;
}
/* Пакет у рендер-ціль: область вмісту cb (cb_draw_rect) і площина P (p_batch_prep, якщо dtrack). 2 — пакет не змінює
 * жодного пікселя цілі або прохід P не потрібен; 1 — прохід P з ножицями s_psc; 0 — як раніше. */
static int __attribute__((noinline)) rt_batch_prep(int src_abin, int p_ok) {
    Surf *S = &s_surf[s_target];
    int b[4];
    if (!batch_bbox(S, b)) return 2;
    if (S->cb_ok) rect_union(S->cb, b);
    return S->dtrack ? p_batch_prep(S, b, src_abin, p_ok) : 0;
}

/* =================================================================== текстури гри на GS */
/* Велика текстура ріжеться на шматки, кожен з яких вміщується в пул VRAM: GS має межу 1024 на
 * сторону, а пул після фреймбуферів — 1856 КБ (sprDevolver 1200×768 CT32 = 3.5 МБ). Текстура до
 * 512 КБ і ≤ 1024×1024 — одним шматком; інакше шматки по 256 КБ: CT32 256×256, T8 512×512. */
#define PIECE_SINGLE_MAX (512u * 1024u)
typedef struct {
    int npx, npy, pw, ph;       /* сітка шматків */
    GsSlot *slot;               /* npx·npy */
    GsSlot var[4];              /* варіанти CLUT: 0..2 — альфа = канал R/G/B; 3 — RGB = альфа (площина P) */
    unsigned *var_clut[4];
    int grey;                   /* -1 — невідомо; 1 — усі кольори CLUT сірі (r = g = b) */
    int abin;                   /* -1 — невідомо; 1 — альфа текстури лише 0 або 255 (tex_abin) */
    /* bind_piece, шматок 0 (ширина й висота незмінні): TBW, log2 розмірів і зміщення CLUT для формату bkey − 1
     * (0 — не пораховано). Чисті функції (gsKit_setup_tbw, log2ceil, gsKit_texture_size) — той самий результат. */
    int bkey, btbw, btw, bth;
    unsigned bcoff;
} GsTex;

static int tex_psm(const TexEntry *e) {
    return e->fmt == TEX_FMT_T8 ? GS_PSM_T8 : e->fmt == TEX_FMT_CT24 ? GS_PSM_CT24 : GS_PSM_CT32;
}
/* Байтів VRAM: PSMCT24 лежить у тих самих сторінках, що й PSMCT32 (старший байт слова не використовується) */
static unsigned vram_tex_size(int w, int h, int psm) { return gsKit_texture_size(w, h, psm == GS_PSM_CT24 ? GS_PSM_CT32 : psm); }

static GsTex *gstex_of(TexEntry *e) {
    GsTex *g = (GsTex *)e->plat;
    if (!g) {
        unsigned bytes = vram_tex_size(e->stride, e->h, tex_psm(e));
        g = (GsTex *)calloc(1, sizeof(GsTex));
        if (!g) { gm_alloc_fail("gs texture", (unsigned long)sizeof(GsTex)); return 0; }
        g->grey = -1; g->abin = -1;
        if (e->stride <= 1024 && e->h <= 1024 && bytes <= PIECE_SINGLE_MAX) { g->pw = e->stride; g->ph = e->h; }
        else { g->pw = g->ph = e->fmt == TEX_FMT_T8 ? 512 : 256; }
        g->npx = (e->stride + g->pw - 1) / g->pw;
        g->npy = (e->h + g->ph - 1) / g->ph;
        g->slot = (GsSlot *)calloc((size_t)(g->npx * g->npy), sizeof(GsSlot));
        if (!g->slot) { gm_alloc_fail("gs texture slots", (unsigned long)(g->npx * g->npy) * sizeof(GsSlot)); free(g); return 0; }
        e->plat = g;
    }
    return g;
}

/* Прив'язка шматка (px, py) текстури; за потреби — завантаження. 0 — немає VRAM/пам'яті. */
#ifdef HM_DEBUG
/* Діагностика (HM_DEBUG): які текстури найбільше завантажуються в GS — журнал кожні 60 кадрів. */
static struct { int kind, index; unsigned bytes; } s_uptop[64];
static void uptop_add(int kind, int index, unsigned bytes) {
    int k, lo = 0;
    for (k = 0; k < 64; k++) if (s_uptop[k].bytes && s_uptop[k].kind == kind && s_uptop[k].index == index) { s_uptop[k].bytes += bytes; return; }
    for (k = 1; k < 64; k++) if (s_uptop[k].bytes < s_uptop[lo].bytes) lo = k;
    if (s_uptop[lo].bytes > bytes) return;
    s_uptop[lo].kind = kind; s_uptop[lo].index = index; s_uptop[lo].bytes = bytes;
}
void plat_gs_print_uptop(long frame) {
    int n, k, best;
    printf("[ps2] uptop f=%ld", frame);
    for (n = 0; n < 6; n++) {
        best = -1;
        for (k = 0; k < 64; k++) if (s_uptop[k].bytes && (best < 0 || s_uptop[k].bytes > s_uptop[best].bytes)) best = k;
        if (best < 0) break;
        printf(" %s:%d=%uKB", s_uptop[best].kind == GM_TEX_SPRITE ? (gm_sprites[s_uptop[best].index].name ? gm_sprites[s_uptop[best].index].name : "?") :
               s_uptop[best].kind == GM_TEX_BACKGROUND ? "bg" : "font", s_uptop[best].index, s_uptop[best].bytes / 1024u);
        s_uptop[best].bytes = 0;
    }
    printf("\n");
    memset(s_uptop, 0, sizeof s_uptop);
}
#endif

static HM_TAIL int bind_piece_full(TexEntry *e, int px, int py, GsTexBind *b) {
    GsTex *g = gstex_of(e);
    int pi, x0, y0, w, h, psm = tex_psm(e), was_valid;
    GSTEXTURE tmp;
    GsSlot *sl;
    if (!g) return 0;
    pi = py * g->npx + px;
    x0 = px * g->pw; y0 = py * g->ph;
    w = e->stride - x0 > g->pw ? g->pw : e->stride - x0;
    h = e->h - y0 > g->ph ? g->ph : e->h - y0;
    sl = &g->slot[pi];
    was_valid = sl->valid;
    memset(&tmp, 0, sizeof tmp);
    tmp.Width = (u32)w; tmp.PSM = (u8)psm;
    gsKit_setup_tbw(&tmp);
    if (!sl->valid) {
        unsigned tsz, csz;
        void *mem;
        if (!tex_use(e, s_pf)) return 0;
        /* кандидат CT24 з альфою < 255 після розпакування став CT32 (texstore.h) — формат читається тут */
        psm = tex_psm(e); tmp.PSM = (u8)psm;
        tsz = vram_tex_size(w, h, psm); csz = psm == GS_PSM_T8 ? gsKit_texture_size(16, 16, GS_PSM_CT32) : 0;
        if (!vram_alloc_tex(sl, tsz + csz)) { static int seen; once("texture larger than VRAM pool", &seen); return 0; }
        if (w == e->stride && y0 == 0 && h == e->h) {
            mem = e->pixels;
            upload(mem, w, h, sl->addr, psm, (int)tmp.TBW, psm == GS_PSM_T8 ? GS_CLUT_TEXTURE : GS_CLUT_NONE);
        } else {
            /* шматок: рядки прямо з повного зображення (upload_rows) */
            int bpp = psm == GS_PSM_T8 ? 1 : psm == GS_PSM_CT24 ? 3 : 4;
            if (!upload_rows(e->pixels + ((size_t)y0 * e->stride + x0) * bpp, (unsigned)e->stride * (unsigned)bpp, w, h,
                             sl->addr, psm, (int)tmp.TBW)) {
                static int seen;
                once("texture piece rows not 16-byte aligned", &seen);
                sl->valid = 0;
                return 0;
            }
        }
#ifdef HM_DEBUG
        uptop_add(e->kind, e->index, tsz + csz);
#endif
        if (psm == GS_PSM_T8) upload(e->gs_clut, 16, 16, sl->addr + tsz, GS_PSM_CT32, 1, GS_CLUT_PALLETE);
        s_cur_tex0 = ~0ull;
        /* Надвелика текстура (усі шматки разом більші за кільце текстур; sprDevolver 1200×768 CT32 — 15 шматків,
         * ≈ 3.5 МБ проти ≈ 1.8 МБ кільця): кільце — черга, і при циклічному проході шматків кожного кадру кожен
         * шматок витіснявся раніше, ніж знову потрібен (заставка Devolver: ≈ 3.5 МБ завантажень на кадр, 39 fps).
         * Перші K шматків лишаються резидентними (кільце їх оминає), решта йде потоком через решту кільця: там
         * місце на один шматок і ще 128 КБ іншим текстурам кадру (якщо кільцю не вистачить — vram_alloc_tex
         * повторює без липкості). Пікселі й порядок команд GS ті самі — змінюється лише, що перезавантажується. */
        if (g->npx * g->npy > 1) {
            unsigned cap = s_rt_lo - s_tex_lo, pb = vram_tex_size(g->pw, g->ph, psm) + csz, keep = pb + 128u * 1024u;
            unsigned long total = (unsigned long)pb * (unsigned long)(g->npx * g->npy);
            if (total > cap && cap > keep + pb && (unsigned)pi < (cap - keep) / pb) sl->sticky = 1;
        }
    }
    sl->pin = s_pin_id;
    sl->used_pf = s_pf;
    b->slot = sl; b->psm = psm; b->tbw = (int)tmp.TBW;
    b->tw = log2ceil(w); b->th = log2ceil(h);
    b->w = (e->w - x0) < w ? (e->w - x0) : w; b->h = h;
    b->clut_addr = psm == GS_PSM_T8 ? sl->addr + gsKit_texture_size(w, h, psm) : 0;
    b->uoff = (float)x0; b->voff = (float)y0; b->uscale = 1.0f;
    /* лише коли слот був резидентним на вході: тоді psm не змінювався (tex_use не викликався) і TBW пораховано з ним */
    if (pi == 0 && was_valid) {
        g->btbw = b->tbw; g->btw = b->tw; g->bth = b->th;
        g->bcoff = psm == GS_PSM_T8 ? b->clut_addr - sl->addr : 0;
        g->bkey = psm + 1;
    }
    return 1;
}
/* R1.9.2 (диско, rmHouse3Basement: 453 прив'язки на кадр, усі — резидентний шматок 0; bind_piece + gsKit_texture_size +
 * gsKit_setup_tbw ≈ 5 % Draw плитки): шматок 0 резидентної текстури — збережені TBW, log2 і зміщення CLUT, без обнулення
 * GSTEXTURE і викликів gsKit. Решта полів — ті самі вирази bind_piece_full при x0 = y0 = 0; інакше — bind_piece_full. */
static int bind_piece(TexEntry *e, int px, int py, GsTexBind *b) {
    GsTex *g = (GsTex *)e->plat;
    GsSlot *sl;
    int w, h, psm;
    if (!g || px || py || !g->slot[0].valid || g->bkey != (psm = tex_psm(e)) + 1) return bind_piece_full(e, px, py, b);
    sl = &g->slot[0];
    w = e->stride > g->pw ? g->pw : e->stride;
    h = e->h > g->ph ? g->ph : e->h;
    sl->pin = s_pin_id;
    sl->used_pf = s_pf;
    b->slot = sl; b->psm = psm; b->tbw = g->btbw;
    b->tw = g->btw; b->th = g->bth;
    b->w = e->w < w ? e->w : w; b->h = h;
    b->clut_addr = psm == GS_PSM_T8 ? sl->addr + g->bcoff : 0;
    b->uoff = 0.0f; b->voff = 0.0f; b->uscale = 1.0f;
    return 1;
}

/* Варіант CLUT: альфа = канал ch кольору текселя (для T8; текстура та сама) */
static int bind_variant(TexEntry *e, const GsTexBind *base, int ch, GsTexBind *b) {
    GsTex *g = gstex_of(e);
    GsSlot *sl;
    if (!g) return 0;
    sl = &g->var[ch];
    if (e->fmt != TEX_FMT_T8 || base->uoff != 0.0f || base->voff != 0.0f) return 0;
    if (!sl->valid) {
        int i;
        if (!g->var_clut[ch]) {
            unsigned tmp[256];
            if (!e->clut && !tex_use(e, s_pf)) return 0;
            g->var_clut[ch] = (unsigned *)memalign(64, 1024);
            if (!g->var_clut[ch]) { gm_alloc_fail("variant clut", 1024ul); return 0; }
            for (i = 0; i < 256; i++) {
                unsigned c = e->clut[i];
                unsigned a = c >> 24;
                tmp[i] = ch < 3 ? (c & 0x00FFFFFFu) | (((c >> (8 * ch)) & 255u) << 24) : (a | (a << 8) | (a << 16) | (a << 24));
            }
            tex_make_gs_clut(tmp, g->var_clut[ch]);
        }
        if (!vram_alloc_tex(sl, gsKit_texture_size(16, 16, GS_PSM_CT32))) return 0;
        upload(g->var_clut[ch], 16, 16, sl->addr, GS_PSM_CT32, 1, GS_CLUT_PALLETE);
        s_cur_tex0 = ~0ull;
    }
    sl->pin = s_pin_id;
    *b = *base;
    b->clut_addr = sl->addr;
    return 1;
}

/* =================================================================== поверхні */
/* DEVIATION(D-60): програмні поверхні room×3 зберігаються в 2/3 роздільності (k = 2, рішення 7.2 (б)). */
#define SOFT_MAX_SIDE 1024
#define SOFT_MIN_AREA (256 * 1024)
#define SOFT_FULLRES_AREA (1024 * 1024)
#define SOFT_REDUCED_SCALE (2.0f / 3.0f)

int plat_gs_soft_all;   /* налагодження/вимірювання: усі поверхні програмні */
int plat_gs_tc_slots = -1;          /* -1 — за режимом екрана; інакше кількість слотів кешу тайлів (вимірювання) */
int plat_gs_tex_budget_kb = 2048;   /* бюджет RAM розпакованих текстур (див. plat_gs_init) */

/* DEVIATION(D-72): втрата рендер-цілі під тиском VRAM. objTitle.Create щоразу створює нові surf1..3, не
 * звільняючи старих (витік у коді гри; на ПК непомітний). На PS2 рендер-ціль, що витекла, займає VRAM, нова
 * поверхня меню ставала програмною, і кадр меню тривав 0.4…1.7 с. Тепер, якщо VRAM на рендер-ціль бракує,
 * втрачаються (як при втраті пристрою D3D у GM8: surface_exists → false) рендер-цілі, яких у поточній
 * кімнаті ще не використовували, — найдавніші першими. Код гри перевіряє surface_exists і створює заново. */
static unsigned s_room_epoch = 1;
#if defined(HM_DEBUG) || !defined(_EE)
void ir_room_start(void);   /* запис / відтворення вводу (input_record.h) */
void plat_room_start(void) { s_room_epoch++; ir_room_start(); }
#else
void plat_room_start(void) { s_room_epoch++; }
#endif
/* Номер втраченої поверхні гра ще тримає (global.surf1 тощо) і перевіряє surface_exists. Якби його дістала нова поверхня,
 * код гри писав би в чужу: у rmHotelSuite номер втраченої поверхні меню отримала підлога рівня з кров'ю, і пауза
 * (objPause: draw_clear_alpha у global.surf1) її стирала (гра автора 2026-12-19). Тому такі номери — лише коли інших
 * вільних немає, найдавніше втрачені першими. У раннері поверхні не втрачаються, тож там цього немає. */
static unsigned s_lost_seq[MAX_SURF] HM_BSS_TAIL = { 0 }, s_lost_n HM_BSS_TAIL = 0;
static HM_TAIL void surf_lose(int k) { plat_surface_free(k); s_lost_seq[k] = ++s_lost_n; }
static HM_TAIL int surf_slot(void) {
    int k, best = MAX_SURF;
    for (k = 0; k < MAX_SURF; k++) {
        if (s_surf[k].kind) continue;
        if (!s_lost_seq[k]) return k;
        if (best == MAX_SURF || s_lost_seq[k] < s_lost_seq[best]) best = k;
    }
    return best;
}
static int lose_idle_rt(void) {
    int k, best = -1;
    for (k = 0; k < MAX_SURF; k++)
        if (s_surf[k].kind == 1 && s_surf[k].room_used < s_room_epoch && k != s_target &&
            (best < 0 || s_surf[k].room_used < s_surf[best].room_used)) best = k;
    if (best < 0) return 0;
    printf("[gs] surface id=%d %dx%d lost: VRAM for a new render target (not used in this room)\n", best,
           s_surf[best].w, s_surf[best].h);
    surf_lose(best);
    return 1;
}

/* Те саме правило для RAM (D-72): тайлу програмної поверхні бракує пам'яті — втрачається програмна поверхня,
 * не використана в поточній кімнаті (найдавніша першою). Той самий витік у коді гри: при переході між
 * кімнатами (напр. кімната сну → квартира) нові surf2/surf3 створюються, поки старі ще тримають тайли. */
static int lose_idle_soft(void) {
    int k, best = -1;
    static int flushes;
    for (k = 0; k < MAX_SURF; k++)
        if (s_surf[k].kind == 2 && s_surf[k].room_used < s_room_epoch && k != s_target &&
            (best < 0 || s_surf[k].room_used < s_surf[best].room_used)) best = k;
    if (best < 0) {
        /* Неактивних поверхонь немає, але тайли вже звільнених поверхонь чекають кінця DMA кадру (їх може читати
         * черга): виконати чергу зараз, дочекатися DMA — і звільнити (напр. objSurfacer звільняє старі surf2/3 і
         * одразу запікає нові в тому самому кадрі). Растеризатор тайлів не тримає відкритого пакета GS. */
        if (ss_deferred_count() > 0) {
            int n = ss_deferred_count();
            gs_queue_exec_safe();
            ss_queue_kicked();
            s_owed = 0;
            dmaKit_wait_fast();
            s_pin_pf = s_pf;
            tex_set_pin_from(s_pin_pf);
            ss_free_deferred();
            if (!flushes++) printf("[gs] mid-frame queue flush: freed %d deferred tiles for new ones\n", n);
            return 1;
        }
        if (tex_evict_unpinned(256u * 1024u) > 0) return 1;
        return 0;
    }
    printf("[gs] surface id=%d %dx%d lost: RAM for software surface tiles (not used in this room)\n", best,
           s_surf[best].w, s_surf[best].h);
    surf_lose(best);
    return 1;
}

/* tex_oom_hook: виконати чергу й дочекатися DMA — жоден блок пулу текстур уже не читається (як у lose_idle_soft) */
static HM_TAIL int finish_dma(void) {
    gs_queue_exec_safe();
    ss_queue_kicked();
    s_owed = 0;
    dmaKit_wait_fast();
    s_pin_pf = s_pf;
    tex_set_pin_from(s_pin_pf);
    ss_free_deferred();
    return 1;
}

/* ra_tight_hook: повернути тайли, що чекають кінця DMA; дрібні купки не варті очікування GS */
/* ra_brk_hook (з malloc): тайли, що чекали DMA, і ущільнення решти — низ області тайлів відходить купі. Вказівників на тайли
 * ніхто не тримає: растеризатор сам купу не розтягує (heap_tile). */
static HM_TAIL int brk_reclaim(int step) {
    if (!step) finish_dma();
    else if (!ss_pack_for_heap()) return 0;   /* холодний тайл — у сторінку стиснених, без malloc */
    while (ss_compact()) ;
    return 1;
}
static HM_TAIL int reclaim_deferred(void) { return ss_deferred_count() >= 8 ? finish_dma() : 0; }

/* Те саме правило для місць таблиці поверхонь (D-72, рішення автора 2026-12-18): вихід у меню — game_restart (objPause),
 * а заставка й меню щоразу створюють нові програмні 1920×1440 / 1920×1536 / 640×512, не звільняючи старих; без тиску RAM
 * вони не втрачаються, і таблиця MAX_SURF заповнювалась ≈ на 2 місця за вихід (консоль, R1.9.4) — через ≈ 30 виходів
 * surface_create повертав би −1. Тепер, коли вільного місця немає, втрачається поверхня будь-якого виду, не використана
 * в поточній кімнаті (найдавніша першою). */
static int lose_idle_slot(void) {
    int k, best = -1;
    for (k = 0; k < MAX_SURF; k++)
        if (s_surf[k].kind && s_surf[k].room_used < s_room_epoch && k != s_target &&
            (best < 0 || s_surf[k].room_used < s_surf[best].room_used)) best = k;
    if (best < 0) return 0;
    printf("[gs] surface id=%d %dx%d lost: slot for a new surface (not used in this room)\n", best,
           s_surf[best].w, s_surf[best].h);
    surf_lose(best);
    return 1;
}

/* DEVIATION(D-93): поверхні титрів і плівки з датою (накладка hud_anchor.py: hm_surf_fx) — сховище в gm_surf_fx[0] разів менше */
static HM_TAIL SoftSurf *fx_create(int w, int h) {
    int k = gm_surf_fx[0];
    SoftSurf *s = ss_create(w, h, 0.99999f / (float)k);   /* трохи менше: ceilf не дає зайвого стовпчика й ряду тайлів */
    if (!s) return 0;
    s->scale = 1.0f / (float)k;
    s->fx = gm_surf_fx[1] ? 2 : 1;
    s->fx_y0 = gm_surf_fx[2] / k;
    s->fx_y1 = gm_surf_fx[3] > 0 && gm_surf_fx[3] / k + 1 < s->sh ? gm_surf_fx[3] / k + 1 : s->sh;
    return s;
}
int plat_surface_create(int w, int h) {
    int k;
    Surf *s;
    pend_flush();
    s_rt_epoch++;
    if (w <= 0 || h <= 0) return -1;
    k = surf_slot();
    if (k == MAX_SURF && lose_idle_slot()) k = surf_slot();   /* DEVIATION(D-72): місце таблиці — як VRAM / RAM */
    if (k == MAX_SURF) return -1;
    s_lost_seq[k] = 0;
    s = &s_surf[k];
    memset(s, 0, sizeof *s);
    s->w = w; s->h = h;
    s->room_used = s_room_epoch;
    if (!plat_gs_soft_all && w <= SOFT_MAX_SIDE && h <= SOFT_MAX_SIDE && w * h <= SOFT_MIN_AREA) {
        int fbw = (w + 63) / 64;
        unsigned bytes = (unsigned)fbw * 64u * (unsigned)((h + 31) & ~31) * 4u;
        /* Ціль і площина P. Якщо під P довелося втратити неактивну ціль (D-72), щойно виділену ціль звільнити й
         * виділити обидві заново: інакше нова ціль лишається нижче звільнених блоків, ті не повертаються кільцю
         * текстур (лише блок на межі s_rt_lo) і не зливаються. PS2 після Overdose → меню: ціль меню 560 КБ стала
         * на 0x292000 під ціль rmScore, а та, втрачена під P, лишила 2 × 448 КБ порожніми — пул текстур 264 КБ
         * замість 600, логотип і пальми щокадру витісняли одне одного (мерехтіння, R1.9.6 п.4). Нова ціль ще
         * порожня, тож переставити її нічого не коштує; набір втрачених цілей той самий, що й раніше. */
        int ok, pok = 0;
        for (;;) {
            ok = vram_alloc_rt(bytes, &s->addr);
            while (!ok && lose_idle_rt()) ok = vram_alloc_rt(bytes, &s->addr);
            if (!ok) break;
            pok = vram_alloc_rt(bytes, &s->paddr);
            if (pok) break;
            vram_free_rt(s->addr);
            if (!lose_idle_rt()) {   /* втрачати нічого: ціль без P, як раніше */
                ok = vram_alloc_rt(bytes, &s->addr);
                break;
            }
        }
        if (ok) {
            int prev = s_target;
            s->kind = 1; s->fbw = fbw;
            if (!pok) s->paddr = 0;   /* без P — альфа наближена (D-69) */
            s->p_valid = 1;
            /* початковий вміст — прозорий чорний (як FBO у plat_gl.c). Створення не змінює стан малювання:
             * plat_surface_target скидає ножиці на весь кадр, а letterbox-вид виклику (plat_set_view) має лишитися
             * (аудит 2026-12-16, P1.5.1) */
            {
                int sc[4];
                float vx = s_vx, vy = s_vy, vw = s_vw, vh = s_vh;
                memcpy(sc, s_sc, sizeof sc);
                plat_surface_target(k);
                plat_clear(0, 0);
                plat_surface_target(prev);
                memcpy(s_sc, sc, sizeof sc);
                s_vx = vx; s_vy = vy; s_vw = vw; s_vh = vh;
                if (s_target < 0 || s_surf[s_target].kind == 1) emit_target_regs(0);
            }
            printf("[gs] surface id=%d %dx%d gs_rt vram=0x%06x alpha_plane=0x%06x kb=%u tex_pool_free_kb=%lu\n", k, w, h,
                   s->addr, s->paddr, bytes / 1024u, plat_gs_vram_free() / 1024ul);
            return k;
        }
    }
    s->soft = gm_surf_fx[0] > 1 ? fx_create(w, h) : ss_create(w, h, w * h <= SOFT_FULLRES_AREA ? 1.0f : SOFT_REDUCED_SCALE);
    if (!s->soft) { printf("[gs] surface %dx%d: out of memory\n", w, h); return -1; }
    s->kind = 2;
    printf("[gs] surface id=%d %dx%d soft store=%dx%d tiles=%d surf_ram_kb=%lu\n", k, w, h,
           s->soft->sw, s->soft->sh, s->soft->tx * s->soft->ty, ss_ram_used() / 1024ul);
    return k;
}

static void free_tile_slots(SoftSurf *ss) {
    int k;
    for (k = 0; k < ss->tx * ss->ty; k++)
        if (ss->tiles[k].plat) { stream_forget((GsSlot *)ss->tiles[k].plat); free(ss->tiles[k].plat); ss->tiles[k].plat = 0; }
}

void plat_surface_free(int id) {
    Surf *s;
    pend_flush();
    if (!plat_surface_exists(id)) return;
    s = &s_surf[id];
    if (s_target == id) plat_surface_target(-1);
    if (s->kind == 1) { vram_free_rt(s->addr); if (s->paddr) vram_free_rt(s->paddr); }
    else { free_tile_slots(s->soft); ss_free(s->soft); }
    memset(s, 0, sizeof *s);
    s_rt_epoch++;
    rtdl_forget(id);
}
#if defined(HM_DEBUG) || !defined(_EE)
/* Налагодження (--surf-hash): хеш усіх програмних поверхонь (номер, розмір, вміст); *n — їх кількість */
unsigned plat_gs_soft_hash(int *n) {
    unsigned h = 2166136261u;
    int k;
    *n = 0;
    for (k = 0; k < MAX_SURF; k++)
        if (s_surf[k].kind == 2 && s_surf[k].soft) {
            h = (h ^ (unsigned)k) * 16777619u;
            h = (h ^ (unsigned)s_surf[k].soft->sw) * 16777619u;
            h = (h ^ (unsigned)s_surf[k].soft->sh) * 16777619u;
            h = ss_hash(s_surf[k].soft, h);
            (*n)++;
        }
    return h;
}
#endif

#if defined(HM_DEBUG) || !defined(_EE)
/* Налагодження (--bench-soft N): мікробенчмарк растеризатора soft_surf на штампах addToSurface з бойового
 * сценарію туторіалу — повернутий спрайт ×3 у поверхню: калюжа крові (колір вершини, альфа 1 — objBloodPool, останній кадр),
 * тінь трупа (c_black, 0.5) і сам труп (білий, альфа 1 — цілочисельний шлях). Друкує такти EE на штамп
 * (на хості 0), записані пікселі й хеш поверхні: хеш однаковий між версіями — растеризація не змінилась. */
/* Налагодження (hm_gssim --dump-surf F:префікс): програмні поверхні як PPM (RGB сховища, масштаб scale) —
 * для звірки запеченої підлоги (scrSurfaceTiles → global.surf3) з еталоном із даних кімнати */
void plat_gs_dump_soft(const char *prefix) {
    int k;
    for (k = 0; k < MAX_SURF; k++) {
        const SoftSurf *ss = s_surf[k].kind == 2 ? s_surf[k].soft : 0;
        char path[512];
        FILE *f;
        int x, y;
        SSampler sm;
        if (!ss) continue;
        ss_sampler(ss, &sm);   /* розпакувати стиснені тайли */
        snprintf(path, sizeof path, "%s_s%d_%dx%d.ppm", prefix, k, s_surf[k].w, s_surf[k].h);
        f = fopen(path, "wb");
        if (!f) continue;
        fprintf(f, "P6\n%d %d\n255\n", ss->sw, ss->sh);
        for (y = 0; y < ss->sh; y++)
            for (x = 0; x < ss->sw; x++) {
                unsigned c = ss_pixel(ss, x, y);
                fputc((int)(c & 255u), f); fputc((int)((c >> 8) & 255u), f); fputc((int)((c >> 16) & 255u), f);
            }
        fclose(f);
        printf("[gs] dump surface id=%d logical=%dx%d stored=%dx%d -> %s\n", k, s_surf[k].w, s_surf[k].h, ss->sw, ss->sh, path);
    }
}
static unsigned fetch_tex(const SSampler *s, int x, int y);
void plat_gs_bench_soft(int reps) {
    static const struct { const char *spr; int frame; unsigned col; float alpha; } cases[] = {
        { "sprBloodPool", 65, 0x0000C0u, 1.0f },
        { "sprEBackBashed", 3, 0x000000u, 0.5f },
        { "sprEBackBashed", 3, 0xFFFFFFu, 1.0f },
    };
    const int clip[4] = { 0, 0, 512, 512 };
    unsigned c;
    for (c = 0; c < sizeof cases / sizeof cases[0]; c++) {
        SoftSurf *s = ss_create(512, 512, 1.0f);
        SSampler sm;
        SSBlend b = { 5, 6, 0, 0 };
        TexEntry *e = 0;
        unsigned cyc = 0, h;
        unsigned long px0 = ss_pixels_drawn();
        int spr, r;
        for (spr = 0; spr < gm_sprite_count; spr++) if (gm_sprites[spr].name && !strcmp(gm_sprites[spr].name, cases[c].spr)) break;
        if (spr < gm_sprite_count) e = tex_entry(tex_find(GM_TEX_SPRITE, spr, cases[c].frame));
        if (!s || !e || !tex_use(e, s_pf)) { printf("[ps2] bench_soft %s: no texture\n", cases[c].spr); if (s) ss_free(s); continue; }
        ss_clear(s, 0x404040u, 1.0f);
        sm.fetch = fetch_tex; sm.src = e; sm.uscale = 1.0f; sm.kind = 2;
        for (r = 0; r < reps; r++) {
            float ang = (float)((r * 37) % 360) * (3.14159265f / 180.0f), cs = cosf(ang), sn = sinf(ang);
            float cx = 100.0f + (float)((r * 53) % 300), cy = 100.0f + (float)((r * 97) % 300);
            float hw = (float)e->w * 1.5f, hh = (float)e->h * 1.5f;
            float qx[4] = { -hw, hw, hw, -hw }, qy[4] = { -hh, -hh, hh, hh };
            float qu[4] = { 0.0f, (float)e->w, (float)e->w, 0.0f }, qv[4] = { 0.0f, 0.0f, (float)e->h, (float)e->h };
            static const int ord[6] = { 0, 1, 2, 0, 2, 3 };
            SSVert v[6];
            unsigned t0;
            int k;
            for (k = 0; k < 6; k++) {
                int q = ord[k];
                v[k].x = cx + qx[q] * cs + qy[q] * sn; v[k].y = cy - qx[q] * sn + qy[q] * cs;
                v[k].u = qu[q]; v[k].v = qv[q];
                v[k].r = (float)(cases[c].col & 255u) / 255.0f; v[k].g = (float)((cases[c].col >> 8) & 255u) / 255.0f;
                v[k].b = (float)((cases[c].col >> 16) & 255u) / 255.0f; v[k].a = cases[c].alpha;
            }
            t0 = plat_cycles();
            ss_draw_tris(s, v, 6, &sm, &b, clip);
            cyc += plat_cycles() - t0;
        }
        h = ss_hash(s, 2166136261u);
        printf("[ps2] bench_soft case=%u spr=%s reps=%d cyc_per=%u us_per=%u px_per=%lu hash=%08x\n", c, cases[c].spr, reps,
               cyc / (unsigned)reps, cyc / (unsigned)reps / 295u, (ss_pixels_drawn() - px0) / (unsigned long)reps, h);
        ss_free(s);
    }
#ifdef _EE
    blit_selftest_print();
#endif
}
#endif

int plat_surface_exists(int id) { return id >= 0 && id < MAX_SURF && s_surf[id].kind != 0; }
int plat_surface_size(int id, int *w, int *h) {
    if (!plat_surface_exists(id)) return 0;
    *w = s_surf[id].w; *h = s_surf[id].h;
    return 1;
}

void plat_surface_target(int id) {
    pend_flush();
    s_target = plat_surface_exists(id) ? id : -1;
    if (s_target >= 0) {
        s_surf[s_target].room_used = s_room_epoch;
        if (s_surf[s_target].kind == 1) s_rt_epoch++;   /* RT може змінитися; програмні поверхні копії не мають */
    }
    if (s_target < 0) {
        s_frame_reg = GS_SETREG_FRAME(s_gs->ScreenBuffer[s_gs->ActiveBuffer & 1] / 8192, s_gs->Width / 64, s_gs->PSM, 0);
        s_frame_w = s_gs->Width; s_frame_h = s_gs->Height;
    } else if (s_surf[s_target].kind == 1) {
        s_frame_reg = GS_SETREG_FRAME(s_surf[s_target].addr / 8192, s_surf[s_target].fbw, GS_PSM_CT32, 0);
        s_frame_w = s_surf[s_target].w; s_frame_h = s_surf[s_target].h;
    } else {
        s_frame_w = s_surf[s_target].soft->sw; s_frame_h = s_surf[s_target].soft->sh;
    }
    s_sc[0] = 0; s_sc[1] = 0; s_sc[2] = s_frame_w; s_sc[3] = s_frame_h;
    if (s_target < 0 || s_surf[s_target].kind == 1) emit_target_regs(0);
}

/* ---- динамічні спрайти: знімки програмних поверхонь (sprite_create_from_surface, D-65; soft_surf.h) ---- */
#define MAX_DYN 64
static SSSnap *s_dyn[MAX_DYN];
int plat_gs_dyn_reference;   /* налагодження (hm_gssim --dyn-ref): еталон — знімок розгорнуто в повну поверхню */
static SSSnap *dyn_get(int d) { return (d >= 0 && d < MAX_DYN) ? s_dyn[d] : 0; }
int plat_dyn_from_surface(int id, int x, int y, int w, int h, int colorkey) {
    int k;
    SSSnap *p;
    if (!plat_surface_exists(id)) return -1;
    if (s_surf[id].kind != 2 || x != 0 || y != 0 || w != s_surf[id].soft->lw || h != s_surf[id].soft->lh) {
        /* у HM — лише вся програмна поверхня (scrSaveSurface: surf3) */
        static int seen;
        once("sprite_create_from_surface: only a whole software surface is supported", &seen);
        return -1;
    }
    for (k = 0; k < MAX_DYN && s_dyn[k]; k++) {}
    if (k == MAX_DYN) return -1;
    p = ss_snap_create(s_surf[id].soft, colorkey);
    if (!p) { printf("[gs] sprite_create_from_surface: out of memory\n"); return -1; }
    s_dyn[k] = p;
    printf("[gs] dyn sprite %d from surface %d %dx%d: %lu KB (all %lu KB, n=%lu, cache %lu KB)\n", k, id, w, h,
           ss_snap_bytes(p) / 1024ul, ss_snap_total_bytes() / 1024ul, ss_snap_count(), ss_snap_cache_bytes() / 1024ul);
    return k;
}
/* DEVIATION(D-82): знімок екрана для фону паузи (screen_save + sprite_add). Раннер зберігає вікно 1200×768; тут — копія
 * останнього кадру у VRAM: половина роздільності по ширині (у 2× стовпчики парами однакові, крім країв нахиленого),
 * CT32 320×448 — 560 КБ, інакше не вміщується поруч із рендер-цілями рівня й меню паузи. Один на раз: гра тримає один. */
#define DYN_SCREEN MAX_DYN
static struct { int used, w, h, pw, ph; unsigned addr; float kx, ky, ox, oy; } s_shot HM_BSS_TAIL = { 0 };
void plat_dyn_free(int d) {
    if (d == DYN_SCREEN && s_shot.used) { vram_free_rt(s_shot.addr); s_shot.used = 0; return; }
    if (!dyn_get(d)) return;
    printf("[gs] dyn sprite %d free: cache %lu KB (peak %lu KB, n_peak=%lu)\n", d, ss_snap_cache_bytes() / 1024ul,
           ss_snap_cache_peak() / 1024ul, ss_snap_count_peak());
    ss_snap_free(s_dyn[d]);
    s_dyn[d] = 0;
}

static HM_TAIL int dyn_size(int d, int *w, int *h) {   /* окремо: plat_tex_size — гаряча, закріпленого розміру */
    if (d == DYN_SCREEN) { if (!s_shot.used) return 0; *w = s_shot.w; *h = s_shot.h; return 1; }
    if (!dyn_get(d)) return 0;
    ss_snap_size(s_dyn[d], w, h);
    return 1;
}
int plat_tex_size(int kind, int index, int frame, int *w, int *h) {
    int i;
    if (kind == GM_TEX_SURFACE) return plat_surface_size(index, w, h);
    if (kind == GM_TEX_DYN) return dyn_size(index, w, h);
    i = tex_find(kind, index, frame);
    if (i < 0) return 0;
    *w = tex_entry(i)->w; *h = tex_entry(i)->h;
    return 1;
}

/* =================================================================== малювання */
static void soft_blend(SSBlend *b) { b->src = s_blend_src; b->dst = s_blend_dst; b->fog = s_fog; b->fog_color = s_fog_col; }
/* Растеризатор soft_surf вибирає центри пікселів (x+0.5, y+0.5) (конвенція GL); растеризація GM8 — D3D, центр у
 * цілих координатах: вершини зсуваються на +0.5 пікселя сховища. */
static void pv_to_ss(const PV *p, SSVert *o) { o->x = p->x + 0.5f; o->y = p->y + 0.5f; o->u = p->u; o->v = p->v; o->r = p->r; o->g = p->g; o->b = p->b; o->a = p->a; }

static unsigned fetch_tex(const SSampler *s, int x, int y) { return tex_texel((const TexEntry *)s->src, x, y); }

/* Трикутники в програмну поверхню-ціль */
/* Квад із draw.c quad() (q0 q1 q2, q0 q2 q3) без повороту: осе-вирівняний, u — функція x, v — функція y,
 * колір і альфа однакові в усіх кутах. Тоді — швидкий шлях ss_draw_rect. */
static int soft_rect_quad(const PV *p) {
    const PV *q0 = &p[0], *q1 = &p[1], *q2 = &p[2], *q3 = &p[5];
    if (p[3].x != q0->x || p[3].y != q0->y || p[4].x != q2->x || p[4].y != q2->y) return 0;
    if (q0->y != q1->y || q1->x != q2->x || q2->y != q3->y || q3->x != q0->x) return 0;
    if (q0->u != q3->u || q1->u != q2->u || q0->v != q1->v || q2->v != q3->v) return 0;
    if (q0->x == q1->x || q0->y == q3->y) return 0;
#define SAMEC(P, Q) ((P)->r == (Q)->r && (P)->g == (Q)->g && (P)->b == (Q)->b && (P)->a == (Q)->a)
    return SAMEC(q0, q1) && SAMEC(q0, q2) && SAMEC(q0, q3);
#undef SAMEC
}

/* два трикутники спрайта (q0 q1 q2, q0 q2 q3) у поверхню D-93 */
static HM_TAIL int fx_sprite(const PV *p, const SSampler *sm, const SSBlend *b) {
    SSVert q[4];
    if (p[3].x != p[0].x || p[3].y != p[0].y || p[4].x != p[2].x || p[4].y != p[2].y) return 0;
    pv_to_ss(&p[0], &q[0]); pv_to_ss(&p[1], &q[1]); pv_to_ss(&p[2], &q[2]); pv_to_ss(&p[5], &q[3]);
    return fx_quad(s_surf[s_target].soft, q, sm, b, s_sc);
}
static void soft_tris(const PV *pv, int n, const SSampler *sm) {
    SSVert v[3];
    SSBlend b;
    int k;
    unsigned t0 = plat_cycles();
    soft_blend(&b);
    for (k = 0; k + 2 < n; k += 3) {
        if (k + 5 < n && soft_rect_quad(&pv[k])) {
            pv_to_ss(&pv[k], &v[0]); pv_to_ss(&pv[k + 2], &v[1]);
            if (!s_surf[s_target].soft->fx || !fx_rect(s_surf[s_target].soft, &v[0], &v[1], sm, &b, s_sc, s_interp)) ss_draw_rect(s_surf[s_target].soft, &v[0], &v[1], sm, &b, s_sc);
            s_st.soft_rect_px += (unsigned long)(fabsf(v[1].x - v[0].x) * fabsf(v[1].y - v[0].y));
            k += 3;
            continue;
        }
        if (s_surf[s_target].soft->fx && sm && k + 5 < n && fx_sprite(&pv[k], sm, &b)) { k += 3; continue; }
        s_st.soft_tri_calls++;
        pv_to_ss(&pv[k], &v[0]); pv_to_ss(&pv[k + 1], &v[1]); pv_to_ss(&pv[k + 2], &v[2]);
        ss_draw_tris(s_surf[s_target].soft, v, 3, sm, &b, s_sc);
    }
    s_st.soft_cyc += plat_cycles() - t0;
}

/* Знімок поверхні: еталон (--dyn-ref) — розгорнутий цілком; звичайний випадок гри — вся поверхня 1:1 (ss_snap_draw_same). Кут a — у
 * [0, 0.5): тоді floor(x + 0.5 − a.x) = x, тобто вибірка загального шляху — той самий піксель. 0 — загальний шлях. */
static HM_TAIL int dyn_draw(SSSnap *sn, const PV *pv, int n) {
    SoftSurf *s = s_surf[s_target].soft;
    SSVert a, b;
    int lw, lh;
    if (plat_gs_dyn_reference) {
        SoftSurf *full = ss_snap_expand(sn);
        SSampler sm;
        if (!full) return 1;
        ss_sampler(full, &sm);
        soft_tris(pv, n, &sm);
        ss_free(full);
        return 1;
    }
    if (n != 6 || !soft_rect_quad(pv) || s->fx || s_fog || s_blend_src != 5 || s_blend_dst != 6) return 0;
    pv_to_ss(&pv[0], &a); pv_to_ss(&pv[2], &b);
    ss_snap_size(sn, &lw, &lh);
    if (a.r < 254.5f / 255.0f || a.g < 254.5f / 255.0f || a.b < 254.5f / 255.0f || a.a < 1.0f || a.x < 0.0f || a.x > 0.45f || a.y < 0.0f ||
        a.y > 0.45f || fabsf(b.x - a.x - (float)s->sw) > 0.02f || fabsf(b.y - a.y - (float)s->sh) > 0.02f || fabsf(a.u) > 0.001f ||
        fabsf(a.v) > 0.001f || fabsf(b.u - (float)lw) > 0.01f || fabsf(b.v - (float)lh) > 0.01f || s_sc[0] > 0 || s_sc[1] > 0 ||
        s_sc[2] < s->sw || s_sc[3] < s->sh) return 0;
    {
        unsigned t0 = plat_cycles();
        int r = ss_snap_draw_same(s, sn);
        if (r) s_st.soft_rect_px += (unsigned long)s->sw * (unsigned long)s->sh;
        s_st.soft_cyc += plat_cycles() - t0;
        return r;
    }
}

/* Чи пропустити однорідний прозорий тайл: лише якщо змішування з нульовою альфою — тотожність */
static int alpha_weighted(void) {
    return (s_blend_src == 5 && (s_blend_dst == 6 || s_blend_dst == 2));
}

/* Афінне відображення (u, v) → (x, y) трикутника: x = m0 + m1·(u − u_0) + m2·(v − v_0), y = m3 + m4·(…) + m5·(…), u_0 / v_0 —
 * у m6 / m7. 0 — трикутник у UV вироджений або вузький (тоді попередня перевірка тайла не застосовується). */
static int uv_affine(const PV *p, float m[8]) {
    float du1 = p[1].u - p[0].u, dv1 = p[1].v - p[0].v, du2 = p[2].u - p[0].u, dv2 = p[2].v - p[0].v;
    float dx1 = p[1].x - p[0].x, dy1 = p[1].y - p[0].y, dx2 = p[2].x - p[0].x, dy2 = p[2].y - p[0].y;
    float det = du1 * dv2 - du2 * dv1, sz = fmaxf(fmaxf(fabsf(du1), fabsf(dv1)), fmaxf(fabsf(du2), fabsf(dv2)));
    if (!(fabsf(det) > 0.01f * sz * sz)) return 0;
    m[0] = p[0].x; m[1] = (dx1 * dv2 - dx2 * dv1) / det; m[2] = (du1 * dx2 - du2 * dx1) / det;
    m[3] = p[0].y; m[4] = (dy1 * dv2 - dy2 * dv1) / det; m[5] = (du1 * dy2 - du2 * dy1) / det;
    m[6] = p[0].u; m[7] = p[0].v;
    return 1;
}
/* Тайл [u0, u0 + tl] × [v0, v0 + tl] під відображенням трикутника гарантовано поза ножицями. Відсічений многокутник лежить
 * у перетині трикутника й тайла, тобто в образі тайла — паралелограмі з цими 4 кутами. Перевірка видимості нижче (вершина
 * в [sc − 1, sc + 1] або bbox перетинає [sc0, sc2]) для нього не спрацює, якщо bbox кутів із запасом SKIP_MARGIN не
 * перетинає [sc0 − 1, sc2 + 1]. Запас 8 пікселів з великим відривом покриває похибки float (координати ≲ 2·10³,
 * |det| ≥ 0.01·sz², див. uv_affine). Тож пропуск дає той самий результат, що й відсікання з наступним continue. */
#define SKIP_MARGIN 8.0f
static int tile_off_scissor(const float *m, float u0, float v0, float tl) {
    float a = u0 - m[6], b = v0 - m[7];
    float x00 = m[0] + m[1] * a + m[2] * b, y00 = m[3] + m[4] * a + m[5] * b;
    float xu = m[1] * tl, yu = m[4] * tl, xv = m[2] * tl, yv = m[5] * tl;
    float x0 = x00 + fminf(xu, 0.0f) + fminf(xv, 0.0f), x1 = x00 + fmaxf(xu, 0.0f) + fmaxf(xv, 0.0f);
    float y0 = y00 + fminf(yu, 0.0f) + fminf(yv, 0.0f), y1 = y00 + fmaxf(yu, 0.0f) + fmaxf(yv, 0.0f);
    return x1 + SKIP_MARGIN < (float)s_sc[0] - 1.0f || x0 - SKIP_MARGIN > (float)s_sc[2] + 1.0f ||
           y1 + SKIP_MARGIN < (float)s_sc[1] - 1.0f || y0 - SKIP_MARGIN > (float)s_sc[3] + 1.0f;
}

/* Програмна поверхня як джерело на GS: по тайлах, кожен трикутник відсікається прямокутником тайла
 * в просторі UV (логічні пікселі).
 * R1.9.1 (бій туторіалу на консолі: ssrc 1.4 мс на 2 виклики, clip_poly + clip_rect 4.1 % зразків): поверхня кімнати
 * 1920×1440 — 80 тайлів, видно ≈ 20–30; тайл, що гарантовано поза ножицями (tile_off_scissor), не відсікається. */
#define SKIP_TRIS 16
/* R1.9.2 (rmHouse4Right, семплер Draw objSurfacer на консолі: clip_rect + clip_poly — 48 % події, ≈ 0.45 мс/кадр):
 * clip_rect — чотири проходи u ≥ u0, u ≤ u1, v ≥ v0, v ≤ v1; перші два залежать лише від стовпця тайлів (tx) і
 * трикутника, а не від рядка (ty). Їх результат рахується один раз на (стовпець, трикутник) — при першій потребі — і
 * для кожного тайла лишаються два проходи за v. Ті самі виклики clip_poly з тими самими входами в тому самому порядку —
 * побітно ті самі вершини. Кеш — COL_SLOTS слотів прямого відображення за tx (видно ≈ 5 стовпців) на стеку: без .bss,
 * що зсунув би дані щодо наборів D-кешу. COL_TRIS трикутників, інакше — колишній шлях; многокутник стовпця довший за
 * COL_NV (не буває: трикутник після двох площин має ≤ 5 вершин) — колишній шлях для тайла. --opt-off 1073741824 —
 * без кешу стовпців. */
#define COL_SLOTS 8
#define COL_TRIS 2
#define COL_NV 6
/* Два проходи clip_rect за однією віссю (poly → tmp → poly), як у clip_rect. Окрема функція без клонів: виклики
 * clip_poly звідси не породжують нових clip_poly.constprop.* у гарячому списку (hot_funcs.txt, резерв групи). */
static int __attribute__((noinline, noclone)) clip_pair(PV *poly, int n, int axis, float lo, float hi) {
    PV tmp[MAXPOLY];
    n = clip_poly(poly, n, tmp, axis, 1.0f, lo);
    return clip_poly(tmp, n, poly, axis, -1.0f, hi);
}
unsigned plat_gs_opt_off;
/* noinline: тіло не росте всередині draw_pv (гарячий список, резерв у hot_funcs.txt) і кеш стовпців не роздуває його кадр стека */
/* D-93: дим титрів — одна текстура 256×128 (обидва тайли поруч, на місці двох слотів смуги) з білінійною вибіркою: окремі тайли
 * лишили б шов посередині. 0 — не вміщується або тайл однорідний: звичайний шлях. */
static HM_TAIL int draw_smooth_surface_gs(SoftSurf *ss, const PV *pv, int n) {
    static GsSlot sl HM_BSS_TAIL = { 0 };
    GsTexBind b;
    int k, interp = s_interp;
    if (ss->tx != 2 || ss->ty != 1 || !ss->tiles[0].px || !ss->tiles[1].px) return 0;
    for (k = 0; k < STREAM_N; k++) if (s_stream_owner[k]) { s_stream_owner[k]->valid = 0; s_stream_owner[k] = 0; }
    for (k = 0; k < 2; k++) {   /* сторінка CT32 — 64×32: стовпчик 128 — дві сторінки від початку рядка */
        SSTile *t = &ss->tiles[k];
        upload_rows((const unsigned char *)t->px, SS_TILE * 4, SS_TILE, SS_TILE, s_pool_lo + (unsigned)k * 16384u, GS_PSM_CT32, 4);
        t->sync_ok = 1; t->sync_gen = t->gen;
        ss_mark_dma(t);
    }
    sl.addr = s_pool_lo; sl.valid = 1;
    b.slot = &sl; b.psm = GS_PSM_CT32; b.tbw = 4; b.tw = 8; b.th = 7; b.w = ss->sw; b.h = ss->sh; b.clut_addr = 0;
    b.uoff = 0; b.voff = 0; b.uscale = ss->scale;
    s_cur_tex0 = ~0ull;
    s_interp = 1;
    for (k = 0; k + 2 < n; k += 3) gs_draw(&pv[k], 3, &b, 0);
    s_interp = interp;
    return 1;
}
static void __attribute__((noinline)) draw_soft_surface_gs(SoftSurf *ss, const PV *pv, int n) {
    float umin = 1e9f, umax = -1e9f, vmin = 1e9f, vmax = -1e9f, tl = (float)SS_TILE / ss->scale;
    float aff[SKIP_TRIS][8];
    int aff_ok[SKIP_TRIS];
    int k, tx0, tx1, ty0, ty1, tx, ty, col;
    PV colp[COL_SLOTS * COL_TRIS][COL_NV];
    signed char coln[COL_SLOTS * COL_TRIS];   /* −1 — ще не рахувався, −2 — не вміщується */
    int coltx[COL_SLOTS];
    for (k = 0; k < n; k++) {
        umin = fminf(umin, pv[k].u); umax = fmaxf(umax, pv[k].u);
        vmin = fminf(vmin, pv[k].v); vmax = fmaxf(vmax, pv[k].v);
    }
    for (k = 0; k + 2 < n && k / 3 < SKIP_TRIS; k += 3) aff_ok[k / 3] = !(plat_gs_opt_off & 1u) && uv_affine(&pv[k], aff[k / 3]);
    tx0 = (int)floorf(umin / tl); tx1 = (int)floorf(umax / tl);
    ty0 = (int)floorf(vmin / tl); ty1 = (int)floorf(vmax / tl);
    if (tx0 < 0) tx0 = 0;
    if (ty0 < 0) ty0 = 0;
    if (tx1 > ss->tx - 1) tx1 = ss->tx - 1;
    if (ty1 > ss->ty - 1) ty1 = ss->ty - 1;
    col = !(plat_gs_opt_off & 1073741824u) && n <= 3 * COL_TRIS && ty1 > ty0;
    if (col) for (k = 0; k < COL_SLOTS; k++) coltx[k] = -1;
    for (ty = ty0; ty <= ty1; ty++)
        for (tx = tx0; tx <= tx1; tx++) {
            SSTile *t = ss_tile(ss, tx, ty);
            float u0 = (float)tx * tl, v0 = (float)ty * tl;
            if (!t->px && (t->fill >> 24) == 0 && alpha_weighted()) continue;
            for (k = 0; k + 2 < n; k += 3) {
                PV poly[MAXPOLY];
                int m, j, vis = 0;
                if (k / 3 < SKIP_TRIS && aff_ok[k / 3] && tile_off_scissor(aff[k / 3], u0, v0, tl)) { s_st.culled_tris++; continue; }
                if (col && coltx[tx & (COL_SLOTS - 1)] != tx) {   /* слот стовпця зайнятий іншим tx — перерахувати */
                    coltx[tx & (COL_SLOTS - 1)] = tx;
                    for (j = 0; j < COL_TRIS; j++) coln[(tx & (COL_SLOTS - 1)) * COL_TRIS + j] = -1;
                }
                if (col && coln[(tx & (COL_SLOTS - 1)) * COL_TRIS + k / 3] != -2) {
                    int ci = (tx & (COL_SLOTS - 1)) * COL_TRIS + k / 3;
                    if (coln[ci] == -1) {   /* перші два проходи clip_rect */
                        poly[0] = pv[k]; poly[1] = pv[k + 1]; poly[2] = pv[k + 2];
                        m = clip_pair(poly, 3, 2, u0, u0 + tl);
                        if (m <= COL_NV) { memcpy(colp[ci], poly, sizeof(PV) * (size_t)m); coln[ci] = (signed char)m; }
                        else coln[ci] = -2;
                    } else {
                        m = coln[ci];
                        memcpy(poly, colp[ci], sizeof(PV) * (size_t)m);
                    }
                    /* останні два проходи clip_rect; стовпець, що не вмістився (−2), далі йде колишнім шляхом — цей
                     * тайл його вже має в poly */
                    m = clip_pair(poly, m, 3, v0, v0 + tl);
                } else {
                    poly[0] = pv[k]; poly[1] = pv[k + 1]; poly[2] = pv[k + 2];
                    m = clip_rect(poly, 3, 2, u0, v0, u0 + tl, v0 + tl);
                }
                if (m < 3) continue;
                for (j = 0; j < m; j++)
                    if (poly[j].x >= (float)s_sc[0] - 1 && poly[j].x <= (float)s_sc[2] + 1 &&
                        poly[j].y >= (float)s_sc[1] - 1 && poly[j].y <= (float)s_sc[3] + 1) { vis = 1; break; }
                if (!vis) {   /* грубий тест видимості: bbox многокутника проти scissor */
                    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
                    for (j = 0; j < m; j++) { x0 = fminf(x0, poly[j].x); x1 = fmaxf(x1, poly[j].x); y0 = fminf(y0, poly[j].y); y1 = fmaxf(y1, poly[j].y); }
                    if (x1 < (float)s_sc[0] || x0 > (float)s_sc[2] || y1 < (float)s_sc[1] || y0 > (float)s_sc[3]) continue;
                }
                if (!t->px && !t->packed) {
                    /* однорідний тайл: колір fill × колір вершини, без текстури */
                    float fr = (float)(t->fill & 255u) / 255.0f, fg = (float)((t->fill >> 8) & 255u) / 255.0f;
                    float fb = (float)((t->fill >> 16) & 255u) / 255.0f, fa = (float)tex_alpha_from_gs(t->fill >> 24) / 255.0f;
                    for (j = 0; j < m; j++) { poly[j].r *= fr; poly[j].g *= fg; poly[j].b *= fb; poly[j].a *= fa; }
                    gs_draw(poly, m, 0, 0);
                } else {
                    GsSlot *sl = (GsSlot *)t->plat;
                    GsTexBind b;
                    if (!sl) {   /* calloc може ущільнити тайли (brk_reclaim) і змінити t->px, а для GCC він пам'яті не міняє — перечитати */
                        sl = (GsSlot *)(t->plat = calloc(1, sizeof(GsSlot)));
                        __asm__ volatile("" ::: "memory");
                    }
                    if (!sl) { gm_alloc_fail("gs pinned slot", (unsigned long)sizeof(GsSlot)); continue; }
                    s_pin_id++;
                    if (!sl->valid || sl->gen != t->gen) {
                        if (t->packed && !ss_tile_unpack(t)) continue;   /* стиснений холодний тайл (ss_pack_cold) */
                        if (!sl->valid) tile_slot(sl);
                        s_tc_uploads++;
                        /* скидання кешу EE — лише якщо процесор писав у тайл після минулого скидання (усі записи
                         * px збільшують gen): тайли підлоги перевантажуються щокадру, а змінюються рідко */
                        int sync = !t->sync_ok || t->sync_gen != t->gen;
                        upload_ex(t->px, SS_TILE, SS_TILE, sl->addr, GS_PSM_CT32, SS_TILE / 64, GS_CLUT_NONE, sync);
                        t->sync_ok = 1; t->sync_gen = t->gen;
                        ss_mark_dma(t);
                        sl->gen = t->gen;
                        s_cur_tex0 = ~0ull;
                    } else s_tc_hits++;
                    if (sl->tc) s_tc_last[sl->tc - 1] = s_pf;
                    b.slot = sl; b.psm = GS_PSM_CT32; b.tbw = SS_TILE / 64; b.tw = SS_TILE_SHIFT; b.th = SS_TILE_SHIFT;
                    b.w = SS_TILE; b.h = SS_TILE; b.clut_addr = 0;
                    b.uoff = u0; b.voff = v0; b.uscale = ss->scale;
                    gs_draw(poly, m, &b, 0);
                }
            }
        }
}

/* Загальний шлях: n вершин (кратне 3) уже в пікселях цілі */
/* Об'єднання викликів малювання: послідовні виклики з тим самим текстурним шматком і станом (ціль — екран,
 * однопрохідне змішування, текстура з одного шматка) додають трикутники до одного відкритого пакета, який
 * відправляється один раз (напр. ~300 спрайтів sprScanlines за кадр). Порядок трикутників і стан GS ті самі —
 * змінюються лише межі пакетів. Будь-яка інша операція або зміна стану спершу скидає пакет (pend_flush). */
/* Ціль — рендер-ціль (R1.9.1, екран рахунку: шлейф тексту — до 16 викликів draw_text_transformed одного шрифту
 * в global.surf1 за кадр, кожен — окремий пакет із проходом площини P): та сама текстура з одного шматка й
 * однопрохідне змішування теж додаються до відкритого пакета; pb / pb_ok — прив'язка площини P (варіант CLUT 3,
 * D-69) першого виклику. Порядок той самий за каналами: однопрохідні режими не читають альфу цілі (Ad), прохід P
 * не читає її колір, тож «колір 1, P 1, колір 2, P 2» = «колір 1–2, P 1–2». */
static struct { int on, kind, index, frame, grey, mp, pb_ok, ab; GsTexBind b, bv[3], pb; } s_pend;   /* mp — багатопрохідний (bv — варіанти CLUT) */
/* Текстурований відкритий пакет може містити кілька текстур (сегменти): ціль — екран, змішування однопрохідне,
 * текстура з одного шматка і вже резидентна у VRAM (інакше пакет спершу відправляється — нове завантаження не
 * витісняє текстур відкритого пакета; усі вони закріплені тим самим s_pin_id). Відправка: set_test, set_alpha,
 * далі для кожного сегмента set_tex + PRIM + вершини — той самий потік регістрів GS, що й окремі виклики
 * (set_test / set_alpha з тими самими значеннями нічого не пишуть), змінюються лише межі пакетів GIF.
 * Раніше кожен виклик з іншою текстурою відкривав новий пакет (туторіал: ~360 із ~490 викликів, ≈13.6 мкс). */
#define PEND_SEG 512
static struct { int k0, off0, pb_ok; GsTexBind b, pb; } s_seg[PEND_SEG];   /* pb — прив'язка площини P сегмента (рендер-ціль) */
static int s_nseg;
/* Змішування сегмента (src << 4 | dst) і ознака «у пакеті кілька змішувань» (pend_blend_keep). Окремо від s_seg — розклад .bss той самий */
static unsigned char s_seg_bm[PEND_SEG] HM_BSS_TAIL;
static int s_pend_bmix HM_BSS_TAIL;
static void pend_flush_mixed(void);
/* Прохід площини P для пакета з кількох текстур (сегменти s_seg, див. pend_add_texture): те саме, що p_pass,
 * але кожен сегмент — зі своєю прив'язкою варіанта CLUT 3. */
static void p_pass_segs(void) {
    Surf *S = &s_surf[s_target];
    u64 al[1], reg, *p;
    int mode, fog = s_fog, i;
    S->alpha_dirty = 1;
    if (!S->paddr || !S->p_valid) return;
    if (!s_seg[0].pb_ok) {
        static int seen;
        once("surface alpha plane: source without alpha->rgb variant (alpha approximate, D-69)", &seen);
        S->p_valid = 0;
        return;
    }
    if (gs_blend_passes(s_blend_src, s_blend_dst, al, &mode) == 1) reg = al[0];
    else if (mode == 1) reg = ALPHA_REG(AB_ZERO, AB_CD, C_AS, AB_CD, 0);
    else if (mode == 2) reg = ALPHA_REG(AB_CS, AB_CD, C_AS, AB_CD, 0);
    else reg = ALPHA_REG(AB_CS, AB_ZERO, C_AS, AB_CD, 0);
    p = ad_begin(3);
    AD(p, GS_FRAME_1, GS_SETREG_FRAME(S->paddr / 8192, S->fbw, GS_PSM_CT32, 0));
    {
        const int *sc = s_psc_on ? s_psc : s_sc;
        AD(p, GS_SCISSOR_1, GS_SETREG_SCISSOR(sc[0], sc[2] - 1, sc[1], sc[3] - 1));
    }
    AD(p, GS_TEXFLUSH, 0);
    set_test(0);
    set_alpha(reg);
    s_fog = 0;
    for (i = 0; i < s_nseg; i++) {
        int kend = i + 1 < s_nseg ? s_seg[i + 1].k0 : s_bnp;
        set_tex(&s_seg[i].pb);
        batch_emit_range(&s_seg[i].pb, 3, s_seg[i].k0, kend, s_seg[i].off0);
    }
    s_fog = fog;
    emit_target_regs(0);
    s_st.passes++;
}

static void pend_flush_impl(void);
static void pend_flush(void) {
    if (!s_pend.on) return;
    {
        FOCUS_BEGIN();
        pend_flush_impl();
        FOCUS_END(PLAT_FOCUS_FLUSH);
    }
}
static void fq_flush(void);
#define FQ_KIND (-2)   /* s_pend.kind: відкладено не пакет вершин, а записи спрайтів (fq_flush) */
static HM_TAIL void pend_flush_notex(void) {   /* окремо: pend_flush — гаряча, закріпленого розміру */
    if (s_pend.kind == FQ_KIND) { fq_flush(); return; }
    s_pbind = 0; s_pbind_ok = 1; s_src_abin = 1;   /* одноколірні трикутники (напр. кола освітлення в рендер-ціль) */
    gs_draw_batch(0, 0, 1);
}
static void pend_flush_impl(void) {
    s_pend.on = 0;
    if (s_pend.kind < 0) { pend_flush_notex(); return; }
    s_pbind = s_pend.pb_ok ? &s_pend.pb : 0; s_pbind_ok = s_pend.pb_ok; s_src_abin = s_pend.ab;
    if (s_pend.mp) {
        const GsTexBind *ch[3] = { &s_pend.bv[0], &s_pend.bv[1], &s_pend.bv[2] };
        gs_draw_batch(&s_pend.b, ch, s_pend.grey);
        return;
    }
    if (s_pend_bmix) { pend_flush_mixed(); return; }
    if (s_nseg <= 1) { gs_draw_batch(&s_pend.b, 0, s_pend.grey); return; }
    {
        u64 al[1];
        int mode, i, pm = target_is_rt() ? rt_batch_prep(s_pend.ab, s_seg[0].pb_ok) : 0;
        s_src_abin = 0;
        gs_blend_passes(s_blend_src, s_blend_dst, al, &mode);   /* однопрохідне (умова сегментів) */
        set_test(target_is_rt() && zero_alpha_identity(s_blend_src, s_blend_dst));
        set_alpha(al[0]);
        for (i = 0; i < s_nseg; i++) {
            int kend = i + 1 < s_nseg ? s_seg[i + 1].k0 : s_bnp;
            set_tex(&s_seg[i].b);
            batch_emit_range(&s_seg[i].b, -1, s_seg[i].k0, kend, s_seg[i].off0);
        }
        s_st.merge_seg += (unsigned long)s_nseg;
        if (target_is_rt() && pm != 2) p_pass_segs();
        s_psc_on = 0;
        s_pbind = 0; s_pbind_ok = 0;
    }
}
/* Альфа текстури лише 0 або 255 (спрайти GM7 з transparent = 1 — колірний ключ, CT24 — завжди 1). Обчислюється
 * раз на текстуру; лише для пакетів у рендер-ціль (p_batch_prep). */
static int __attribute__((noinline)) tex_abin(TexEntry *e, GsTex *g) {
    if (g->abin < 0) {
        int c;
        g->abin = 0;
        if (e->fmt == TEX_FMT_CT24) g->abin = 1;
        else if (e->fmt == TEX_FMT_T8 && (e->clut || tex_use(e, s_pf))) {
            g->abin = 1;
            for (c = 0; c < 256; c++) {
                unsigned a = e->clut[c] >> 24;
                if (a != 0u && a != 255u) { g->abin = 0; break; }
            }
        }
    }
    return g->abin;
}
static void quad_commit(const PV *pv);
static int pend_quad(PV *pv, int n);
/* Приєднати виклик з іншою текстурою до відкритого текстурованого пакета (див. вище); 0 — не можна */
static HM_TAIL int pend_seg_add(int kind, int index, int frame) {
    TexEntry *e;
    GsTex *g;
    GsTexBind b;
    u64 al[1];
    int mode;
    if ((s_target >= 0 && !target_is_rt()) || s_pend.kind < 0 || s_pend.mp || kind < 0 || kind == GM_TEX_SURFACE ||
        kind == GM_TEX_DYN || s_nseg >= PEND_SEG) return 0;
    if (gs_blend_passes(s_blend_src, s_blend_dst, al, &mode) != 1) return 0;
    e = tex_entry(tex_find(kind, index, frame));
    if (!e || !(g = gstex_of(e)) || g->npx != 1 || g->npy != 1 || !g->slot[0].valid) return 0;
    if (!bind_piece(e, 0, 0, &b)) return 0;   /* резидентний слот: без виділення й завантаження, закріплення s_pin_id */
    s_seg[s_nseg].pb_ok = 0;
    if (target_is_rt()) {
        /* Рендер-ціль (R1.9.1, меню: шлейф заголовка — кадри 0 і 1 sprTitle по черзі в global.surf1): прохід
         * площини P кожного сегмента — зі своїм варіантом CLUT 3. Сегмент приєднується, лише якщо стан P той самий,
         * що в пакета (усі з варіантом або P не ведеться), і варіант уже у VRAM (без передачі посеред пакета) —
         * тоді «колір 1, P 1, колір 2, P 2» = «колір 1–2, P 1–2», як і для однієї текстури. */
        int p_on = s_surf[s_target].paddr && s_surf[s_target].p_valid;
        if (s_pend.ab && !tex_abin(e, g)) s_pend.ab = 0;
        if (p_on) {
            if (!s_pend.pb_ok || e->fmt != TEX_FMT_T8 || !g->var[3].valid || !bind_variant(e, &b, 3, &s_seg[s_nseg].pb)) return 0;
            s_seg[s_nseg].pb_ok = 1;
        } else if (s_pend.pb_ok) return 0;
    }
    s_seg[s_nseg].k0 = s_bnp; s_seg[s_nseg].off0 = s_bnv; s_seg[s_nseg].b = b;
    s_seg_bm[s_nseg] = (unsigned char)((s_blend_src << 4) | (s_blend_dst & 15));
    s_nseg++;
    s_pend.kind = kind; s_pend.index = index; s_pend.frame = frame; s_pend.b = b;
    return 1;
}
/* Нова текстура в тому самому пакеті (сегмент pend_seg_add), далі — вершини */
static HM_TAIL int pend_add_texture(int kind, int index, int frame, PV *pv, int n) {
    int k;
    if (!pend_seg_add(kind, index, frame)) return 0;
    if (!pend_quad(pv, n)) for (k = 0; k + 2 < n; k += 3) add_tri(&pv[k], &pv[k + 1], &pv[k + 2], 0);
    return 1;
}
/* Квад (plat_draw_quad складає його трикутниками 0-1-2, 0-2-3) — одним чотирикутником, як квад тієї самої текстури (quad_commit):
 * batch_emit_range видає ті самі шість вершин у тому самому порядку, тож пакет GIF побітно той самий, але слова вершин 0 і 2
 * рахуються раз. Вершини за межею (quad_commit: add_tri для обох трикутників) — як раніше. */
static inline int pv_same(const PV *a, const PV *b) {   /* побітно (як memcmp), без виклику бібліотеки */
    unsigned x[8], y[8];
    memcpy(x, a, sizeof x); memcpy(y, b, sizeof y);
    return !((x[0] ^ y[0]) | (x[1] ^ y[1]) | (x[2] ^ y[2]) | (x[3] ^ y[3]) | (x[4] ^ y[4]) | (x[5] ^ y[5]) | (x[6] ^ y[6]) | (x[7] ^ y[7]));
}
static HM_TAIL int pend_quad(PV *pv, int n) {
    PV q[4];
    if (n != 6 || !pv_same(&pv[3], &pv[0]) || !pv_same(&pv[4], &pv[2])) return 0;
    q[0] = pv[0]; q[1] = pv[1]; q[2] = pv[2]; q[3] = pv[5];
    quad_commit(q);
    return 1;
}
/* Зміна змішування посеред текстурованого пакета на екран (обидва режими однопрохідні) — не відправка пакета, а новий сегмент зі
 * своїм ALPHA_1. GS виконує регістри й примітиви в порядку потоку, тож «пакет 1, ALPHA, пакет 2» дає ті самі пікселі, що й два
 * окремі пакети. Диско (rmHouse3Basement): кожна плитка танцполу — bm_add між двома bm_normal, тобто два пакети на плитку.
 * Наступний виклик після зміни — завжди новим сегментом (s_pend.index недійсний: ні quad_pend_ok, ні «та сама текстура»). */
/* однопрохідні пари (src, dst) — ті самі, для яких gs_blend_passes повертає 1 */
static int bm_single(int s, int d) { return (s == 5 && (d == 6 || d == 2)) || (s == 2 && (d == 1 || d == 2)) || (s == 1 && d == 2); }
static u64 s_fq_alpha HM_BSS_TAIL;   /* ALPHA_1 поточного змішування (записи спрайтів) */
static HM_TAIL int pend_blend_keep(int s, int d) {
    if (s_pend.on && s_pend.kind == FQ_KIND) {   /* кожен запис несе своє змішування — пакет лишається відкритим */
        int mode;
        return bm_single(s, d) && gs_blend_passes(s, d, &s_fq_alpha, &mode) == 1;
    }
    if (!s_pend.on || s_target >= 0 || s_pend.kind < 0 || s_pend.mp || s_nseg < 1 || s_nseg >= PEND_SEG) return 0;
    if (!bm_single(s, d) || !bm_single(s_blend_src, s_blend_dst)) return 0;
    if (!s_pend_bmix) { s_seg_bm[0] = (unsigned char)((s_blend_src << 4) | s_blend_dst); s_pend_bmix = 1; }
    s_pend.index = INT_MIN;
    return 1;
}
/* Відправка пакета з кількома змішуваннями: як шлях сегментів pend_flush_impl для екрана, ALPHA_1 — перед сегментом, де воно інше */
static HM_TAIL void pend_flush_mixed(void) {
    u64 al[1] = { 0 };
    int mode, i;
    s_pend_bmix = 0;
    s_src_abin = 0;
    set_test(0);
    for (i = 0; i < s_nseg; i++) {
        int kend = i + 1 < s_nseg ? s_seg[i + 1].k0 : s_bnp;
        if (i == 0 || s_seg_bm[i] != s_seg_bm[i - 1]) {
            gs_blend_passes(s_seg_bm[i] >> 4, s_seg_bm[i] & 15, al, &mode);
            set_alpha(al[0]);
        }
        set_tex(&s_seg[i].b);
        batch_emit_range(&s_seg[i].b, -1, s_seg[i].k0, kend, s_seg[i].off0);
    }
    s_st.merge_seg += (unsigned long)s_nseg;
    s_psc_on = 0;
    s_pbind = 0; s_pbind_ok = 0;
}

/* ---- Передача GS → EE (Local → Host; GS User's Manual) ----
 * Пакет GIF A+D з BITBLTBUF / TRXPOS / TRXREG / FINISH / TRXDIR = 1 через DMA каналу 2, потім VIF1_STAT.FDR = 1 і
 * BUSDIR = 1 — дані йдуть FIFO VIF1, DMA каналу 1 приймає їх у RAM; після — напрямок назад. Обсяг (bytes = рівно
 * те, що віддає GS) і кожна частина DMA — кратні 8 qw (128 байтів): на консолі частина 0x7FFF qw зупинялась за 1 qw
 * до кінця (VIF1 DMA timeout qwc_left=1), а 53 760 qw кадру однією частиною — ні; частини по 0x7FF8. Регістри DMA пишуться напряму (EE User's Manual 5: Dn_CHCR / MADR / QWC).
 * Умова: GS вільний і FINISH попередньої черги вже дочекались (gs_sync_idle / хук показу). CSR.FINISH на виході
 * встановлений (FINISH пакета) — його чекає наступний gsKit_queue_exec; скидати не можна (так гра зависала після
 * --vshot). buf — вирівняний на 64, bytes кратне 64 (InvalidDCache не зачіпає сусідні рядки кешу). 1 — успіх. */
#ifdef _EE
#define D1_CHCR ((volatile u32 *)0x10009000)
#define D1_MADR ((volatile u32 *)0x10009010)
#define D1_QWC  ((volatile u32 *)0x10009020)
#define D2_CHCR ((volatile u32 *)0x1000A000)
#define D2_MADR ((volatile u32 *)0x1000A010)
#define D2_QWC  ((volatile u32 *)0x1000A020)
#define VIF1_STAT_REG ((volatile u32 *)0x10003C00)
static int gs_download(unsigned addr, int fbw, int psm, int w, int h, void *buf, unsigned long bytes) {
    static u64 pkt[12] __attribute__((aligned(64)));
    unsigned long left = bytes / 16ul;
    u8 *dst = (u8 *)buf;
    unsigned t;
    int ok = 1;
    if (bytes % 128ul) { printf("[gs] download: %lu B is not a multiple of 128\n", bytes); return 0; }
    pkt[0] = 5ull | (1ull << 15) | (1ull << 60);   /* GIFtag: NLOOP 5, EOP, PACKED, NREG 1 */
    pkt[1] = 0xEull;                                /* REGS: A+D */
    pkt[2] = GS_SETREG_BITBLTBUF(addr / 256u, (unsigned)fbw, (unsigned)psm, 0, 0, 0); pkt[3] = GS_BITBLTBUF;
    pkt[4] = GS_SETREG_TRXPOS(0, 0, 0, 0, 0);                                           pkt[5] = GS_TRXPOS;
    pkt[6] = GS_SETREG_TRXREG(w, h);                                                    pkt[7] = GS_TRXREG;
    pkt[8] = 0;                                                                         pkt[9] = GS_FINISH;
    pkt[10] = GS_SETREG_TRXDIR(1);                                                      pkt[11] = GS_TRXDIR;
    FlushCache(0);
    *GS_CSR = 2;   /* скинути подію FINISH (подію кінця черги вже дочекались); її знову встановить FINISH пакета */
    *D2_MADR = (u32)pkt & 0x0FFFFFFFu;
    *D2_QWC = 6;
    *D2_CHCR = 0x101;   /* DIR = з пам'яті, нормальний режим, STR */
    for (t = plat_cycles(); *D2_CHCR & 0x100;)
        if ((unsigned)(plat_cycles() - t) > 294912u * 100u) {
            *D2_CHCR = 0;   /* зупинити канал: pkt статичний, але GIF не має лишитися зайнятим */
            printf("[gs] download: GIF DMA timeout\n");
            return 0;
        }
    for (t = plat_cycles(); !(*GS_CSR & 2);) if ((unsigned)(plat_cycles() - t) > 294912u * 100u) { printf("[gs] download: FINISH timeout\n"); break; }
    InvalidDCache(buf, (u8 *)buf + bytes - 1);
    *VIF1_STAT_REG = 1u << 23;   /* FDR: FIFO VIF1 — з GS у пам'ять */
    GS_SETREG_BUSDIR(1);
    while (left) {
        unsigned n = left > 0x7FF8ul ? 0x7FF8u : (unsigned)left;
        *D1_MADR = (u32)dst & 0x0FFFFFFFu;
        *D1_QWC = n;
        *D1_CHCR = 0x100;   /* DIR = у пам'ять, нормальний режим, STR */
        for (t = plat_cycles(); *D1_CHCR & 0x100;)
            if ((unsigned)(plat_cycles() - t) > 294912u * 500u) {
                *D1_CHCR = 0;   /* зупинити канал до повернення: викликач звільняє buf (інакше DMA пише у звільнене) */
                printf("[gs] download: VIF1 DMA timeout qwc_left=%u\n", (unsigned)*D1_QWC);
                ok = 0;
                break;
            }
        if (!ok) break;
        dst += (unsigned long)n * 16ul;
        left -= n;
    }
    GS_SETREG_BUSDIR(0);
    *VIF1_STAT_REG = 0;
    if (!(*GS_CSR & 2)) printf("[gs] download: warning: CSR.FINISH not set after transfer\n");
    InvalidDCache(buf, (u8 *)buf + bytes - 1);
    return ok;
}
#endif

/* ---- Рендер-ціль GS як джерело програмної поверхні (2026-12-11) ----
 * scrSurfaceTiles запікає підлогу: surf1 = surface_create(room_width, room_height), тайли в surf1, потім
 * draw_surface_ext(surf1, 0, 0, 3, 3, …) у global.surf3 (×3). У малих кімнатах (≤ SOFT_MIN_AREA, напр. rmPizzaHut1
 * 400×360) surf1 — RT у VRAM, а surf3 — програмна; раніше такий виклик відкидався («GS render target as source for
 * software surface»), і в магазині не було підлоги. Тепер вміст RT читається з VRAM у RAM (після кінця всієї
 * відправленої черги) і стає джерелом: RGB — з RT, альфа — з площини P (точна альфа D3D8, шкала 0..255), якщо вона
 * дійсна, інакше з альфи RT (шкала GS). Копія дійсна, доки RT не була ціллю, не створювалась і не звільнялась
 * (s_rt_epoch). */
static unsigned *s_rtdl;            /* stride×h пікселів 0xAABBGGRR */
static int s_rtdl_id = -1, s_rtdl_w, s_rtdl_h, s_rtdl_stride;   /* w — логічна ширина поверхні, stride — кратна 32 */
static unsigned s_rtdl_epoch;
static unsigned long s_rtdl_n;      /* читань RT з VRAM (журнал) */
static void gs_sync_idle(void);
static void rtdl_drop(void) { free(s_rtdl); s_rtdl = 0; s_rtdl_id = -1; }
static void rtdl_forget(int id) { if (s_rtdl_id == id) rtdl_drop(); }   /* звільнена поверхня: копія більше не потрібна */
static unsigned *rt_read32(unsigned addr, int fbw, int w, int h) {
    unsigned long bytes = (unsigned long)w * (unsigned long)h * 4ul;   /* w кратне 32: рядок — 128 байтів */
    unsigned *buf = (unsigned *)memalign(64, bytes);
    if (!buf) { gm_alloc_fail("render target read", bytes); return 0; }
#ifdef _EE
    if (!gs_download(addr, fbw, GS_PSM_CT32, w, h, buf, bytes)) { free(buf); return 0; }
#else
    gssim_download32(addr, fbw, w, h, buf);
#endif
    return buf;
}
static int rt_download(int id) {
    const Surf *s = &s_surf[id];
    int w = (s->w + 31) & ~31, h = s->h;   /* ширина кратна 32: обсяг передачі кратний 128 байтам (див. gs_download) */
    unsigned *rgb, *pp = 0;
    unsigned long k, n;
    if (s_rtdl && s_rtdl_id == id && s_rtdl_epoch == s_rt_epoch) return 1;
    rtdl_drop();
    if (w > s->fbw * 64) return 0;
    gs_sync_idle();
    rgb = rt_read32(s->addr, s->fbw, w, h);
    if (!rgb) { printf("[gs] surface %d: read from VRAM failed\n", id); return 0; }
    if (s->paddr && s->p_valid) {
        pp = rt_read32(s->paddr, s->fbw, w, h);
        if (!pp) { free(rgb); printf("[gs] surface %d: read of alpha plane failed\n", id); return 0; }
    }
    n = (unsigned long)w * (unsigned long)h;
    for (k = 0; k < n; k++) {
        int x = (int)(k % (unsigned long)w), y = (int)(k / (unsigned long)w);
        /* dtrack: P справжня лише в d, поза d — точна бінарна альфа RT (p_batch_prep) */
        int use_p = pp && (!s->dtrack || (x >= s->d[0] && x < s->d[2] && y >= s->d[1] && y < s->d[3]));
        rgb[k] = (rgb[k] & 0x00FFFFFFu) | ((use_p ? (pp[k] & 255u) : tex_alpha_from_gs(rgb[k] >> 24)) << 24);
    }
    printf("[gs] surface %d %dx%d: GS render target read into RAM as a software source (alpha %s)\n", id, s->w, s->h,
           pp ? "plane P" : "of RT");
    free(pp);
    s_rtdl = rgb; s_rtdl_id = id; s_rtdl_w = s->w; s_rtdl_h = h; s_rtdl_stride = w; s_rtdl_epoch = s_rt_epoch;
    s_rtdl_n++;
    return 1;
}
static unsigned fetch_rtdl(const SSampler *sm, int x, int y) {
    const unsigned *px = (const unsigned *)sm->src;
    if (x < 0) x = 0; else if (x >= s_rtdl_w) x = s_rtdl_w - 1;
    if (y < 0) y = 0; else if (y >= s_rtdl_h) y = s_rtdl_h - 1;
    return px[y * s_rtdl_stride + x];
}

/* Малювання поверхні-джерела з cb_ok (R1.9.2, меню: global.surf1 400×320 шість разів на весь екран, а вміст — лише назва
 * й пункти): поза cb альфа джерела 0, а для bm_normal / bm_add (Cs·As + Cd·…, As = At·Av) нульова альфа — тотожність
 * (GS: ((Cs − Cd)·0 >> 7) + Cd = Cd; Cs·0 + Cd = Cd). Тож ножиці звужуються до образу cb (+ запас) на цілі: пікселі поза
 * ним не змінились би, решта растеризується так само (ножиці не впливають на інтерполяцію). Образ — за афінним
 * відображенням UV → XY кожного трикутника; виродженій UV — звичайний шлях. */
static void __attribute__((noinline)) cb_draw(const Surf *s, const PV *pv, int n, const GsTexBind *b) {
    float m = s_interp ? 2.0f : 1.0f;   /* текселі: білінійна вибірка зачіпає сусідів */
    float cu0 = (float)s->cb[0] - m, cv0 = (float)s->cb[1] - m, cu1 = (float)s->cb[2] + m, cv1 = (float)s->cb[3] + m;
    float X0 = 1e9f, Y0 = 1e9f, X1 = -1e9f, Y1 = -1e9f;
    int k, r[4], sc[4];
    if (s->cb[0] >= s->cb[2] || s->cb[1] >= s->cb[3]) { s_pbind = 0; s_pbind_ok = 0; s_src_abin = 0; return; }   /* джерело порожнє */
    for (k = 0; k + 2 < n; k += 3) {
        const PV *a = &pv[k], *p1 = &pv[k + 1], *p2 = &pv[k + 2];
        float du1 = p1->u - a->u, dv1 = p1->v - a->v, du2 = p2->u - a->u, dv2 = p2->v - a->v, det = du1 * dv2 - du2 * dv1;
        float dx1 = p1->x - a->x, dy1 = p1->y - a->y, dx2 = p2->x - a->x, dy2 = p2->y - a->y;
        float ax, bx, ay, by, tx0, ty0, tx1, ty1, ix0 = 1e9f, iy0 = 1e9f, ix1 = -1e9f, iy1 = -1e9f;
        int c;
        if (fabsf(det) < 1e-4f) { gs_draw_batch(b, 0, 0); return; }
        ax = (dx1 * dv2 - dx2 * dv1) / det; bx = (du1 * dx2 - du2 * dx1) / det;
        ay = (dy1 * dv2 - dy2 * dv1) / det; by = (du1 * dy2 - du2 * dy1) / det;
        for (c = 0; c < 4; c++) {
            float u = (c & 1) ? cu1 : cu0, v = (c & 2) ? cv1 : cv0;
            float x = a->x + ax * (u - a->u) + bx * (v - a->v), y = a->y + ay * (u - a->u) + by * (v - a->v);
            if (x < ix0) ix0 = x;
            if (x > ix1) ix1 = x;
            if (y < iy0) iy0 = y;
            if (y > iy1) iy1 = y;
        }
        tx0 = fminf(a->x, fminf(p1->x, p2->x)); tx1 = fmaxf(a->x, fmaxf(p1->x, p2->x));
        ty0 = fminf(a->y, fminf(p1->y, p2->y)); ty1 = fmaxf(a->y, fmaxf(p1->y, p2->y));
        if (ix0 < tx0) ix0 = tx0;
        if (ix1 > tx1) ix1 = tx1;
        if (iy0 < ty0) iy0 = ty0;
        if (iy1 > ty1) iy1 = ty1;
        if (ix0 > ix1 || iy0 > iy1) continue;
        if (ix0 < X0) X0 = ix0;
        if (ix1 > X1) X1 = ix1;
        if (iy0 < Y0) Y0 = iy0;
        if (iy1 > Y1) Y1 = iy1;
    }
    if (X0 > X1 || Y0 > Y1) { s_pbind = 0; s_pbind_ok = 0; s_src_abin = 0; return; }
    r[0] = (int)floorf(X0) - 1; r[1] = (int)floorf(Y0) - 1; r[2] = (int)floorf(X1) + 2; r[3] = (int)floorf(Y1) + 2;
    memcpy(sc, s_sc, sizeof sc);
    if (r[0] < sc[0]) r[0] = sc[0];
    if (r[1] < sc[1]) r[1] = sc[1];
    if (r[2] > sc[2]) r[2] = sc[2];
    if (r[3] > sc[3]) r[3] = sc[3];
    if (r[0] >= r[2] || r[1] >= r[3]) { s_pbind = 0; s_pbind_ok = 0; s_src_abin = 0; return; }
    s_cb_draws++;
    memcpy(s_sc, r, sizeof r);
    emit_target_regs(0);
    gs_draw_batch(b, 0, 0);
    memcpy(s_sc, sc, sizeof sc);
    emit_target_regs(0);
}
static HM_TAIL void shot_draw(PV *pv, int n) {
    static GsSlot slot HM_BSS_TAIL = { 0 };
    GsTexBind b;
    int k;
    if (!s_shot.used) return;
    memset(&b, 0, sizeof b);
    slot.addr = s_shot.addr; slot.valid = 1;
    b.slot = &slot; b.psm = GS_PSM_CT32; b.tbw = (s_shot.pw + 63) / 64; b.tw = log2ceil(s_shot.pw); b.th = log2ceil(s_shot.ph);
    b.w = s_shot.pw; b.h = s_shot.ph; b.uscale = 1.0f;
    /* Квад (0,0)…(w,h) порту ширший за екран (ціле 2×: −80…718), а UV у GS додатні — тож малюємо рівно прямокутник
     * знімка: кут (u, v) знімка = піксель кадру (2u, v) = точка порту ((2u − ox) / kx, (v − oy) / ky) → афінно в квад гри */
    if (n != 6) return;
    {
        PV q0 = pv[0], q1 = pv[1], q2 = pv[2], o[4];
        float du = q1.u - q0.u, dv = q2.v - q1.v;   /* квад quad(): q0 (0,0), q1 (w,0), q2 (w,h) */
        if (du == 0 || dv == 0) return;
        for (k = 0; k < 4; k++) {
            float u = (k == 1 || k == 2) ? (float)s_shot.pw : 0, v = k >= 2 ? (float)s_shot.ph : 0;
            float a = ((2.0f * u - s_shot.ox) / s_shot.kx - q0.u) / du, c = ((v - s_shot.oy) / s_shot.ky - q0.v) / dv;
            o[k] = q0;   /* колір і альфа однакові в усіх кутах (draw_sprite_ext) */
            o[k].x = q0.x + (q1.x - q0.x) * a + (q2.x - q1.x) * c;
            o[k].y = q0.y + (q1.y - q0.y) * a + (q2.y - q1.y) * c;
            o[k].u = u; o[k].v = v;
        }
        pv[0] = o[0]; pv[1] = o[1]; pv[2] = o[2]; pv[3] = o[0]; pv[4] = o[2]; pv[5] = o[3];
    }
    batch_reset();
    for (k = 0; k + 2 < n; k += 3) add_tri(&pv[k], &pv[k + 1], &pv[k + 2], 0);
    s_pbind = 0; s_pbind_ok = 0;
    gs_draw_batch(&b, 0, 0);
}
static int s_merged;   /* статистика: останній draw_pv приєднав трикутники до відкритого пакета */
static void draw_pv(int kind, int index, int frame, PV *pv, int n) {
    int k;
    if (s_pend.on) {
        if ((s_target < 0 || s_pend.kind < 0 || target_is_rt()) && kind == s_pend.kind && index == s_pend.index && frame == s_pend.frame &&
            s_bnv + 2 * n + 16 < BATCH_V && s_bnp + n + 4 < BATCH_P) {
            for (k = 0; k + 2 < n; k += 3) add_tri(&pv[k], &pv[k + 1], &pv[k + 2], 0);
            s_merged = 1;
            return;
        }
        /* kind >= 0: перша умова pend_add_texture — тут, щоб для сталого kind < 0 (plat_draw_color_tris) виклик згортався,
         * як коли pend_add_texture вбудовувалась (інакше клон plat_draw_tex_tris росте й зсуває гарячий код) */
        if (kind >= 0 && s_bnv + 2 * n + 16 < BATCH_V && s_bnp + n + 4 < BATCH_P && pend_add_texture(kind, index, frame, pv, n)) {
            s_merged = 1;
            return;
        }
        pend_flush();
    }
    if (s_target >= 0 && s_surf[s_target].kind == 2) {
        /* ціль — програмна поверхня */
        SSampler sm;
        if (kind < 0) { soft_tris(pv, n, 0); return; }
        if (kind == GM_TEX_SURFACE) {
            if (!plat_surface_exists(index)) return;
            if (s_surf[index].kind == 1) {   /* RT → копія з VRAM (див. rt_download) */
                if (!rt_download(index)) return;
                s_surf[index].room_used = s_room_epoch;
                sm.fetch = fetch_rtdl; sm.src = s_rtdl; sm.uscale = 1.0f; sm.kind = 0;
            } else {
                s_surf[index].room_used = s_room_epoch;
                ss_sampler(s_surf[index].soft, &sm);
            }
        } else if (kind == GM_TEX_DYN) {
            /* знімок: вибірка kind 0 з розпакуванням на вимогу; ціль — блоками 128×128 (clip), щоб кожен блок читав
             * кілька тайлів знімка (кеш), а не весь рядок. Обчислення пікселя від clip не залежить — результат той
             * самий, що одним викликом (перевірка: hm_gssim --dyn-ref, хеш поверхні) */
            SSSnap *sn = dyn_get(index);
            int sc[4], bx, by;
            if (!sn) return;
            if (dyn_draw(sn, pv, n)) return;
            ss_snap_sampler(sn, &sm);
            memcpy(sc, s_sc, sizeof sc);
            for (by = sc[1] & ~(SS_TILE - 1); by < sc[3]; by += SS_TILE)
                for (bx = sc[0] & ~(SS_TILE - 1); bx < sc[2]; bx += SS_TILE) {
                    s_sc[0] = bx > sc[0] ? bx : sc[0];
                    s_sc[1] = by > sc[1] ? by : sc[1];
                    s_sc[2] = bx + SS_TILE < sc[2] ? bx + SS_TILE : sc[2];
                    s_sc[3] = by + SS_TILE < sc[3] ? by + SS_TILE : sc[3];
                    soft_tris(pv, n, &sm);
                }
            memcpy(s_sc, sc, sizeof sc);
            return;
        } else {
            int i = tex_find(kind, index, frame);
            TexEntry *e = tex_entry(i);
            if (!e || !tex_use(e, s_pf)) return;
            sm.fetch = fetch_tex; sm.src = e; sm.uscale = 1.0f; sm.kind = 2;
        }
        soft_tris(pv, n, &sm);
        return;
    }
    if (kind == GM_TEX_DYN) {   /* у HM знімок поверхні малюється лише в програмну поверхню (objSurfacer: surf3) */
        if (index == DYN_SCREEN) { shot_draw(pv, n); return; }
        static int seen;
        once("dynamic sprite drawn to a GS target is not supported", &seen);
        return;
    }
    if (kind < 0) {
        u64 al[1];
        int mode;
        batch_reset();
        for (k = 0; k + 2 < n; k += 3) add_tri(&pv[k], &pv[k + 1], &pv[k + 2], 0);
        /* відкласти для об'єднання з наступними (ціль — екран або рендер-ціль GS). Багатопрохідне змішування:
         * кожен канальний прохід пише лише свій канал, площина P — окремий буфер, тож порядок трикутників у межах
         * каналу той самий. Крім bm_max (mode 2): після канальних проходів — спільний прохід Cs·As. */
        if (gs_blend_passes(s_blend_src, s_blend_dst, al, &mode) == 1 || mode != 2) {
            s_pend.on = 1; s_pend.kind = -1; s_pend.index = 0; s_pend.frame = 0; s_pend.grey = 1; s_pend.mp = 0; s_pend.pb_ok = 0;
            s_pend.ab = 1;
            return;
        }
        s_pbind = 0; s_pbind_ok = 1; s_src_abin = 1;
        gs_draw_batch(0, 0, 1);
        return;
    }
    if (kind == GM_TEX_SURFACE) {
        Surf *s;
        if (!plat_surface_exists(index) || index == s_target) return;
        s = &s_surf[index];
        s->room_used = s_room_epoch;
        if (s->kind == 2) { if (s->soft->fx != 2 || !draw_smooth_surface_gs(s->soft, pv, n)) draw_soft_surface_gs(s->soft, pv, n); return; }
        {
            static GsSlot rt_slot;
            GsTexBind b;
            rt_slot.addr = s->addr; rt_slot.valid = 1;
            b.slot = &rt_slot; b.psm = GS_PSM_CT32; b.tbw = s->fbw; b.tw = log2ceil(s->w); b.th = log2ceil(s->h);
            b.w = s->w; b.h = s->h; b.clut_addr = 0; b.uoff = 0; b.voff = 0; b.uscale = 1.0f;
            batch_reset();
            for (k = 0; k + 2 < n; k += 3) add_tri(&pv[k], &pv[k + 1], &pv[k + 2], 0);
            {
                u64 al[1];
                int mode, c;
                if (gs_blend_passes(s_blend_src, s_blend_dst, al, &mode) == 2 && s->w <= 512 && s->h <= 512) {
                    /* D-69: перше використання як джерела — лише RGB (перенесення каналів): альфа цієї поверхні
                     * нікому не потрібна (освітлення: bm_subtract) — площину P більше не ведемо, VRAM — текстурам */
                    if (!s->alpha_read && s->paddr) {
                        vram_free_rt(s->paddr);
                        s->paddr = 0;
                        s->p_valid = 0;
                        s->dtrack = 0;
                    }
                    /* DEVIATION(D-67): колір джерела з поверхні — байт k поверхні переноситься в її альфу (rt_shuffle),
                     * далі прохід k: As = At·Av = S_k · Cv_k (альфа вершини = канал k кольору вершини) */
                    d_full(s);   /* альфу джерела буде перезаписано байтами RGB: P має бути справжньою скрізь */
                    s->cb_ok = 0;
                    if (target_is_rt()) s_surf[s_target].dtrack = 0;   /* P цілі нижче стає недійсною */
                    set_test(target_is_rt());
                    for (c = 0; c < 3; c++) {
                        u64 msk = 0xFF000000ull | (0x00FFFFFFull & ~(0xFFull << (8 * c)));
                        rt_shuffle(s, s->addr, c);
                        emit_target_regs(msk);
                        set_test(target_is_rt());
                        if (mode == 3) set_alpha(ALPHA_REG(AB_CS, AB_ZERO, C_AS, AB_CD, 0));
                        else set_alpha(ALPHA_REG(AB_ZERO, AB_CD, C_AS, AB_CD, 0));
                        set_tex(&b);
                        batch_emit(&b, c);
                        s_st.passes++;
                    }
                    emit_target_regs(0);
                    s->alpha_lost = 1;   /* альфа поверхні тепер — байт B */
                    s->alpha_dirty = 1;
                    if (target_is_rt()) s_surf[s_target].p_valid = 0;
                    if (mode == 2) {
                        static int seen;
                        once("bm_max with surface source: alpha after shuffle is approximate", &seen);
                    }
                } else {
                    if (!s->paddr && !s->alpha_read) {
                        static int seen;
                        once("surface used as an alpha source after RGB-only use: alpha approximate (D-69)", &seen);
                    }
                    s->alpha_read = 1;
                    if (s->paddr && s->p_valid && s->alpha_dirty) {   /* точна альфа: P.R → альфа поверхні */
                        if (!s->dtrack) rt_shuffle(s, s->paddr, 0);
                        else if (s->d[0] < s->d[2]) {   /* поза d альфа RT уже точна (p_batch_prep) */
                            memcpy(s_psc, s->d, sizeof s_psc);
                            s_psc_on = 1;
                            rt_shuffle(s, s->paddr, 0);
                            s_psc_on = 0;
                        }
                        s->alpha_dirty = 0;
                        emit_target_regs(0);
                    }
                    s_pbind = 0; s_pbind_ok = 0;   /* поверхня-джерело не має варіанта alpha->rgb (D-69) */
                    if (s->cb_ok && s_blend_src == 5 && (s_blend_dst == 6 || s_blend_dst == 2)) cb_draw(s, pv, n, &b);
                    else gs_draw_batch(&b, 0, 0);
                }
            }
        }
        return;
    }
    {
        int i = tex_find(kind, index, frame);
        TexEntry *e = tex_entry(i);
        GsTex *g;
        int npx, npy, px, py;
        int px0 = 0, px1, py0 = 0, py1;
        if (!e || !(g = gstex_of(e))) return;
        npx = g->npx; npy = g->npy;
        px1 = npx - 1; py1 = npy - 1;
        if (npx > 1 || npy > 1) {
            /* лише шматки, що перетинають UV многокутника: раніше прив'язувались (і завантажувались) усі шматки
             * великої текстури, хоча трикутники потрапляли в один (тайли з background0 у кімнаті сну — ~1.3 МБ
             * завантажень на кадр). Решту шматків відсікання (clip_rect за UV) і так відкидало. */
            float umin = pv[0].u, umax = pv[0].u, vmin = pv[0].v, vmax = pv[0].v;
            for (k = 1; k < n; k++) {
                if (pv[k].u < umin) umin = pv[k].u;
                if (pv[k].u > umax) umax = pv[k].u;
                if (pv[k].v < vmin) vmin = pv[k].v;
                if (pv[k].v > vmax) vmax = pv[k].v;
            }
            px0 = (int)floorf(umin / (float)g->pw); px1 = (int)floorf(umax / (float)g->pw);
            py0 = (int)floorf(vmin / (float)g->ph); py1 = (int)floorf(vmax / (float)g->ph);
            if (px0 < 0) px0 = 0;
            if (py0 < 0) py0 = 0;
            if (px1 > npx - 1) px1 = npx - 1;
            if (py1 > npy - 1) py1 = npy - 1;
        }
        for (py = py0; py <= py1; py++)
            for (px = px0; px <= px1; px++) {
                GsTexBind b, bv[3];
                const GsTexBind *bch[3] = { 0, 0, 0 };
                int chan_mode;
                u64 al[1];
                unsigned tb = plat_cycles();
                s_pin_id++;
                if (!bind_piece(e, px, py, &b)) { s_st.bind_cyc += plat_cycles() - tb; continue; }
                if (gs_blend_passes(s_blend_src, s_blend_dst, al, &chan_mode) == 2) {
                    int c;
                    for (c = 0; c < 3; c++) if (bind_variant(e, &b, c, &bv[c])) bch[c] = &bv[c];
                    if (!bch[0] || !bch[1] || !bch[2] || !b.slot->valid) bch[0] = 0;
                }
                s_st.bind_cyc += plat_cycles() - tb;
                {
                    float uv[4] = { (float)(px * g->pw), (float)(py * g->ph), (float)((px + 1) * g->pw), (float)((py + 1) * g->ph) };
                    if (g->grey < 0) {
                        int c;
                        g->grey = 1;
                        if (e->fmt != TEX_FMT_T8 || (!e->clut && !tex_use(e, s_pf))) g->grey = 0;
                        else for (c = 0; c < 256; c++) {
                            unsigned cc = e->clut[c];
                            if ((cc & 255u) != ((cc >> 8) & 255u) || (cc & 255u) != ((cc >> 16) & 255u)) { g->grey = 0; break; }
                        }
                    }
                    unsigned tq = plat_cycles();
                    batch_reset();
                    for (k = 0; k + 2 < n; k += 3) add_tri(&pv[k], &pv[k + 1], &pv[k + 2], (npx > 1 || npy > 1) ? uv : 0);
                    if ((s_target < 0 || target_is_rt()) && npx == 1 && npy == 1 && !bch[0] &&
                        gs_blend_passes(s_blend_src, s_blend_dst, al, &chan_mode) == 1) {
                        s_pend.on = 1; s_pend.kind = kind; s_pend.index = index; s_pend.frame = frame;
                        s_pend.b = b; s_pend.grey = g->grey; s_pend.mp = 0; s_pend.pb_ok = 0;
                        s_pend.ab = target_is_rt() && tex_abin(e, g);
                        if (target_is_rt() && s_surf[s_target].paddr && s_surf[s_target].p_valid &&
                            bind_variant(e, &b, 3, &s_pend.pb) && b.slot->valid) s_pend.pb_ok = 1;
                        s_seg[0].k0 = 0; s_seg[0].off0 = 0; s_seg[0].b = b; s_nseg = 1;
                        s_seg[0].pb = s_pend.pb; s_seg[0].pb_ok = s_pend.pb_ok;
                        s_st.batch_cyc += plat_cycles() - tq;
                        continue;
                    }
                    /* Багатопрохідне bm_subtract (1) / src_color+one (3) — теж у відкритий пакет (лише та сама текстура):
                     * канальний прохід k пише лише канал k (FBMSK), а змішування канально незалежне, тож порядок
                     * трикутників у кожному каналі той самий. Крім bm_max (2): там спільний прохід Cs·As після каналів.
                     * Сірість (1 прохід замість 3) — за всім пакетом: для сірого джерела результат той самий.
                     * Туторіал: розгортка sprScanlines (bm_subtract), ~120 окремих пакетів на кадр. */
                    if (s_target < 0 && npx == 1 && npy == 1 && bch[0] &&
                        gs_blend_passes(s_blend_src, s_blend_dst, al, &chan_mode) == 2 && (chan_mode == 1 || chan_mode == 3)) {
                        s_pend.on = 1; s_pend.kind = kind; s_pend.index = index; s_pend.frame = frame;
                        s_pend.b = b; s_pend.grey = g->grey; s_pend.mp = 1; s_pend.pb_ok = 0; s_pend.ab = 0;
                        s_pend.bv[0] = bv[0]; s_pend.bv[1] = bv[1]; s_pend.bv[2] = bv[2];
                        s_nseg = 1;
                        s_st.batch_cyc += plat_cycles() - tq;
                        continue;
                    }
                    {
                        GsTexBind bp;
                        s_pbind = 0; s_pbind_ok = 0;
                        unsigned te = plat_cycles();
                        if (target_is_rt() && s_surf[s_target].paddr && s_surf[s_target].p_valid && bind_variant(e, &b, 3, &bp) && b.slot->valid) {
                            s_pbind = &bp; s_pbind_ok = 1; s_src_abin = !bch[0] && tex_abin(e, g);
                            gs_draw_batch(&b, bch[0] ? bch : 0, g->grey);
                        } else {
                            gs_draw_batch(&b, bch[0] ? bch : 0, g->grey);
                        }
                        s_st.emit_cyc += plat_cycles() - te;
                    }
                    s_st.batch_cyc += plat_cycles() - tq;
                }
            }
    }
}

#define MAXV 768
static void screen_guard(void);
/* ---- R1.9.1 (б): час GS за категоріями — налагодження на консолі (PCSX2 і hm_gssim час GS не моделюють) ----
 * Увімкнено (main_ps2.c, DEBUG: SELECT + □): на кожній зміні категорії малювання накопичена черга виконується, EE
 * чекає FINISH, час від відправлення до кінця GS додається до категорії. Кадр серіалізується (конвеєр і перекриття
 * EE / GS вимкнені на час вимірювання) — суми категорій показують, куди йде час GS. Малювання поза кадром (логіка)
 * потрапляє в першу категорію кадру. */
enum { GSC_COLOR, GSC_TEX, GSC_SOFT, GSC_RT, GSC_LIGHT, GSC_N };
static int s_frame_open;
static int s_gsprof, s_gsc;
#ifndef _EE
void gssim_wait(void);
void gssim_px_counts(unsigned long *tex, unsigned long *flat);
static unsigned long s_gsc_px;   /* hm_gssim: лічильник пікселів на початку поточного відрізка */
#endif
static unsigned s_gsc_cyc[GSC_N], s_gsc_frames;
static void gsc_segment_end(void) {
#ifdef _EE
    unsigned t0 = plat_cycles();
    pend_flush();
    gs_queue_exec_safe();
    ss_queue_kicked();
    s_owed = 0;
    dmaKit_wait_fast();
    while (!(*GS_CSR & 2)) if ((unsigned)(plat_cycles() - t0) > 294912u * 100u) break;
    s_gsc_cyc[s_gsc] += plat_cycles() - t0;
#else
    /* hm_gssim: час GS не моделюється — категорія отримує кількість растеризованих пікселів відрізка */
    unsigned long pt, pf;
    pend_flush();
    gs_queue_exec_safe();
    ss_queue_kicked();
    gssim_wait();
    gssim_px_counts(&pt, &pf);
    s_gsc_cyc[s_gsc] += (unsigned)(pt + pf - s_gsc_px);
    s_gsc_px = pt + pf;
#endif
}
/* --px-calls F (hm_gssim і PS2 DEBUG): у кадрі F кожен виклик малювання окремо — hm_gssim: растеризовані пікселі;
 * PS2: такти GS (виклик відправляється й чекається окремо, кадр серіалізується). Підпис: категорія, змішування, вид /
 * індекс текстури, ціль. Рядок друкується на вході наступного виклику (і в кінці кадру). Лише для вимірів. */
static int s_pxc_on, s_pxc_kind = -9, s_pxc_index, s_pxc_n;
static int s_pxc_cat, s_pxc_bs, s_pxc_bd, s_pxc_tgt;
static unsigned long s_pxc_px;
static void pxc_take(void);
void plat_gs_px_calls(int on) {
    if (on && !s_pxc_on) { s_pxc_kind = -9; pxc_take(); }
    s_pxc_on = on; s_pxc_n = 0; s_pxc_kind = -9;
}
static void __attribute__((noinline)) pxc_take(void) {
    unsigned long v;
#ifdef _EE
    unsigned t0 = plat_cycles();
    pend_flush();
    gs_queue_exec_safe();
    ss_queue_kicked();
    s_owed = 0;
    dmaKit_wait_fast();
    while (!(*GS_CSR & 2)) if ((unsigned)(plat_cycles() - t0) > 294912u * 100u) break;
    v = (unsigned long)((unsigned long long)(unsigned)(plat_cycles() - t0) * 10000ull / 294912ull);   /* 0.1 мкс */
    if (s_pxc_kind != -9 && v >= 10ul)
        printf("[pxc] %d cat=%d blend=%d,%d kind=%d idx=%d target=%d us10=%lu\n", s_pxc_n, s_pxc_cat, s_pxc_bs, s_pxc_bd,
               s_pxc_kind, s_pxc_index, s_pxc_tgt, v);
#else
    unsigned long pt, pf;
    pend_flush();
    gs_queue_exec_safe();
    ss_queue_kicked();
    gssim_wait();
    gssim_px_counts(&pt, &pf);
    v = pt + pf;
    if (s_pxc_kind != -9 && v != s_pxc_px)
        printf("[pxc] %d cat=%d blend=%d,%d kind=%d idx=%d target=%d px=%lu\n", s_pxc_n, s_pxc_cat, s_pxc_bs, s_pxc_bd,
               s_pxc_kind, s_pxc_index, s_pxc_tgt, v - s_pxc_px);
    s_pxc_px = v;
#endif
}
static void gsc(int cat) {
    if (s_pxc_on) {
        pxc_take();
        s_pxc_n++; s_pxc_cat = cat; s_pxc_bs = s_blend_src; s_pxc_bd = s_blend_dst; s_pxc_tgt = s_target;
        if (cat == GSC_COLOR || cat == GSC_LIGHT) { s_pxc_kind = -1; s_pxc_index = -1; }
        else if (s_pxc_kind == -9) s_pxc_kind = -2;
    }
    if (s_gsprof && s_frame_open && cat != s_gsc) { gsc_segment_end(); s_gsc = cat; }
}
void plat_gs_gsprof(int on) { s_gsprof = on; memset(s_gsc_cyc, 0, sizeof s_gsc_cyc); s_gsc_frames = 0; }
int plat_gs_gsprof_on(void) { return s_gsprof; }
/* середній час GS на кадр за категоріями, такти EE; повертає к-сть кадрів (0 — немає даних) і скидає */
unsigned plat_gs_gsprof_take(unsigned out[5]) {
    unsigned k, n = s_gsc_frames;
    for (k = 0; k < GSC_N; k++) out[k] = n ? s_gsc_cyc[k] / n : 0;
    memset(s_gsc_cyc, 0, sizeof s_gsc_cyc);
    s_gsc_frames = 0;
    return n;
}
static int gsc_of(int kind, int index) {
    s_pxc_kind = kind; s_pxc_index = index;   /* --px-calls: підпис наступного виклику gsc */
    if (kind < 0) return GSC_COLOR;
    if (kind == GM_TEX_SURFACE) return (plat_surface_exists(index) && s_surf[index].kind == 2) ? GSC_SOFT : GSC_RT;
    return GSC_TEX;
}
/* ---- R1.9.1 (б), крок 2: відправлення черги кадру частинами ----
 * Вимір на консолі (2026-11-21, туторіал 448i): GS кадру N перекривався лише з логікою N+1, а чергу N+1 EE будує
 * під час малювання й відправляє в кінці, тож період ≈ малювання EE 7.8 мс + GS 8.9 мс = 16.7 мс — межа vsync,
 * ≈ 40 кадрів/с. Тепер, коли кадр уже відкрито (показ попереднього виконано в plat_frame_begin), черга
 * відправляється, щойно з минулого відправлення набралось s_part_kb КБ роботи GS (пакети в пулі + передачі за
 * посиланням з пам'яті EE): GS малює частину k, поки EE будує k+1. Порядок команд GS той самий (частини
 * виконуються послідовно; gsKit_queue_exec чекає FINISH попередньої й перемикає пул), тож кадр той самий.
 * Межа — вхід у plat_draw_tex_tris: тут усі пакети в пулі дописані (відкритий об'єднаний пакет s_pend живе на
 * EE і потрапить у пул лише в pend_flush). Пам'ять, яку читає DMA: текстури закріплені до кінця DMA кадру
 * (tex_use / s_pf), тайли програмних поверхонь — за пакетами (soft_surf.c: ss_queue_kicked, dma_batch).
 * Не діє з --gsprof (кадр серіалізується за категоріями). gs_avg у журналі тоді — хвіст: від останньої частини
 * до FINISH (частина GS, що не перекрилась з малюванням EE). */
/* За замовчуванням 128 КБ (знову з 2026-11-29, рішення автора). 2026-11-26 вимикали (0): у меню частини знижували
 * частоту (41–56 кадр/с проти 59.9), і автор бачив рідкісне блимання лого меню чорним на кадр (кадри hm_gssim меню
 * 1–1800 побайтно ті самі — таймінг заліза; причину не знайдено). Після об'єднання сегментів у рендер-цілі (меню
 * 131 → 6 проходів) і фіксів P0.1/P0.2 (аудит 2026-11-29) у меню частин немає зовсім (0 на вікно), 59.9 кадр/с,
 * автор блимання не бачить; бій (alley_hobo.rec, f 1500–2580): 56.0 → 58.5 кадр/с, хвіст GS 6.0 → 3.2 мс,
 * EE +0.4 мс. Якщо блимання повернеться — шукати кадри з частинами в меню (kicks у рядку [ps2] gs).
 * --kick-kb 0 — вимкнути. */
static unsigned s_part_kb = 128;
static unsigned long s_part_up0, s_part_kicks, s_part_cyc;   /* s_part_cyc — такти EE у відправленнях частин */
static int s_ahead_mode HM_BSS_TAIL = 1;   /* конвеєр кадрів (біля pace): 0 — вимкнено, 1 — у важких сценах, 2 — завжди */
void plat_gs_ahead(int mode) { s_ahead_mode = mode; }
/* --kick-kb N; з тисячами — ще й конвеєр кадрів: 1128 — вимкнено, 2128 — у важких сценах, 3128 — завжди (окремий ключ зсунув би main) */
void plat_gs_part_kick(unsigned kb) {
    if (kb >= 1000u) { s_ahead_mode = (int)(kb / 1000u) - 1; kb %= 1000u; }
    s_part_kb = kb;
}
unsigned long plat_gs_part_kicks(int reset, unsigned long *cyc) {
    unsigned long n = s_part_kicks;
    if (cyc) *cyc = s_part_cyc;
    if (reset) s_part_kicks = s_part_cyc = 0;
    return n;
}
static void queue_kick(void);
/* gm_poll_hook (перед кожною подією GML): відкладений кінець кадру — щойно GS вільний. Без цього, якщо логіка
 * наступного кадру малює лише на початку (меню: рендер-цілі в Step, поки GS ще зайнятий), відкладена частина
 * чекала до pace, а GS простоював (меню: 50–56 кадр/с проти 59.9 без частин). Виклик — поза кодом платформи,
 * тож у пулі немає недописаних пакетів. */
void plat_gs_poll(void) {
    if (!s_owed) return;
#ifdef _EE
    if (!(*GS_CSR & 2)) return;
#endif
    queue_kick();
}
static void part_kick_maybe(void) {
    GSQUEUE *q;
    unsigned long used;
    if (s_owed) {   /* відкладений кінець кадру (і все, що дописано після нього) — щойно GS вільний */
#ifdef _EE
        if (!(*GS_CSR & 2)) return;
#endif
        queue_kick();
        return;
    }
    if (!s_part_kb || !s_frame_open || s_gsprof) return;
    q = s_gs->CurQueue;
    used = (unsigned long)((u8 *)q->pool_cur - (u8 *)q->pool[q->dbuf]);
    if (used + (s_up_total - s_part_up0) < (unsigned long)s_part_kb * 1024ul) return;
#ifdef _EE
    /* лише коли GS закінчив попередню частину (FINISH, який gsKit дописує в кінець кожного виконання черги):
     * інакше gsKit_queue_exec блокує EE до її кінця — CRT, бій: 2 частини на кадр, 6.3 мс очікування на кадр,
     * 30 кадрів/с. Зайнятий GS — накопичувати далі, перевірка на наступному виклику малювання. */
    if (!(*GS_CSR & 2)) return;
#endif
    if (used > s_st.queue_peak) s_st.queue_peak = used;
    {
        unsigned c0 = plat_cycles();
        gs_queue_exec_safe();   /* чекає FINISH попередньої частини */
        s_part_cyc += plat_cycles() - c0;
    }
    ss_queue_kicked();
    s_part_up0 = s_up_total;
    s_part_kicks++;
}
/* Усе відправлене й дописане в пул — у GS, і GS домалював (читання VRAM посеред кадру, rt_download). Як частина
 * кадру (part_kick_maybe): gsKit_queue_exec чекає FINISH попередньої, дописує свій; тут чекаємо його. Поза відкритим
 * кадром у пулі лише малювання в рендер-цілі (на екран — через screen_guard), тож порядок і вміст кадру ті самі. */
static void gs_sync_idle(void) {
    pend_flush();
    if (s_owed) queue_kick();
    else {
        gs_queue_exec_safe();
        ss_queue_kicked();
        s_part_up0 = s_up_total;
    }
    plat_gs_wait_finish(0);
}
/* Раннє відсікання квада (R1.9.1, метро: ≈ 560 з ≈ 850 викликів на кадр повністю поза видом — стіни objSolid і їхні
 * тіні; профіль на консолі: plat_draw_tex_tris 11 %, quad 4.3 %). Ті самі вхідні дії, що в plat_draw_tex_tris
 * (screen_guard, part_kick_maybe, категорія GS), і та сама перевірка outside_scissor на тих самих кутах тими самими
 * операціями float (to_pv_xy) — рішення ідентичне; для поверхні-джерела й програмної цілі — 0 (там відсікання
 * немає / D-72). Не будуються 6 вершин GMVert і не перетворюються кольори.
 * R1.9.1 (бій туторіалу, профіль на консолі: plat_draw_tex_tris 8.4 %, quad 1.5 %): видимий квад малюється звідси ж —
 * з уже перетворених кутів. Трикутники q0 q1 q2, q0 q2 q3 (як t[6] у draw.c quad) — ті самі PV (ті самі вирази на тих
 * самих GMVert; вершини 3, 4 — копії 0, 2), відсікання outside_scissor(4 кути) = outside_scissor(6 вершин) (min / max
 * тих самих значень), далі той самий draw_pv. Не перетворюються вдруге 6 вершин і немає копій t[6]. */
/* Для вида без повороту (s_m[1] = s_m[3] = 0) образ квада — осьовий прямокутник, і outside_scissor відкидає його, якщо
 * він не перетинає ножиці ± 1 піксель. Прямокутник світу — прообраз ножиць ± (1 + CULL_MARGIN) пікселів; квад повністю
 * поза ним (у світі) відображається повністю поза ножицями ± 1 з запасом CULL_MARGIN, що з великим відривом покриває
 * похибки float перетворення (to_pv_xy). Побічні дії першого виклику plat_draw_quad (screen_guard, part_kick_maybe,
 * категорія GS) виконуються тут — далі вони ідемпотентні. */
#define CULL_MARGIN 4.0f
int plat_cull_rect(gm_real *x0, gm_real *y0, gm_real *x1, gm_real *y1) {
    float det = s_m[0] * s_m[4] - s_m[1] * s_m[3];
    float sx0, sy0, sx1, sy1;
    if (plat_gs_opt_off & 8u) return 0;
    if (s_target >= 0 && s_surf[s_target].kind == 2) return 0;
    if (fabsf(det) < 1e-8f) return 0;
    screen_guard();
    part_kick_maybe();
    gsc(GSC_TEX);
    sx0 = (float)s_sc[0] - 1.0f - CULL_MARGIN - s_m[2];
    sx1 = (float)s_sc[2] + 1.0f + CULL_MARGIN - s_m[2];
    sy0 = (float)s_sc[1] - 1.0f - CULL_MARGIN - s_m[5];
    sy1 = (float)s_sc[3] + 1.0f + CULL_MARGIN - s_m[5];
    if (s_m[1] == 0.0f && s_m[3] == 0.0f) {
        float a = sx0 / s_m[0], b = sx1 / s_m[0], c = sy0 / s_m[4], d = sy1 / s_m[4];
        *x0 = (gm_real)fminf(a, b); *x1 = (gm_real)fmaxf(a, b);
        *y0 = (gm_real)fminf(c, d); *y1 = (gm_real)fmaxf(c, d);
    } else {
        float id = 1.0f / det;
        float i00 =  s_m[4] * id, i01 = -s_m[1] * id;
        float i10 = -s_m[3] * id, i11 =  s_m[0] * id;
        float wx0 = i00 * sx0 + i01 * sy0, wy0 = i10 * sx0 + i11 * sy0;
        float wx1 = i00 * sx1 + i01 * sy0, wy1 = i10 * sx1 + i11 * sy0;
        float wx2 = i00 * sx1 + i01 * sy1, wy2 = i10 * sx1 + i11 * sy1;
        float wx3 = i00 * sx0 + i01 * sy1, wy3 = i10 * sx0 + i11 * sy1;
        *x0 = (gm_real)fminf(fminf(wx0, wx1), fminf(wx2, wx3));
        *x1 = (gm_real)fmaxf(fmaxf(wx0, wx1), fmaxf(wx2, wx3));
        *y0 = (gm_real)fminf(fminf(wy0, wy1), fminf(wy2, wy3));
        *y1 = (gm_real)fmaxf(fmaxf(wy0, wy1), fmaxf(wy2, wy3));
    }
    return 1;
}
/* R1.9.6 п.5: квад у відкладений пакет тієї самої текстури — умови й рішення ті самі, що в першій гілці draw_pv з
 * двома трикутниками (0,1,2), (0,2,3) через add_tri. Обидва видимі й у guard band — один многокутник із 4 вершин:
 * batch_emit_range розкладає його віялом на ті самі трикутники в тому самому порядку вершин (пакет GIF побітно
 * той самий), а межі, перевірки й копії вершин — один раз замість двох (≈ 720 квадів на кадр у бою з очками
 * objScore). Інакше — add_tri, як було. 0 — не той випадок (далі draw_pv). --opt-off 1048576 — колишній шлях. */
/* умови злиття, що не залежать від вершин (перевіряються до перетворення — для запису вершин одразу в пакет) */
static int quad_pend_ok(int kind, int index, int frame) {
    return s_pend.on && (s_target < 0 || s_pend.kind < 0 || target_is_rt()) && kind == s_pend.kind &&
           index == s_pend.index && frame == s_pend.frame && s_bnv + 2 * 6 + 16 < BATCH_V && s_bnp + 6 + 4 < BATCH_P;
}
/* квад, для якого quad_pend_ok: pv — або вже на місці s_bv[s_bnv..+3] (запис одразу в пакет), або окремий масив */
static void quad_commit(const PV *pv) {
    float x0, y0, x1, y1, mnx, mxx, mny, mxy, ax0, ax1, ay0, ay1, bx0, bx1, by0, by1;
    int a_out, b_out;
    x0 = (float)s_sc[0] - 1.0f; y0 = (float)s_sc[1] - 1.0f; x1 = (float)s_sc[2] + 1.0f; y1 = (float)s_sc[3] + 1.0f;
    /* спільне ребро 0–2; fminf / fmaxf точні, тож порядок не змінює меж */
    mnx = fminf(pv[0].x, pv[2].x); mxx = fmaxf(pv[0].x, pv[2].x);
    mny = fminf(pv[0].y, pv[2].y); mxy = fmaxf(pv[0].y, pv[2].y);
    ax0 = fminf(mnx, pv[1].x); ax1 = fmaxf(mxx, pv[1].x); ay0 = fminf(mny, pv[1].y); ay1 = fmaxf(mxy, pv[1].y);
    bx0 = fminf(mnx, pv[3].x); bx1 = fmaxf(mxx, pv[3].x); by0 = fminf(mny, pv[3].y); by1 = fmaxf(mxy, pv[3].y);
    a_out = ax1 < x0 || ax0 > x1 || ay1 < y0 || ay0 > y1;
    b_out = bx1 < x0 || bx0 > x1 || by1 < y0 || by0 > y1;
    if (a_out || b_out ||
        !(ax0 >= GUARD_LO && ax1 <= GUARD_HI && ay0 >= GUARD_LO && ay1 <= GUARD_HI) ||
        !(bx0 >= GUARD_LO && bx1 <= GUARD_HI && by0 >= GUARD_LO && by1 <= GUARD_HI)) {
        /* add_tri пише в s_bv[s_bnv..] — вершини на тому місці спершу забрати (рідкісна гілка) */
        PV t[4];
        t[0] = pv[0]; t[1] = pv[1]; t[2] = pv[2]; t[3] = pv[3];
        add_tri(&t[0], &t[1], &t[2], 0);
        add_tri(&t[0], &t[2], &t[3], 0);
        return;
    }
    if (pv != &s_bv[s_bnv]) { s_bv[s_bnv] = pv[0]; s_bv[s_bnv + 1] = pv[1]; s_bv[s_bnv + 2] = pv[2]; s_bv[s_bnv + 3] = pv[3]; }
    s_bnv += 4;
    s_bc[s_bnp++] = 4;
}
static int quad_merge(int kind, int index, int frame, const PV *pv) {
    if (!quad_pend_ok(kind, index, frame)) return 0;
    quad_commit(pv);
    return 1;
}
/* R1.9.2 (диско: три спрайти плитки — три різні текстури, 453 квади на кадр): квад з іншою текстурою, ніж відкладений
 * пакет, коли quad_merge не підійшов. Колишній шлях — 6 вершин (0-1-2, 0-2-3) → draw_pv → pend_add_texture → pend_quad, який
 * звіряє вершини 3, 4 з 0, 2 і складає назад 0, 1, 2, 5 для quad_commit. На екран (s_target < 0) перша гілка draw_pv (та
 * сама текстура) — це умова quad_pend_ok, яка вже хибна, тож draw_pv дійшов би до pend_add_texture з тими самими межами
 * пакета, тобто до pend_seg_add і quad_commit тих самих чотирьох вершин — тут це напряму. Інакше (немає пакета, ціль —
 * поверхня, сегмент не приєднався: pend_seg_add до відмови стану не змінює) — колишнім шляхом. --opt-off 1048576 — колишнє. */
static HM_TAIL void quad_newtex(int kind, int index, int frame, PV *pv) {
    if (!(plat_gs_opt_off & 1048576u) && s_pend.on && s_target < 0 && s_bnv + 2 * 6 + 16 < BATCH_V && s_bnp + 6 + 4 < BATCH_P &&
        pend_seg_add(kind, index, frame)) {
        quad_commit(pv);
        s_merged = 1;
        return;
    }
    pv[5] = pv[3]; pv[3] = pv[0]; pv[4] = pv[2];
    draw_pv(kind, index, frame, pv, 6);
}
int plat_draw_quad(int kind, int index, int frame, const GMVert *q) {
    PV pv[6], *w;
    unsigned t0, t1, t2, p0, p1, q0, q1;
    int k, direct;
    if (kind == GM_TEX_SURFACE || (s_target >= 0 && s_surf[s_target].kind == 2)) return 0;
    pcr_now(&p0, &p1);
    screen_guard();
    part_kick_maybe();
    gsc(gsc_of(kind, index));
    {
        FOCUS_BEGIN_VAR(fq);
        FOCUS_BEGIN_VAR(fx);
        t0 = t1 = plat_cycles();
        /* R1.9.6 п.5: квад, що зіллється з відкладеним пакетом, перетворюється одразу в s_bv[s_bnv..+3] (місце є:
         * quad_pend_ok) — без копії 4 × 32 байти з локального масиву. Невидимий квад лишає там сміття за межею
         * s_bnv (не входить у пакет). Ті самі вирази — ті самі вершини. --opt-off 16384 — через локальний масив. */
        direct = !(plat_gs_opt_off & (1048576u | 16384u)) && quad_pend_ok(kind, index, frame);
        w = direct ? &s_bv[s_bnv] : pv;
        for (k = 0; k < 4; k++) to_pv_xy(&q[k], &w[k]);
        if (outside_scissor(w, 4)) {
            FOCUS_END_VAR(fx, PLAT_FOCUS_XFORM);
            s_st.culled_calls++;
            s_st.xform_cyc += plat_cycles() - t1;
            FOCUS_END_VAR(fq, PLAT_FOCUS_TRIS);
            return 1;
        }
        for (k = 0; k < 4; k++) to_pv_rest(&q[k], &w[k]);
        FOCUS_END_VAR(fx, PLAT_FOCUS_XFORM);
        t2 = plat_cycles();
        s_st.xform_cyc += t2 - t1;
        s_merged = 0;
        {
            FOCUS_BEGIN_VAR(fd);
            if (direct) { quad_commit(w); s_merged = 1; }
            else if (!(plat_gs_opt_off & 1048576u) && quad_merge(kind, index, frame, pv)) s_merged = 1;
            else quad_newtex(kind, index, frame, pv);
            FOCUS_END_VAR(fd, PLAT_FOCUS_DRAWPV);
        }
        t1 = plat_cycles() - t2;
        /* розклад — як у plat_draw_tex_tris (поверхня-джерело й програмна ціль сюди не доходять) */
        if (kind < 0) { s_st.col_cyc += t1; s_st.col_n++; }
        else { s_st.tex_cyc += t1; s_st.tex_n++; if (s_merged) { s_st.merge_cyc += t1; s_st.merge_n++; } }
        s_st.plat_cyc += plat_cycles() - t0;
        pcr_now(&q0, &q1);
        s_st.plat_pc0 += q0 - p0; s_st.plat_pc1 += q1 - p1;
        FOCUS_END_VAR(fq, PLAT_FOCUS_TRIS);
    }
    return 1;
}
/* =================================================================== злитий шлях спрайта (R1.9.2)
 * Диско, бій автора (disco2): шлях спрайта — ≈ 19 % кадру, ≈ 8 мкс на видимий спрайт при сотні-двох корисних інструкцій:
 * чотири GMVert → чотири PV (float кольори) → сегмент пакета → слова GIF, ≈ 9.5 КБ коду при I-кеші 16 КБ. Тут спрайт
 * одразу стає записом із готових слів GIF (64 байти, scratchpad — те саме місце, що й пакет вершин: відкладено завжди
 * лише одне з двох), а fq_flush переписує їх у чергу одним блоком. Відкладені записи — ще один вид s_pend (FQ_KIND):
 * усе, що скидає пакет вершин, скидає і їх, тож порядок малювання той самий.
 * Значення регістрів GS — ті самі, що й у plat_draw_quad + batch_emit_range: ті самі вирази; порядок операндів EE —
 * як у зібраних quad_sc, plat_draw_quad і pv_words (fmul_: перший операнд — перший), порядок доданків — теж.
 * Відмінності потоку: PRIM — раз на блок, ALPHA_1 / TEX0 / CLAMP — на кожен відрізок однакової текстури. Лише екран,
 * однопрохідне змішування без туману, резидентна текстура з одного шматка; решта — 0, і draw.c малює звичайним шляхом. */
#ifdef _EE
static inline float fmul_(float a, float b) { float r; __asm__("mul.s %0,%1,%2" : "=f"(r) : "f"(a), "f"(b)); return r; }
static inline float fadd_(float a, float b) { float r; __asm__("add.s %0,%1,%2" : "=f"(r) : "f"(a), "f"(b)); return r; }
static inline float fsub_(float a, float b) { float r; __asm__("sub.s %0,%1,%2" : "=f"(r) : "f"(a), "f"(b)); return r; }
/* x + lx·c + ly·s і y − lx·s + ly·c: GCC у quad_sc складає спершу другий добуток */
#define FQ_SUM(x, a, b) fadd_(fadd_((b), (x)), (a))
#define FQ_DIF(y, a, b) fsub_(fadd_((b), (y)), (a))
#else
static inline float fmul_(float a, float b) { return a * b; }
static inline float fadd_(float a, float b) { return a + b; }
#define FQ_SUM(x, a, b) (((x) + (a)) + (b))
#define FQ_DIF(y, a, b) (((y) - (a)) + (b))
#endif
typedef struct { u64 tex0, clamp, alpha, rgba; unsigned xy[4], uv0, uv1; int run, pad; } FqRec;   /* 64 байти; run — перший у відрізку */
#define FQ_MAX (BATCH_V_SPR * 32 / 64)
#define FQ_BASE ((FqRec *)(void *)spr_bv())
static struct { float m[6], x0, y0, x1, y1; int ox, oy, n, qw; } s_fq __attribute__((aligned(64))) HM_BSS_TAIL;
/* Кеш прив'язок: спрайт і кадр → готові TEX0, CLAMP і UV. Дійсний, доки слот резидентний за тією самою адресою (формат
 * резидентної текстури сталий: CT24 → CT32 міняє лише перше розпакування, до завантаження). Слоти не звільняються. */
typedef struct { GsSlot *sl; unsigned key, addr, uv1; u64 tex0, clamp; } SfRec;   /* EE — 32 байти */
#define SF_N 128
static SfRec s_sf[SF_N] __attribute__((aligned(64))) HM_BSS_TAIL;
static HM_TAIL int sf_fill(SfRec *t, unsigned key, int index, int frame, int w, int h) {
    TexEntry *e = tex_entry(tex_find(GM_TEX_SPRITE, index, frame));
    GsTex *g;
    GsTexBind b;
    float k;
    if (!e || !(g = (GsTex *)e->plat) || g->npx != 1 || g->npy != 1 || !g->slot[0].valid || e->w != w || e->h != h) return 0;
    if (!bind_piece(e, 0, 0, &b)) return 0;
    k = fmul_(b.uscale, 16.0f);
    t->key = key; t->sl = (GsSlot *)b.slot; t->addr = b.slot->addr;
    t->tex0 = GS_SETREG_TEX0(b.slot->addr / 256, b.tbw, b.psm, b.tw, b.th, 1, 0, b.clut_addr / 256, GS_PSM_CT32, 0, 0, b.clut_addr ? 1 : 0);
    t->clamp = GS_SETREG_CLAMP(2, 2, 0, b.w - 1, 0, b.h - 1);
    t->uv1 = (unsigned)(int)fmul_((float)w, k) | ((unsigned)(int)fmul_((float)h, k) << 16);
    return 1;
}
static HM_TAIL int fq_begin(void) {
    int mode;
    if (s_target >= 0 || s_fog || !s_frame_open || !s_spr_on || !bm_single(s_blend_src, s_blend_dst) || s_gsprof || s_pxc_on ||
        plat_gs_focus || plat_gs_opt_off) return 0;
    part_kick_maybe();
    pend_flush();
    s_pin_id++;
    memcpy(s_fq.m, s_m, sizeof s_m);
    s_fq.x0 = (float)s_sc[0] - 1.0f; s_fq.y0 = (float)s_sc[1] - 1.0f;   /* межі outside_scissor */
    s_fq.x1 = (float)s_sc[2] + 1.0f; s_fq.y1 = (float)s_sc[3] + 1.0f;
    s_fq.ox = s_gs->OffsetX; s_fq.oy = s_gs->OffsetY;
    s_fq.n = 0; s_fq.qw = 0;
    gs_blend_passes(s_blend_src, s_blend_dst, &s_fq_alpha, &mode);
    s_pend.on = 1; s_pend.kind = FQ_KIND; s_pend.index = INT_MIN; s_pend.mp = 0;
    return 1;
}
static int __attribute__((noinline, noclone)) sprite_fast(int index, int frame, const GMSpriteQuad *q) {
    float ax, bx, ay, by, lc, rc, ls, rs, x0, x1, x2, x3, y0, y1, y2, y3, mnx, mxx, mny, mxy, al;
    unsigned key = ((unsigned)(index + 1) << 12) | (unsigned)frame, c = q->color, a;
    SfRec *t = &s_sf[(unsigned)(index + frame * 37) % SF_N];
    FqRec *o;
    int n;
    if ((unsigned)frame > 4095u || (!(s_pend.on && s_pend.kind == FQ_KIND) && !fq_begin())) return 0;
    lc = fmul_((float)q->l, (float)q->c); rc = fmul_((float)q->r, (float)q->c);
    ls = fmul_((float)q->l, (float)q->s); rs = fmul_((float)q->r, (float)q->s);
    ax = fmul_((float)q->t, (float)q->s); bx = fmul_((float)q->b, (float)q->s);
    ay = fmul_((float)q->t, (float)q->c); by = fmul_((float)q->b, (float)q->c);
    x0 = FQ_SUM((float)q->x, lc, ax); y0 = FQ_DIF((float)q->y, ls, ay);
    x1 = FQ_SUM((float)q->x, rc, ax); y1 = FQ_DIF((float)q->y, rs, ay);
    x2 = FQ_SUM((float)q->x, rc, bx); y2 = FQ_DIF((float)q->y, rs, by);
    x3 = FQ_SUM((float)q->x, lc, bx); y3 = FQ_DIF((float)q->y, ls, by);
    {   /* to_pv_xy; у вершини 3 зібраний код має зворотний порядок множників */
        const float m0 = s_fq.m[0], m1 = s_fq.m[1], m2 = s_fq.m[2], m3 = s_fq.m[3], m4 = s_fq.m[4], m5 = s_fq.m[5];
        float tx;
#define FQ_XF(x, y) (tx = fadd_(fadd_(fmul_(m0, x), fmul_(m1, y)), m2), y = fadd_(fadd_(fmul_(m3, x), fmul_(m4, y)), m5), x = tx)
        FQ_XF(x0, y0); FQ_XF(x1, y1); FQ_XF(x2, y2);
#undef FQ_XF
        tx = fadd_(fadd_(fmul_(x3, m0), fmul_(y3, m1)), m2); y3 = fadd_(fadd_(fmul_(x3, m3), fmul_(y3, m4)), m5); x3 = tx;
    }
    mnx = fminf(fminf(x0, x1), fminf(x2, x3)); mxx = fmaxf(fmaxf(x0, x1), fmaxf(x2, x3));
    mny = fminf(fminf(y0, y1), fminf(y2, y3)); mxy = fmaxf(fmaxf(y0, y1), fmaxf(y2, y3));
    if (mxx < s_fq.x0 || mnx > s_fq.x1 || mxy < s_fq.y0 || mny > s_fq.y1) { s_st.culled_calls++; return 1; }
    if (!(mnx >= GUARD_LO && mxx <= GUARD_HI && mny >= GUARD_LO && mxy <= GUARD_HI)) return 0;
    if ((t->key != key || !t->sl->valid || t->sl->addr != t->addr) && !sf_fill(t, key, index, frame, q->w, q->h)) return 0;
    t->sl->pin = s_pin_id;
    t->sl->used_pf = s_pf;
    n = s_fq.n;
    if (n == FQ_MAX) {   /* повний: відправити й почати новий (стан той самий, тож fq_begin не відмовить) */
        pend_flush();
        if (!fq_begin()) return 0;
        t->sl->pin = s_pin_id;
        n = 0;
    }
    o = FQ_BASE + n;
    o->tex0 = t->tex0; o->clamp = t->clamp; o->alpha = s_fq_alpha;
    o->uv0 = 0; o->uv1 = t->uv1;
#define FQ_XY(x, y) ((unsigned)((int)fmul_(x, 16.0f) + s_fq.ox) | ((unsigned)((int)fmul_(y, 16.0f) + s_fq.oy) << 16))
    o->xy[0] = FQ_XY(x0, y0); o->xy[1] = FQ_XY(x1, y1); o->xy[2] = FQ_XY(x2, y2); o->xy[3] = FQ_XY(x3, y3);
#undef FQ_XY
    /* колір: col_mod(v / 255) = (int)(v / 255 · 128 + 0.5) = (257·v + 256) >> 9 для всіх v 0..255 (test_sprite_fast.py) */
#define FQ_C(v) (((v) * 257u + 256u) >> 9)
    al = (float)q->alpha;
    al = al < 0 ? 0.0f : al > 1 ? 1.0f : al;
    a = a_gs(al);
    o->rgba = (u64)(FQ_C(c & 255u) | (FQ_C((c >> 8) & 255u) << 8) | (FQ_C((c >> 16) & 255u) << 16) | (a << 24));
#undef FQ_C
    o->run = !n || o[-1].tex0 != o->tex0 || o[-1].alpha != o->alpha;
    s_fq.qw += o->run ? 14 : 9;   /* відрізок: тег, ALPHA, TEX0, CLAMP, тег REGLIST; квад — 18 слів */
    s_fq.n = n + 1;
    if ((n & 15) == 15) part_kick_maybe();   /* у пулі — лише дописані блоки */
    return 1;
}
static HM_TAIL void fq_flush(void) {
    const FqRec *o = FQ_BASE, *e = o + s_fq.n, *f;
    unsigned t0 = plat_cycles(), dt;
    int qw = s_fq.qw + 3, n = s_fq.n, runs = 0;   /* + TEST, TEX1 і PRIM у першому відрізку */
    u64 *p, tex1;
    s_fq.n = 0;
    if (!n) return;
    if (!queue_room((unsigned)qw * 16u)) { s_queue_drops++; return; }
    tex1 = GS_SETREG_TEX1(0, 0, s_interp ? 1 : 0, s_interp ? 1 : 0, 0, 0, 0);
    p = (u64 *)gsKit_heap_alloc(s_gs, qw - 1, (qw - 1) * 16, GIF_AD);   /* перший тег gsKit рахує сам (reglist_begin) */
    while (o < e) {
        for (f = o + 1; f < e && !f->run; f++) {}
        *p++ = (u64)(runs ? 3 : 6) | ((u64)1 << 60);   /* PACKED A+D, EOP = 0 */
        *p++ = GIF_AD;
        AD(p, GS_ALPHA_1, o->alpha);
        AD(p, GS_TEX0_1, o->tex0);
        AD(p, GS_CLAMP_1, o->clamp);
        if (!runs) {
            /* TEST — тут, а не set_test: ще один її виклик змінював вбудовування ad_begin (docs/PERFORMANCE.md, розділ 3) */
            s_cur_test = GS_SETREG_TEST(0, 0, 0, 0, 0, 0, 1, 1);
            AD(p, GS_TEST_1, s_cur_test);
            AD(p, GS_TEX1_1, tex1);
            AD(p, GS_PRIM, GS_SETREG_PRIM(3, 1, 1, 0, 1, 0, 1, 0, 0));
        }
        *p++ = (u64)((unsigned)(f - o) * 6u) | ((u64)1 << 15) | ((u64)1 << 58) | ((u64)3 << 60);   /* REGLIST, EOP = 1 */
        *p++ = (u64)GS_RGBAQ | ((u64)GS_UV << 4) | ((u64)GS_XYZ2 << 8);
        for (; o < f; o++) {   /* віяло 0-1-2, 0-2-3 */
            u64 c = o->rgba, uva = o->uv0, uvc = o->uv1, uvb = (uvc & 0xFFFFu) | (uva & 0xFFFF0000u), uvd = (uva & 0xFFFFu) | (uvc & 0xFFFF0000u);
            u64 za = o->xy[0], zc = o->xy[2];
            p[0] = c; p[1] = uva; p[2] = za;
            p[3] = c; p[4] = uvb; p[5] = o->xy[1];
            p[6] = c; p[7] = uvc; p[8] = zc;
            p[9] = c; p[10] = uva; p[11] = za;
            p[12] = c; p[13] = uvc; p[14] = zc;
            p[15] = c; p[16] = uvd; p[17] = o->xy[3];
            p += 18;
        }
        runs++;
    }
    s_cur_tex0 = e[-1].tex0; s_cur_clamp = e[-1].clamp; s_cur_tex1 = tex1; s_cur_alpha = e[-1].alpha;
    s_st.tris += (unsigned long)n * 2ul;
    s_st.tex_n += (unsigned)n; s_st.merge_n += (unsigned)n; s_st.merge_seg += (unsigned long)runs;
    dt = plat_cycles() - t0;
    s_st.tex_cyc += dt; s_st.merge_cyc += dt; s_st.plat_cyc += dt;
}
void plat_draw_tex_tris(int kind, int index, int frame, const GMVert *v, int n) {
    screen_guard();
    part_kick_maybe();
    gsc(gsc_of(kind, index));
    PV pv[MAXV];
    int k, off;
    unsigned t0 = plat_cycles(), t1, t2, p0, p1, q0, q1;
    pcr_now(&p0, &p1);
    {
        FOCUS_BEGIN_VAR(ft);
        for (off = 0; off < n; off += MAXV) {
            int m = n - off > MAXV ? MAXV : n - off;
            t1 = plat_cycles();
            {
                FOCUS_BEGIN_VAR(fx);
                for (k = 0; k < m; k++) to_pv_xy(&v[off + k], &pv[k]);
                s_merged = 0;
                /* увесь виклик невидимий: не прив'язувати й не завантажувати текстуру. Крім поверхні-джерела — її
                 * прив'язка оновлює room_used (D-72: не використану в кімнаті рендер-ціль можуть втратити) */
                if (kind != GM_TEX_SURFACE && !(s_target >= 0 && s_surf[s_target].kind == 2) && outside_scissor(pv, m - m % 3)) {
                    FOCUS_END_VAR(fx, PLAT_FOCUS_XFORM);
                    s_st.culled_calls++;
                    s_st.xform_cyc += plat_cycles() - t1;
                    continue;
                }
                for (k = 0; k < m; k++) to_pv_rest(&v[off + k], &pv[k]);
                FOCUS_END_VAR(fx, PLAT_FOCUS_XFORM);
            }
            t2 = plat_cycles();
            s_st.xform_cyc += t2 - t1;
            {
                FOCUS_BEGIN_VAR(fd);
                draw_pv(kind, index, frame, pv, m - m % 3);
                FOCUS_END_VAR(fd, PLAT_FOCUS_DRAWPV);
            }
            t1 = plat_cycles() - t2;
            /* розклад за гілками (ціль-програмна поверхня рахується в soft_cyc) */
            if (s_target >= 0 && s_surf[s_target].kind == 2) { /* soft_cyc */ }
            else if (kind < 0) { s_st.col_cyc += t1; s_st.col_n++; }
            else if (kind == GM_TEX_SURFACE && plat_surface_exists(index) && s_surf[index].kind == 2) { s_st.ssrc_cyc += t1; s_st.ssrc_n++; }
            else if (kind == GM_TEX_SURFACE) { s_st.rtsrc_cyc += t1; s_st.rtsrc_n++; }
            else { s_st.tex_cyc += t1; s_st.tex_n++; if (s_merged) { s_st.merge_cyc += t1; s_st.merge_n++; } }
        }
        s_st.plat_cyc += plat_cycles() - t0;
        pcr_now(&q0, &q1);
        s_st.plat_pc0 += q0 - p0; s_st.plat_pc1 += q1 - p1;
        FOCUS_END_VAR(ft, PLAT_FOCUS_TRIS);
    }
}
void plat_draw_color_tris(const GMVert *v, int n) { plat_draw_tex_tris(-1, 0, 0, v, n); }

/* Віяло без текстури (кола ellipse, R1.9.1: Step освітлення туторіалу — 35 кіл щокадру, 4.7 мс; розклад на консолі:
 * перетворення 0.72 мс, draw_pv 0.82, відправка 1.67). Коло — один многокутник пакета з n вершин (центр + обвід), а не 3·(n−2):
 * пакет і так відправляє многокутник віялом (0, q, q + 1) — ті самі трикутники в тому самому порядку, що й список
 * ellipse (центр, p_i, p_{i+1}); вершини — ті самі вирази на тих самих GMVert. Відмінність одна: трикутник, що весь поза
 * ножицями, більше не відкидається поштучно (add_tri), але GS за ножицями пікселів не пише, тож кадр той самий (сірість
 * пакета batch_grey не змінюється: у кожному видимому трикутнику є і центр, і обвід). Відсікання guard band і програмна
 * ціль — колишнім шляхом (розгортання в трикутники). */
static void draw_fan_pv(PV *pv, int n) {
    if (s_pend.on) {
        if ((s_target < 0 || s_pend.kind < 0 || target_is_rt()) && s_pend.kind == -1 && s_pend.index == 0 && s_pend.frame == 0 &&
            s_bnv + n + 16 < BATCH_V && s_bnp + 4 < BATCH_P) {
            batch_add(pv, n);
            s_merged = 1;
            return;
        }
        pend_flush();
    }
    {
        u64 al[1];
        int mode;
        batch_reset();
        batch_add(pv, n);
        if (gs_blend_passes(s_blend_src, s_blend_dst, al, &mode) == 1 || mode != 2) {   /* як draw_pv, kind < 0 */
            s_pend.on = 1; s_pend.kind = -1; s_pend.index = 0; s_pend.frame = 0; s_pend.grey = 1; s_pend.mp = 0; s_pend.pb_ok = 0;
            s_pend.ab = 1;
            return;
        }
        s_pbind = 0; s_pbind_ok = 1; s_src_abin = 1;
        gs_draw_batch(0, 0, 1);
    }
}
#define FAN_MAXV 64
void plat_draw_color_fan(const GMVert *v, int n) {
    PV pv[FAN_MAXV];
    unsigned t0, t1, t2;
    int k;
    if (n < 3) return;
    if (n > FAN_MAXV || (s_target >= 0 && s_surf[s_target].kind == 2) || (plat_gs_opt_off & 4u)) {
        GMVert t[3 * 32];   /* колишній шлях: ті самі трикутники списком */
        int i, m = 0;
        for (i = 1; i + 1 < n; i++) {
            t[m++] = v[0]; t[m++] = v[i]; t[m++] = v[i + 1];
            if (m == 3 * 32) { plat_draw_color_tris(t, m); m = 0; }
        }
        if (m) plat_draw_color_tris(t, m);
        return;
    }
    screen_guard();
    part_kick_maybe();
    gsc(GSC_COLOR);
    t0 = t1 = plat_cycles();
    for (k = 0; k < n; k++) to_pv_xy(&v[k], &pv[k]);
    if (outside_scissor(pv, n)) {   /* = outside_scissor усіх 3·(n−2) вершин списку (ті самі значення) */
        s_st.culled_calls++;
        s_st.xform_cyc += plat_cycles() - t1;
        return;
    }
    if (!guard_inside(pv, n)) {   /* потрібне відсікання guard band — поштучно, як раніше */
        GMVert t[3 * 32];
        int i, m = 0;
        s_st.xform_cyc += plat_cycles() - t1;
        for (i = 1; i + 1 < n; i++) {
            t[m++] = v[0]; t[m++] = v[i]; t[m++] = v[i + 1];
            if (m == 3 * 32) { plat_draw_color_tris(t, m); m = 0; }
        }
        if (m) plat_draw_color_tris(t, m);
        return;
    }
    for (k = 0; k < n; k++) to_pv_rest(&v[k], &pv[k]);
    t2 = plat_cycles();
    s_st.xform_cyc += t2 - t1;
    s_merged = 0;
    draw_fan_pv(pv, n);
    s_st.col_cyc += plat_cycles() - t2; s_st.col_n++;
    s_st.plat_cyc += plat_cycles() - t0;
}

void plat_draw_lines(const GMVert *v, int n) {
    screen_guard();
    gsc(GSC_COLOR);
    pend_flush();
    PV pv[2];
    int k;
    for (k = 0; k + 1 < n; k += 2) {
        to_pv(&v[k], &pv[0]); to_pv(&v[k + 1], &pv[1]);
        if (s_target >= 0 && s_surf[s_target].kind == 2) {
            SSVert sv[2];
            SSBlend b;
            soft_blend(&b);
            pv_to_ss(&pv[0], &sv[0]); pv_to_ss(&pv[1], &sv[1]);
            ss_draw_lines(s_surf[s_target].soft, sv, 2, &b, s_sc);
        } else {
            u64 al[1], *p;
            int mode, j;
            gs_blend_passes(s_blend_src, s_blend_dst, al, &mode);
            set_alpha(mode ? ALPHA_REG(AB_CS, AB_CD, C_AS, AB_CD, 0) : al[0]);
            set_test(target_is_rt() && (mode || zero_alpha_identity(s_blend_src, s_blend_dst)));
            if (target_is_rt()) {   /* лінії в P не дублюються */
                s_surf[s_target].p_valid = 0; s_surf[s_target].alpha_dirty = 1;
                s_surf[s_target].dtrack = 0; s_surf[s_target].cb_ok = 0;
            }
            p = ad_begin(1 + 2 * (2 + (s_fog ? 1 : 0)));
            AD(p, GS_PRIM, GS_SETREG_PRIM(1, 1, 0, s_fog ? 1 : 0, 1, 0, 1, 0, 0));
            for (j = 0; j < 2; j++) {
                float x = pv[j].x < GUARD_LO ? GUARD_LO : pv[j].x > GUARD_HI ? GUARD_HI : pv[j].x;
                float y = pv[j].y < GUARD_LO ? GUARD_LO : pv[j].y > GUARD_HI ? GUARD_HI : pv[j].y;
                AD(p, GS_RGBAQ, GS_SETREG_RGBAQ(col8(pv[j].r), col8(pv[j].g), col8(pv[j].b), a_gs(pv[j].a), 0));
                if (s_fog) AD(p, GS_FOG, 0);
                AD(p, GS_XYZ2, GS_SETREG_XYZ2((unsigned)((int)(x * 16.0f) + s_gs->OffsetX), (unsigned)((int)(y * 16.0f) + s_gs->OffsetY), 0));
            }
        }
    }
}

void plat_clear(unsigned c, gm_real a) {
    screen_guard();
    gsc(GSC_COLOR);
    pend_flush();
    if (s_target >= 0 && s_surf[s_target].kind == 2) {
        /* draw_clear у GM очищає всю поверхню (scissor = вся поверхня) */
        ss_clear(s_surf[s_target].soft, c, (float)a);
        return;
    }
    set_test(0);   /* очищення пише й альфу (draw_clear_alpha) */
    {
        u64 *p = ad_begin(5);
        float aa = (float)a;
        AD(p, GS_PRIM, GS_SETREG_PRIM(6, 0, 0, 0, 0, 0, 0, 0, 0));   /* спрайт без змішування */
        AD(p, GS_RGBAQ, GS_SETREG_RGBAQ(c & 255u, (c >> 8) & 255u, (c >> 16) & 255u, a_gs(aa), 0));
        AD(p, GS_XYZ2, GS_SETREG_XYZ2((unsigned)(s_sc[0] * 16 + s_gs->OffsetX), (unsigned)(s_sc[1] * 16 + s_gs->OffsetY), 0));
        AD(p, GS_XYZ2, GS_SETREG_XYZ2((unsigned)(s_sc[2] * 16 + s_gs->OffsetX), (unsigned)(s_sc[3] * 16 + s_gs->OffsetY), 0));
        AD(p, GS_TEXFLUSH, 0);
        if (target_is_rt()) {
            Surf *S = &s_surf[s_target];
            S->alpha_dirty = 0;   /* альфа поверхні записана точно */
            {   /* dtrack (p_batch_prep): уся поверхня з альфою 0 / 1 — P справжня, альфа RT точна й бінарна, d порожня.
                 * Інша альфа на частині поверхні — спершу d охоплює прямокутник (P там і так буде записано нижче). */
                unsigned ag = a_gs(aa);
                int full = s_sc[0] <= 0 && s_sc[1] <= 0 && s_sc[2] >= S->w && s_sc[3] >= S->h;
                if (full) { S->cb_ok = ag == 0u && !plat_gs_abin_off; S->cb[0] = S->cb[1] = S->cb[2] = S->cb[3] = 0; }
                else if (S->cb_ok && ag != 0u) rect_union(S->cb, s_sc);
                if (full && (ag == 0u || ag == 128u) && S->paddr && S->w <= 512 && S->h <= 512 && !plat_gs_abin_off) {
                    S->dtrack = 1; S->pstale = 0; S->d[0] = S->d[1] = S->d[2] = S->d[3] = 0;
                } else if (full) S->dtrack = 0;
                else if (S->dtrack && ag != 0u && ag != 128u) d_grow(S, s_sc);
            }
            if (S->paddr) {       /* P = сірий рівня альфи (0..255) */
                unsigned a8 = col8(aa);
                p = ad_begin(7);
                AD(p, GS_FRAME_1, GS_SETREG_FRAME(S->paddr / 8192, S->fbw, GS_PSM_CT32, 0));
                AD(p, GS_PRIM, GS_SETREG_PRIM(6, 0, 0, 0, 0, 0, 0, 0, 0));
                AD(p, GS_RGBAQ, GS_SETREG_RGBAQ(a8, a8, a8, a_gs(aa), 0));
                AD(p, GS_XYZ2, GS_SETREG_XYZ2((unsigned)(s_sc[0] * 16 + s_gs->OffsetX), (unsigned)(s_sc[1] * 16 + s_gs->OffsetY), 0));
                AD(p, GS_XYZ2, GS_SETREG_XYZ2((unsigned)(s_sc[2] * 16 + s_gs->OffsetX), (unsigned)(s_sc[3] * 16 + s_gs->OffsetY), 0));
                AD(p, GS_FRAME_1, s_frame_reg);
                AD(p, GS_TEXFLUSH, 0);
                S->p_valid = 1;
            }
        }
    }
}

void plat_set_blend(int s, int d) { if ((s != s_blend_src || d != s_blend_dst) && !pend_blend_keep(s, d)) pend_flush(); s_blend_src = s; s_blend_dst = d; }
void plat_set_fog(int e, unsigned c) {
    pend_flush();
    s_fog = e;
    s_fog_col = c;
    if (e) { u64 *p = ad_begin(1); AD(p, GS_FOGCOL, (u64)(c & 0xFFFFFFu)); }
}
void plat_set_interpolation(int on) { if (on != s_interp) pend_flush(); s_interp = on; }

/* =================================================================== кадр */
static unsigned s_frame_t0, s_frame_pc0, s_frame_pc1;
/* Початок кадру GS без очищення: plat_frame_begin і продовження після показу з screen_refresh (R1.8.7). */
/* R1.9.2 (меню): робота рендер-цілей зі Step, відправлена в pace до vsync (early_kick), — її DMA ще триває. Чекати кінця
 * не треба (інакше GS і EE знову працювали б по черзі): попередні пакети завершено ще до неї (pace чекав FINISH), а пам'ять
 * самого пакета закріплена, як і для невідправленої черги Step: s_pin_pf = s_pf - 1, тайли — ss_frame_busy.
 * Новий код — HM_TAIL (кінець .text), змінні — HM_BSS_TAIL: у frame_state_reset / pace лише замінено наявні виклики, тож
 * розклад решти коду й даних той самий (зсув констант float у .rodata на 32 байти коштував бою ≈ +120 мкс на кадр). */
static int s_early HM_BSS_TAIL;
static unsigned s_early_batch HM_BSS_TAIL;   /* номер цього пакета в soft_surf.c */
static unsigned long s_early_n HM_BSS_TAIL;
static unsigned long s_ahead_n HM_BSS_TAIL, s_ahead_late HM_BSS_TAIL;   /* конвеєр кадрів: призначених показів; vblank, коли GS ще малював */
static volatile unsigned long s_vbl_n HM_BSS_TAIL, s_flip_vbl HM_BSS_TAIL;   /* vblank від старту; номер того, на якому був останній показ */
static HM_TAIL void reset_dma_wait(void) { if (!s_early) dmaKit_wait_fast(); }
/* Запас RAM, нижче якого стискаються тайли, не вживані 2 с: знімку поверхні, розпакованій текстурі й чекпойнту треба до ≈ 1.4 МБ */
#define PACK_GAP_KB 1536u
static HM_TAIL void reset_ss_frame(long pf) {
    if (!s_early) ss_frame(pf);
    else {
        s_early = 0;
        s_pin_pf = pf - 1;
        ss_frame_busy(pf, s_early_batch);
    }
    {
        int n = ra_tight() ? 4 : 1;   /* тайл — 64 КБ копії */
        while (n-- && ss_compact()) ;
        if ((pf & 3) == 0 && ra_tight()) {   /* вільно менше PACK_GAP_KB — щочетвертий кадр один холодний тайл стискається */
            unsigned t, gap, lo;
            ra_stats(&t, &gap, &lo);
            if (gap < PACK_GAP_KB) ss_pack_cold(120);
        }
    }
}
static void frame_state_reset(void) {
    u64 *p;
    int step_pending = queue_has_data();
    reset_dma_wait();            /* DMA попереднього кадру завершено: його пам'ять можна звільняти */
    s_pf++;
    /* якщо Step уже записав DMA_REF у невідправлену чергу (з s_pf - 1), тримаємо їх закріпленими до її виконання */
    s_pin_pf = step_pending ? s_pf - 1 : s_pf;
    shuf_release_idle();
    reset_ss_frame(s_pf);
    tex_set_pin_from(s_pin_pf);
    s_cur_tex0 = s_cur_clamp = s_cur_alpha = s_cur_tex1 = ~0ull;
    s_cur_test = GS_SETREG_TEST(0, 0, 0, 0, 0, 0, 1, 1);   /* записується нижче */
    p = ad_begin(6);
    AD(p, GS_COLCLAMP, GS_SETREG_COLCLAMP(1));
    AD(p, GS_DTHE, 0);
    AD(p, GS_PABE, 0);
    AD(p, GS_FBA_1, 0);
    AD(p, GS_TEST_1, GS_SETREG_TEST(0, 0, 0, 0, 0, 0, 1, 1));
    AD(p, GS_ZBUF_1, GS_SETREG_ZBUF(0, GS_PSMZ_16S, 1));
    plat_surface_target(-1);
}
static void ensure_paced(void);
/* вибір пам'яті пакета (--opt-off розібрано до першого кадру); лише з порожнім пакетом */
static void batch_mem_select(void) {
    int spr = !(plat_gs_opt_off & 268435456u);
    if (spr == s_spr_on || s_bnv || s_pend.on) return;
    s_spr_on = spr;
    if (spr) batch_use_spr(); else batch_use_ram();
}
void plat_frame_begin(void) {
    batch_mem_select();
    ensure_paced();     /* R1.9.1 (б): показ попереднього кадру — лише тепер, коли цей кадр починає малювати */
    s_frame_t0 = plat_cycles();
    pcr_now(&s_frame_pc0, &s_frame_pc1);
    frame_state_reset();
    s_frame_open = 1;
    s_gsc = GSC_COLOR;
#ifndef _EE
    if (s_gsprof) { unsigned long pt, pf; pend_flush(); gs_queue_exec_safe(); gssim_wait(); gssim_px_counts(&pt, &pf); s_gsc_px = pt + pf; }
#endif
    plat_clear(0, 1);   /* увесь екран чорним (поза портом — смуги letterbox), як glClear у plat_gl.c */
}
/* Відправити чергу кадру в GS (кінець кадру або показ з screen_refresh).
 * R1.9.1 (а): без очікування кінця малювання gsKit_sync_flip (лише vsync + DISPFB2) показував на консолі
 * недомальований буфер (смуги, зсунуте лого); PCSX2 і hm_gssim домальовують кадр до показу. Подією CSR.FINISH
 * керує сама gsKit (встановлена версія, дизасемблер gsKit_queue_exec_real у ELF): перед кожним виконанням черги
 * вона чекає FINISH попереднього, скидає його (CSR = 2) і дописує в кінець черги регістр FINISH. Тож після
 * відправлення кадру main_ps2.c лише опитує CSR.FINISH (plat_gs_wait_finish) — без власного FINISH і без
 * скидання: скидання «з'їдало» подію, і наступне виконання черги в gsKit чекало вічно (перевірено в PCSX2). */
static unsigned s_kick_cyc;
static unsigned long s_endkick_cyc;   /* такти EE у gsKit_queue_exec відправлення кадру (очікування GS) */
unsigned long plat_gs_endkick_cycles(void) { return s_endkick_cyc; }
static unsigned long s_finish_timeouts;
static void queue_kick(void) {
    GSQUEUE *q = s_gs->CurQueue;
    unsigned long used;
    pend_flush();
    used = (unsigned long)((u8 *)q->pool_cur - (u8 *)q->pool[q->dbuf]);
    if (used > s_st.queue_peak) s_st.queue_peak = used;
    {
        unsigned c0 = plat_cycles();
        gs_queue_exec_safe();   /* чекає FINISH попереднього виконання (з частинами — останньої частини кадру) */
        s_kick_cyc = plat_cycles();
        s_endkick_cyc += s_kick_cyc - c0;
    }
    ss_queue_kicked();
    s_part_up0 = s_up_total;
    s_owed = 0;
}
static void overlay_draw(void);
/* ---- R1.9.1 (б): конвеєр EE / GS ----
 * Раніше кадр = EE (логіка + побудова черги) + GS (малювання) послідовно: черга відправлялась у кінці кадру, і
 * показ чекав GS. Тепер кадр N відправляється в plat_frame_end, а показ відкладається: поки GS малює N, EE виконує
 * логіку кадру N+1 (Step, рух, колізії). Показ N (кінець GS, vsync, перемикання — pace) — на початку малювання
 * N+1 (plat_frame_begin), або в кінці ітерації головного циклу, якщо N+1 не малює (plat_gs_iter_end): рівно один
 * vsync на ітерацію, як раніше (D-76). Порядок команд GS не змінюється (черга виконується послідовно, gsKit чекає
 * FINISH попереднього виконання), тож кадри ті самі. Малювання на екран поза кадром (рідкісні draw_clear у подіях)
 * спершу показує відкладений кадр (screen_guard): інакше воно потрапило б у буфер, який от-от з'явиться. Кадр зі
 * зміною кімнати не показується (D-74): plat_gs_frame_presented(0) — лише vsync, буфер той самий. */
static int s_pending;               /* кадр відправлено в GS, показ ще не виконано */
static int s_pending_present = 1;   /* показати його (0 — кадр зі зміною кімнати) */
static int s_kicked_iter;           /* кадр відправлено в цій ітерації головного циклу */
static int s_paced;                 /* у цій ітерації показ / vsync уже був */
static unsigned long s_busy_n;      /* показів, коли GS ще малював (EE чекав GS) */
static unsigned s_gs_acc, s_gs_max, s_gs_n, s_pace_wait;
static void (*s_present_hook)(unsigned fb_addr);
static void frame_send(void);
void plat_frame_end(void) {
    pend_flush();
    plat_surface_target(-1);
    if (s_gsprof) {   /* останній відрізок кадру — у свою категорію; рядок вимірів — окремо, не рахується */
        gsc_segment_end();
        s_gsc_frames++;
    }
    overlay_draw();
    if (s_pxc_on) { pxc_take(); s_pxc_kind = -9; printf("[pxc] end calls=%d\n", s_pxc_n); }
    /* Якщо GS ще малює частину цього кадру (part_kick_maybe), gsKit_queue_exec блокував би EE до її кінця (меню:
     * робота рендер-цілей зі Step — перша частина; endkick_us 1–3.2 мс на кадр, 41–52 кадр/с проти 59.9 без частин).
     * Тоді відправлення відкладається: на найближчому виклику малювання, коли GS вільний (part_kick_maybe), або
     * найпізніше в pace перед очікуванням кінця кадру. Порядок команд той самий — нове дописується в той самий пул. */
    frame_send();
    s_frame_open = 0;
    s_pending = 1;
    s_pending_present = 1;
    s_kicked_iter = 1;
    s_st.draw_cyc += plat_cycles() - s_frame_t0;
    {
        unsigned q0, q1;
        pcr_now(&q0, &q1);
        s_st.draw_pc0 += q0 - s_frame_pc0; s_st.draw_pc1 += q1 - s_frame_pc1;
    }
}
/* Налагодження (PS2 DEBUG --ff F): до кадру F — без показу й очікування vsync, кадр за кадром одразу після кінця GS
 * (відтворення запису до потрібного місця швидше). Логіка покадрова, тож стан той самий (перевірка — --hash-every). */
int plat_gs_ff;
/* R1.9.2 (меню): малювання в рендер-цілі зі Step кадру N+1 (objTitle: назва в global.surf1, до 9 мс GS) — у GS одразу, як
 * він домалював кадр N, ще до vsync. Раніше воно чекало в пулі кінця фази Draw і виконувалось разом із нею: GS стояв, поки EE
 * чекав vsync і будував Draw, — період = GS(Step) + GS(Draw) + EE(Draw) на межі 16.7 мс. На екран тут нічого не малюється
 * (малювання на екран поза кадром спершу викликає pace — screen_guard), тож перемикання буфера не зачеплено, а
 * порядок команд GS той самий. --kick-kb 0 вимикає (разом із частинами). Тіло — як queue_kick (її виклик звідси змусив би
 * GCC винести її окремо й зсунути код). Рядок журналу — plat_gs_print_early. */
#ifndef _EE
void (*plat_gs_flip_hook)(unsigned fb_addr);   /* симулятор: кожен показаний кадр (hm_gssim --flip-hash) */
#define FLIP_HOOK(k) do { if (plat_gs_flip_hook) plat_gs_flip_hook(s_gs->ScreenBuffer[(k) & 1]); } while (0)
#else
#define FLIP_HOOK(k) (void)0
#endif
static HM_TAIL void early_kick_flip(void) {
    if (s_part_kb && !s_gsprof && !s_pxc_on) {
        pend_flush();
        if (queue_has_data()) {
            GSQUEUE *q = s_gs->CurQueue;
            unsigned long used = (unsigned long)((u8 *)q->pool_cur - (u8 *)q->pool[q->dbuf]);
            if (used > s_st.queue_peak) s_st.queue_peak = used;
            s_early_batch = ss_batch();
            gs_queue_exec_safe();   /* GS вільний: pace уже дочекався FINISH */
            ss_queue_kicked();
            s_part_up0 = s_up_total;
            s_early = 1;
            s_early_n++;
        }
    }
    FLIP_HOOK(s_gs->ActiveBuffer);
    gsKit_sync_flip(s_gs);
    s_flip_vbl = s_vbl_n;
}
#ifdef HM_DEBUG
static unsigned long s_vbl_seen HM_BSS_TAIL;
static volatile unsigned s_vbl_jit HM_BSS_TAIL = 0;
static unsigned s_busy_max HM_BSS_TAIL = 0;   /* найбільша робота EE між показами у вікні (за нею вмикається конвеєр) */
static unsigned s_miss_at[3] HM_BSS_TAIL = { 99u, 99u, 99u }, s_miss_n HM_BSS_TAIL = 0;
HM_TAIL void plat_gs_print_early(long frame) {
    plat_gs_print_uptop(frame);
    /* рядок — не в .rodata: там він зсунув би константи float платформи (читаються на кожній вершині) */
    static char fmt[] HM_BSS_TAIL = "[ps2] early f=%ld n=%lu ahead=%lu miss=%ld wait_gs=%lu miss_at=%u,%u,%u isr_us=%u busy_us=%u\n";
    printf(fmt, frame, s_early_n, s_ahead_n, (long)(s_vbl_n - s_vbl_seen) - 60l, s_ahead_late,
           s_miss_at[0], s_miss_at[1], s_miss_at[2], s_vbl_jit / 295u, s_busy_max / 295u);   /* miss — vsync понад один на ітерацію; miss_at — у яких кадрах (mod 60), 99 — немає */
    s_miss_at[0] = s_miss_at[1] = s_miss_at[2] = 99u; s_miss_n = 0; s_vbl_jit = 0; s_busy_max = 0;
    s_early_n = s_ahead_n = s_ahead_late = 0;
    s_vbl_seen = s_vbl_n;
    {   /* R1.9.3: поділ RAM між купою й тайлами (ram_split.h): запас і найменший запас від старту */
        static char ram_fmt[] HM_BSS_TAIL = "[ps2] ram f=%ld tiles=%u gap_kb=%u gap_min_kb=%u packed=%u/%uKB packs=%lu unpacks=%lu\n";
        unsigned tn, gap, gmin, pn, pkb;   /* packed — холодні тайли, стиснені в купі (ss_pack_cold), і скільки разів стискали / розпаковували */
        unsigned long pks, upk;
        ra_stats(&tn, &gap, &gmin);
        ss_pack_stats(&pn, &pkb, &pks, &upk);
        printf(ram_fmt, frame, tn, gap, gmin, pn, pkb, pks, upk);
    }
}
#endif
static void __attribute__((noinline, noclone)) pace(void) {
    unsigned t0 = plat_cycles();
    s_paced = 1;
#ifdef _EE
    __asm__ volatile (".rept 4\n\tnop\n\t.endr");   /* розмір pace як до early_kick_flip — код за нею не зсунуто */
#endif
    if (s_owed) queue_kick();   /* відкладений кінець кадру: тепер — з очікуванням попередньої частини */
    if (s_pending) {
        unsigned gc;
        s_busy_n += (unsigned long)plat_gs_wait_finish(&gc);
        s_gs_acc += gc;
        if (gc > s_gs_max) s_gs_max = gc;
        s_gs_n++;
        if (plat_gs_ff) ;   /* перемотування: GS домалював, без показу й vsync */
        else if (s_pending_present) {
            if (s_present_hook) s_present_hook(s_gs->ScreenBuffer[s_gs->ActiveBuffer & 1]);
            early_kick_flip();   /* робота Step — у GS, потім gsKit_sync_flip */
        } else gsKit_vsync_wait();
        s_pending = 0;
    } else if (!plat_gs_ff) gsKit_vsync_wait();
    s_pace_wait += plat_cycles() - t0;
}
/* ---- Конвеєр кадрів (R1.9.2, 2026-12-21; рішення автора — після оптимізацій) ----
 * pace чекає vsync, на якому з'явиться кадр N, і лише тоді EE будує N+1. Кадр, довший за 16.7 мс, губить через це цілий vsync,
 * хоча сусідні кадри мають запас (бій на танцполі диско: 12.7 мс у середньому, піки 18–22 — штампи крові, смерті). У важкій сцені
 * показ N лише призначається (ahead_arm), а виконує його переривання vblank, щойно GS домалював; EE одразу будує N+1, тож іде
 * майже на кадр попереду й поглинає пік. Плата — у таких сценах кадр з'являється на один vsync пізніше після вводу.
 * DEVIATION(D-92): затримка показу. Логіка гри, порядок команд GS і вміст кадрів ті самі (hm_gssim --ahead 2 --flip-hash).
 * Поки показ призначено (s_arm), N+1 малює в буфер, який ще на екрані, тож черга в GS не йде: s_part_kb = 0 зупиняє частини,
 * кінець кадру чекає в s_arm_owed (стане s_owed), решта відправлень — через queue_exec_shown. Більше одного кадру наперед EE не
 * йде: наступний pace_next спершу чекає призначеного показу. DMA кадру N під час побудови N+1 — як у early_kick_flip: s_early.
 * s_owed і s_part_kb переривання міняє, лише поки s_arm = 1; гарячий код (part_kick_maybe, plat_gs_poll) читає їх, як раніше. */
#define AHEAD_BUSY_CYC (294912u * 14u)    /* робота EE між показами, з якої кадр — важкий: 14 мс із 16.7 */
#define AHEAD_LONG_CYC (294912u * 25u)    /* період показів, що означає пропущений vsync */
#define AHEAD_HOLD 120                    /* кадрів після останнього важкого */
static volatile int s_arm HM_BSS_TAIL = 0;
static volatile int s_arm_owed HM_BSS_TAIL = 0;
static unsigned s_arm_kb HM_BSS_TAIL = 0, s_pace_end HM_BSS_TAIL = 0;
static u64 s_arm_fb HM_BSS_TAIL = 0;
static int s_heavy HM_BSS_TAIL = 0, s_sync_next HM_BSS_TAIL = 0;
static unsigned s_loop_t0 HM_BSS_TAIL = 0;
static int s_loop_on HM_BSS_TAIL = 0, s_was_ahead HM_BSS_TAIL = 0;
#ifdef _EE
static int s_vbl_id HM_BSS_TAIL = -1;
#ifdef HM_DEBUG
#define VSYNC_CYC 4920119u   /* 1001/60000 с NTSC, такти EE 294.912 МГц */
static unsigned s_vbl_cyc HM_BSS_TAIL = 0;
#endif
#endif
static inline __attribute__((always_inline)) void flip_now(void) {
#ifdef _EE
    *(volatile u64 *)0x12000090 = s_arm_fb;   /* DISPFB2 — як gsKit_sync_flip (дизасемблер) */
#endif
    s_flip_vbl = s_vbl_n;
    s_part_kb = s_arm_kb;
    if (s_arm_owed) { s_arm_owed = 0; s_owed = 1; }
    s_arm = 0;
}
#ifdef _EE
static HM_TAIL int vbl_isr(int cause) {
    (void)cause;
    s_vbl_n++;
#ifdef HM_DEBUG
    {   /* нерівномірність переривань: показ мусить потрапити у вертикальне гасіння (≈ 1.4 мс), інакше кадр розірветься */
        unsigned c = plat_cycles(), d = c - s_vbl_cyc, j = d > VSYNC_CYC ? d - VSYNC_CYC : VSYNC_CYC - d;
        if (s_vbl_cyc && j > s_vbl_jit) s_vbl_jit = j;
        s_vbl_cyc = c;
    }
#endif
    if (s_arm) {
        if (*GS_CSR & 2) flip_now();
        else s_ahead_late++;   /* GS ще малює — наступний vblank */
    }
    ExitHandler();
    return 0;
}
#endif
/* дочекатися призначеного показу */
static HM_TAIL void flip_drain(void) {
#ifdef _EE
    unsigned t = plat_cycles();
    while (s_arm)
        if ((unsigned)(plat_cycles() - t) > 294912u * 100u) {   /* GS завис: як тайм-аут plat_gs_wait_finish */
            DIntr();
            if (s_arm) { s_finish_timeouts++; flip_now(); }
            EIntr();
        }
#else
    if (s_arm) { dmaKit_wait_fast(); FLIP_HOOK(s_gs->ActiveBuffer ^ 1); flip_now(); }
#endif
}
static HM_TAIL void queue_exec_shown(GSGLOBAL *gs) {
    if (s_arm) flip_drain();
    gsKit_queue_exec(gs);
}
/* кінець кадру: у GS одразу; GS ще малює частину цього кадру — s_owed (опис у plat_frame_end); попередній кадр ще не показано — s_arm_owed */
static HM_TAIL void frame_send(void) {
#ifdef _EE
    int armed;
    DIntr();
    if ((armed = s_arm) != 0) s_arm_owed = 1;
    EIntr();
    if (armed) return;
    if (s_part_kb && !s_gsprof && !(*GS_CSR & 2)) { s_owed = 1; return; }   /* лише з частинами: без них поведінка як до R1.9.1 (б) крок 2 */
#else
    if (s_arm) { s_arm_owed = 1; return; }
#endif
    queue_kick();
}
static HM_TAIL void ahead_arm(void) {
    unsigned fb = (unsigned)s_gs->ScreenBuffer[s_gs->ActiveBuffer & 1];
#ifdef _EE
    DIntr();
#endif
    s_arm_fb = (u64)(fb / 8192u) | ((u64)((unsigned)s_gs->Width / 64u) << 9) | ((u64)(unsigned)s_gs->PSM << 15);
    s_gs->ActiveBuffer ^= 1;   /* gsKit_sync_flip ще ставить FRAME / SCISSOR; у нас їх пише кожен plat_surface_target */
    s_arm_kb = s_part_kb;
    s_part_kb = 0;
    s_arm = 1;
#ifdef _EE
    EIntr();
#endif
    s_ahead_n++;
}
static int ahead_can(void) {
#ifdef _EE
    if (s_gs->FirstFrame || s_gs->DoubleBuffering != GS_SETTING_ON) return 0;
#else
    if (s_ahead_mode == 3) return s_pf % 12 < 7 && s_pending && s_pending_present && s_part_kb;   /* hm_gssim --ahead 3: переходи між режимами */
#endif
    return s_pending && s_pending_present && !plat_gs_ff && s_part_kb && !s_gsprof && !s_pxc_on &&
           (s_ahead_mode == 2 || (s_ahead_mode == 1 && s_heavy > 0));
}
static HM_TAIL void pace_next(void) {
    unsigned t0 = plat_cycles(), t1;
    int sync = s_sync_next, back = 0;   /* back — перехід «конвеєр → звичайний показ»: тут два покази, призначений і свій, тобто два vsync — не пропуск */
#ifdef _EE
    if (s_vbl_id < 0) { s_vbl_id = AddIntcHandler(INTC_VBLANK_S, vbl_isr, 0); EnableIntc(INTC_VBLANK_S); }
#endif
    s_sync_next = 0;
    if (s_loop_on) s_pace_end += t0 - s_loop_t0;   /* показ із plat_gs_iter_end: друк до нього не рахувати */
#ifdef HM_DEBUG
    if ((unsigned)(t0 - s_pace_end) > s_busy_max) s_busy_max = t0 - s_pace_end;
#endif
    if ((unsigned)(t0 - s_pace_end) > AHEAD_BUSY_CYC) s_heavy = AHEAD_HOLD;
    else if (s_heavy > 0) s_heavy--;
    if (s_arm) flip_drain();
    if (!sync && ahead_can()) {
        s_paced = 1;
        if (s_owed) queue_kick();
#ifdef _EE
        if (s_present_hook) {   /* знімки --vshots: як у pace, GS домалював, номер кадру той самий */
            unsigned gc;
            plat_gs_wait_finish(&gc);
            s_present_hook(s_gs->ScreenBuffer[s_gs->ActiveBuffer & 1]);
        }
#endif
        ahead_arm();
        s_pending = 0;
        s_early = 1;                      /* DMA цього кадру ще триває */
        s_early_batch = ss_batch() - 1u;  /* останній виконаний пакет; попередні GS уже закінчив */
        s_was_ahead = 1;
        s_pace_wait += plat_cycles() - t0;
    } else {
        s_pace_wait += plat_cycles() - t0;
        pace();
        back = s_was_ahead;
        s_was_ahead = 0;
    }
    t1 = plat_cycles();
    if (!back && (unsigned)(t1 - s_pace_end) > AHEAD_LONG_CYC) s_heavy = AHEAD_HOLD;
    s_pace_end = s_loop_t0 = t1;
#if defined(_EE) && defined(HM_DEBUG)
    {
        static unsigned long seen HM_BSS_TAIL;
        unsigned long v = s_flip_vbl;   /* vblank останнього показу */
        if (v != seen) {
            if (v - seen > 1ul + (unsigned)back && seen && s_miss_n < 3) s_miss_at[s_miss_n++] = (unsigned)(gm_state.frame % 60);
            seen = v;
        }
    }
#endif
}
/* перед виходом: призначений показ виконано, переривання знято */
HM_TAIL void plat_gs_ahead_stop(void) {
    flip_drain();
    s_ahead_mode = 0;
#ifdef _EE
    if (s_vbl_id >= 0) {   /* спершу вимкнути: ввімкнене переривання без обробника ядро зустрічає зупинкою («# INTC(2) Handler does not exist.») */
        DisableIntc(INTC_VBLANK_S);
        RemoveIntcHandler(INTC_VBLANK_S, s_vbl_id);
        s_vbl_id = -1;
    }
#endif
}
static void ensure_paced(void) { if (!s_paced) pace_next(); }
/* час між кадрами (друк журналу раз на 60 кадрів, запис на карту) — не робота гри: важким кадр від нього не стає */
static HM_TAIL void loop_time(int begin) {
    unsigned t = plat_cycles();
    if (begin) { if (s_loop_on) s_pace_end += t - s_loop_t0; s_loop_on = 0; }
    else { s_loop_t0 = t; s_loop_on = 1; }
}
HM_TAIL void plat_gs_loop_skip(unsigned t0) { s_pace_end += plat_cycles() - t0; }   /* хеш стану (--hash-every) посеред ітерації */
void plat_gs_iter_begin(void) { s_paced = 0; s_kicked_iter = 0; loop_time(1); }
void plat_gs_iter_end(void) { ensure_paced(); }
void plat_gs_frame_presented(int presented) { if (s_pending && s_kicked_iter) s_pending_present = presented; loop_time(0); }
int plat_gs_kicked_this_iter(void) { return s_kicked_iter; }
void plat_gs_set_present_hook(void (*fn)(unsigned fb_addr)) { s_present_hook = fn; }
void plat_gs_pipe_stats(PlatGsPipe *out, int reset) {
    out->gs_acc = s_gs_acc; out->gs_max = s_gs_max; out->gs_n = s_gs_n; out->busy = s_busy_n; out->pace_wait = s_pace_wait;
    if (reset) { s_gs_acc = s_gs_max = s_gs_n = 0; s_busy_n = 0; }
}
unsigned plat_gs_pace_wait_cycles(void) { return s_pace_wait; }
/* малювання на екран поза кадром: спершу показ відкладеного кадру (новий задній буфер), ножиці коду гри — ті самі */
static void screen_guard(void) {
    if (s_target < 0 && !s_frame_open && !s_paced) {
        int sc[4];
        memcpy(sc, s_sc, sizeof sc);
        ensure_paced();
        plat_surface_target(-1);
        memcpy(s_sc, sc, sizeof sc);
        emit_target_regs(0);
    }
}

/* Чекати, доки GS домалює відправлену чергу (DMA GIF і подія FINISH). Повертає 1, якщо на момент виклику GS ще
 * малював (без очікування показ зачепив би недомальований буфер); *gs_cyc — такти EE від відправлення черги до
 * кінця (якщо GS уже закінчив — до моменту виклику, тобто верхня межа). Тайм-аут 100 мс (лічильник). */
int plat_gs_wait_finish(unsigned *gs_cyc) {
    int busy = 0;
    dmaKit_wait_fast();
#ifdef _EE
    {
        unsigned t = plat_cycles();
        busy = !(*GS_CSR & 2);
        while (!(*GS_CSR & 2))
            if ((unsigned)(plat_cycles() - t) > 294912u * 100u) { s_finish_timeouts++; break; }
    }
#endif
    if (gs_cyc) *gs_cyc = plat_cycles() - s_kick_cyc;
    return busy;
}
unsigned long plat_gs_finish_timeouts(void) { return s_finish_timeouts; }

#if defined(_EE) && defined(HM_DEBUG)
/* Знімок кадру з VRAM консолі (R1.9.6): передача GS → EE (GS User's Manual, «Local → Host»): пакет GIF A+D з
 * BITBLTBUF / TRXPOS / TRXREG / FINISH / TRXDIR = 1 через DMA каналу 2, потім VIF1_STAT.FDR = 1 і BUSDIR = 1 —
 * дані йдуть FIFO VIF1, DMA каналу 1 приймає їх у RAM; після — напрямок назад. Регістри DMA пишуться напряму
 * (EE User's Manual 5: Dn_CHCR / MADR / QWC). Викликати, коли GS вільний (хук показу: після plat_gs_wait_finish).
 * Кадр CT24 (3 байти R, G, B на піксель — той самий порядок, що й у PPM P6) пишеться у файл path. 1 — успіх. */
int plat_gs_vram_shot(unsigned fb_addr, const char *path) {
    /* Смугами по 32 рядки (рядок сторінок CT24: 64×32 = 8 КБ) — 60 КБ замість 840: інакше знімка не було саме тоді, коли
     * бракує пам'яті (R1.9.3) */
    const int w = s_gs->Width, h = s_gs->Height;
    const unsigned long band = (unsigned long)w * 32ul * 3ul;
    unsigned char *buf;
    FILE *f = 0;
    unsigned long k, sum = 0;
    int y, dry = !strcmp(path, "host:-");   /* host:- — лише читання (налагодження самого знімка): контрольна сума */
    if (s_gs->PSM != GS_PSM_CT24 || band % 128ul) { printf("[shot] unsupported fb psm=%d %dx%d\n", s_gs->PSM, w, h); return 0; }
    buf = (unsigned char *)memalign(64, band);
    if (!buf) { gm_alloc_fail("screenshot", band); printf("[shot] no RAM for %lu B\n", band); return 0; }
    if (!dry && !(f = fopen(path, "wb"))) { printf("[shot] cannot open %s\n", path); free(buf); return 0; }
    if (f) fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (y = 0; y < h; y += 32) {
        int rows = h - y < 32 ? h - y : 32;
        unsigned long bytes = (unsigned long)w * (unsigned long)rows * 3ul;
        if (!gs_download(fb_addr + (unsigned)(w / 64) * 8192u * (unsigned)(y / 32), w / 64, s_gs->PSM, w, rows, buf, bytes)) break;
        if (f) fwrite(buf, 1, bytes, f);
        else for (k = 0; k < bytes; k++) sum = sum * 31ul + buf[k];
    }
    if (f) fclose(f);
    free(buf);
    if (y < h) return 0;
    if (dry) printf("[shot] read-only %dx%d fb=0x%06x sum=%08lx\n", w, h, fb_addr, sum);
    else printf("[shot] %s %dx%d fb=0x%06x\n", path, w, h, fb_addr);
    return 1;
}
#endif

/* ---- налагоджувальний рядок на екрані (R1.9.1: на консолі без PS2Link журналу немає) ----
 * Власний піксельний шрифт 3×5 (лише потрібні символи), прямокутники GS без текстури поверх кадру. */
static const char *s_overlay;
void plat_gs_set_overlay(const char *text) { s_overlay = text; }
static const struct { char c; unsigned char r[5]; } k_font[] = {
    { '0', { 7, 5, 5, 5, 7 } }, { '1', { 2, 6, 2, 2, 7 } }, { '2', { 7, 1, 7, 4, 7 } }, { '3', { 7, 1, 7, 1, 7 } },
    { '4', { 5, 5, 7, 1, 1 } }, { '5', { 7, 4, 7, 1, 7 } }, { '6', { 7, 4, 7, 5, 7 } }, { '7', { 7, 1, 1, 1, 1 } },
    { '8', { 7, 5, 7, 5, 7 } }, { '9', { 7, 5, 7, 1, 7 } }, { '.', { 0, 0, 0, 0, 2 } }, { '/', { 1, 1, 2, 4, 4 } },
    { ':', { 0, 2, 0, 2, 0 } }, { '-', { 0, 0, 7, 0, 0 } }, { 'A', { 2, 5, 7, 5, 5 } }, { 'B', { 6, 5, 6, 5, 6 } },
    { 'C', { 3, 4, 4, 4, 3 } }, { 'D', { 6, 5, 5, 5, 6 } }, { 'E', { 7, 4, 6, 4, 7 } }, { 'F', { 7, 4, 6, 4, 4 } },
    { 'G', { 3, 4, 5, 5, 3 } }, { 'H', { 5, 5, 7, 5, 5 } }, { 'I', { 7, 2, 2, 2, 7 } }, { 'K', { 5, 5, 6, 5, 5 } },
    { 'L', { 4, 4, 4, 4, 7 } }, { 'M', { 5, 7, 7, 5, 5 } }, { 'N', { 6, 5, 5, 5, 5 } }, { 'O', { 2, 5, 5, 5, 2 } },
    { 'P', { 6, 5, 6, 4, 4 } }, { 'R', { 6, 5, 6, 5, 5 } }, { 'S', { 3, 4, 2, 1, 6 } }, { 'T', { 7, 2, 2, 2, 2 } },
    { 'U', { 5, 5, 5, 5, 7 } }, { 'V', { 5, 5, 5, 5, 2 } }, { 'W', { 5, 5, 7, 7, 5 } }, { 'Y', { 5, 5, 2, 2, 2 } },
};
static void overlay_rect(int x0, int y0, int x1, int y1, unsigned rgb) {
    u64 *p = ad_begin(3);
    AD(p, GS_RGBAQ, GS_SETREG_RGBAQ(rgb & 255u, (rgb >> 8) & 255u, (rgb >> 16) & 255u, 0x80, 0));
    AD(p, GS_XYZ2, GS_SETREG_XYZ2((unsigned)(x0 * 16 + s_gs->OffsetX), (unsigned)(y0 * 16 + s_gs->OffsetY), 0));
    AD(p, GS_XYZ2, GS_SETREG_XYZ2((unsigned)(x1 * 16 + s_gs->OffsetX), (unsigned)(y1 * 16 + s_gs->OffsetY), 0));
}
static void overlay_draw(void) {
    const char *s;
    int sx = 2, sy = s_gs->Height > 300 ? 2 : 1;   /* піксель шрифту: 2×2 (448 рядків) або 2×1 (CRT, 240) */
    /* CRT (240p): відступ 24 рядки й 24 пікселі — поза overscan кінескопа (у автора 8 рядків від верху обрізались) */
    int x0 = sy == 1 ? 24 : 8, x = x0, y = sy == 1 ? 24 : 8 * sy, cols = 0, rows = 1, n = 0;
    u64 *p;
    if (!s_overlay || !s_overlay[0]) return;
    for (s = s_overlay; *s; s++) { if (*s == '\n') { rows++; n = 0; } else if (++n > cols) cols = n; }
    set_test(0);
    p = ad_begin(1);
    AD(p, GS_PRIM, GS_SETREG_PRIM(6, 0, 0, 0, 0, 0, 0, 0, 0));   /* спрайт, без текстури й змішування */
    overlay_rect(x - 2 * sx, y - 2 * sy, x + cols * 4 * sx + sx, y + rows * 7 * sy, 0x000000u);
    for (s = s_overlay; *s; s++) {
        unsigned k;
        if (*s == '\n') { y += 7 * sy; x = x0; continue; }
        for (k = 0; k < sizeof k_font / sizeof k_font[0]; k++)
            if (k_font[k].c == *s) {
                int r, c;
                for (r = 0; r < 5; r++)
                    for (c = 0; c < 3; c++)
                        if (k_font[k].r[r] & (4 >> c))
                            overlay_rect(x + c * sx, y + r * sy, x + (c + 1) * sx, y + (r + 1) * sy, 0x40FF40u);
                break;
            }
        x += 4 * sx;
    }
    s_cur_tex0 = s_cur_clamp = s_cur_tex1 = s_cur_alpha = ~0ull;
}

/* ---- screen_refresh поза кадром (R1.8.7, docs/GM7_RUNNER.md, розділ 10) ----
 * Головна програма: plat_gs_present_begin(); показ так само, як у кінці кадру (PS2 — gsKit_sync_flip, hm_gssim —
 * перемикання ActiveBuffer); plat_gs_present_end(). Раннер створює пристрій D3D8 з D3DSWAPEFFECT_COPY: після Present
 * задній буфер зберігає вміст, і код гри малює далі поверх (scrShowDate: draw_clear один раз, потім 100 ітерацій
 * тексту). Тут — копія показаного буфера в новий задній одним спрайтом GS (текстура — показаний CT24, без змішування),
 * потім відновлення цілі й ножиць, що були до показу (view / d3d_set_projection_ortho коду гри). */
static void screen_keep(void);
/* screen_refresh поза кадром: відкладений кадр показано (ensure_paced), далі черга з малюванням події → кінець GS
 * → показ (vsync, перемикання) → копія показаного буфера в новий задній (screen_keep) → ціль і ножиці як були. */
void plat_gs_present(void) {
    int tgt = s_target, sc[4];
    unsigned gc;
    memcpy(sc, s_sc, sizeof sc);
    ensure_paced();
    queue_kick();
    plat_gs_wait_finish(&gc);
    if (s_present_hook) s_present_hook(s_gs->ScreenBuffer[s_gs->ActiveBuffer & 1]);
    FLIP_HOOK(s_gs->ActiveBuffer);
    gsKit_sync_flip(s_gs);
    s_pending = 0;
    frame_state_reset();
    screen_keep();
    plat_surface_target(tgt);
    memcpy(s_sc, sc, sizeof sc);
    if (s_target < 0 || s_surf[s_target].kind == 1) emit_target_regs(0);
}
/* R1.9.1 (в): копія — передачею VRAM → VRAM (BITBLTBUF / TRXPOS / TRXREG, TRXDIR = 2), побайтно точна. Раніше —
 * текстурований спрайт з UV на межах текселів: на консолі кожна з 100 копій scrShowDate зсувала вміст на піксель
 * управо-вниз (напис «стікав» у кут); PCSX2 і hm_gssim брали тексель точно. Передача йде в черзі GIF після
 * малювання показаного кадру, тож читає вже готовий буфер. */
static void screen_keep(void) {
    unsigned src = s_gs->ScreenBuffer[(s_gs->ActiveBuffer ^ 1) & 1], dst = s_gs->ScreenBuffer[s_gs->ActiveBuffer & 1];
    int w = s_gs->Width, h = s_gs->Height;
    u64 *p = ad_begin(4);
    AD(p, GS_BITBLTBUF, GS_SETREG_BITBLTBUF(src / 256, w / 64, s_gs->PSM, dst / 256, w / 64, s_gs->PSM));
    AD(p, GS_TRXPOS, GS_SETREG_TRXPOS(0, 0, 0, 0, 0));
    AD(p, GS_TRXREG, GS_SETREG_TRXREG(w, h));
    AD(p, GS_TRXDIR, GS_SETREG_TRXDIR(2));
    s_st.passes++;
}

/* DEVIATION(D-82): знімок екрана (screen_save) — опис біля s_shot */
HM_TAIL int plat_dyn_from_screen(int w, int h) {
    int fw = s_gs->Width, fh = s_gs->Height, pw = fw / 2, fbw = (pw + 63) / 64;
    /* відправлений, але ще не показаний кадр — у буфері малювання; інакше — той, що на екрані */
    unsigned src = s_gs->ScreenBuffer[(s_pending ? s_gs->ActiveBuffer : s_gs->ActiveBuffer ^ 1) & 1];
    u64 *p;
    if (w <= 0 || h <= 0) return -1;
    pend_flush();
    if (!s_shot.used) {
        int ok;
        s_rt_reserve = 128u * 1024u;   /* на паузі текстур мало: шрифти й розгортка */
        ok = vram_alloc_rt((unsigned)fbw * 64u * (unsigned)((fh + 31) & ~31) * 4u, &s_shot.addr);
        s_rt_reserve = 256u * 1024u;
        if (!ok) { printf("[gs] screen snapshot: no VRAM\n"); return -1; }
    }
    s_shot.used = 1; s_shot.w = w; s_shot.h = h; s_shot.pw = pw; s_shot.ph = fh;
    screen_map(&s_shot.kx, &s_shot.ky, &s_shot.ox, &s_shot.oy);
    p = ad_begin(14);
    AD(p, GS_TEXFLUSH, 0);
    AD(p, GS_FRAME_1, GS_SETREG_FRAME(s_shot.addr / 8192, fbw, GS_PSM_CT32, 0));
    AD(p, GS_SCISSOR_1, GS_SETREG_SCISSOR(0, pw - 1, 0, fh - 1));
    AD(p, GS_TEST_1, GS_SETREG_TEST(0, 0, 0, 0, 0, 0, 1, 1));
    AD(p, GS_TEX0_1, GS_SETREG_TEX0(src / 256, fw / 64, s_gs->PSM, 10, 9, 1, 0, 0, 0, 0, 0, 0));   /* альфа CT24 — TEXA: 0x80 */
    AD(p, GS_TEX1_1, GS_SETREG_TEX1(0, 0, 0, 0, 0, 0, 0));
    AD(p, GS_CLAMP_1, GS_SETREG_CLAMP(1, 1, 0, 0, 0, 0));
    AD(p, GS_RGBAQ, GS_SETREG_RGBAQ(128, 128, 128, 128, 0));
    AD(p, GS_PRIM, GS_SETREG_PRIM(6, 0, 1, 0, 0, 0, 1, 0, 0));
    /* UV — по центрах текселів (2x + 0.5, y + 0.5): на межах консоль зсувала копію на піксель (див. screen_keep) */
    AD(p, GS_UV, GS_SETREG_UV(8, 8));
    AD(p, GS_XYZ2, GS_SETREG_XYZ2((unsigned)s_gs->OffsetX, (unsigned)s_gs->OffsetY, 0));
    AD(p, GS_UV, GS_SETREG_UV((unsigned)(fw * 16 + 8), (unsigned)(fh * 16 + 8)));
    AD(p, GS_XYZ2, GS_SETREG_XYZ2((unsigned)(pw * 16 + s_gs->OffsetX), (unsigned)(fh * 16 + s_gs->OffsetY), 0));
    AD(p, GS_TEXFLUSH, 0);
    s_cur_tex0 = s_cur_clamp = s_cur_tex1 = s_cur_test = ~0ull;
    s_st.passes++;
    if (s_target < 0 || s_surf[s_target].kind == 1) emit_target_regs(0);
    printf("[gs] screen snapshot %dx%d vram=0x%06x tex_pool_free_kb=%lu\n", pw, fh, s_shot.addr, plat_gs_vram_free() / 1024ul);
    return DYN_SCREEN;
}

void plat_gs_stats(PlatGsStats *out, int reset) {
    s_st.queue_drops = s_queue_drops;
    s_st.queue_flushes = s_queue_flushes;
    *out = s_st;
    if (reset) memset(&s_st, 0, sizeof s_st);
}

/* Розклад VRAM за буферами кадру (s_gs->CurrentPointer): смуга тайлів, кеш тайлів, кільце текстур. Рендер-цілі — з верху (s_rt_lo),
 * їх не чіпає. Таблиця власників — одразу на найбільший пул (240p): зміна режиму в меню (D-90) не виділяє RAM. 0 — нестача RAM. */
#define POOL_240P (4u * 1024u * 1024u - 0x140000u)   /* пул після буферів кадру 640×240 CT24 */
static HM_TAIL int vram_layout(void) {
    unsigned pool, extra, n;
    s_pool_lo = (s_gs->CurrentPointer + VBLK - 1) & ~(VBLK - 1);
    pool = s_pool_hi - s_pool_lo;
    n = (pool > POOL_240P ? pool : POOL_240P) / VBLK;
    extra = pool > POOL_448I ? pool - POOL_448I : 0;   /* кеш тайлів — лише VRAM понад пул 448i (CRT-режим) */
    s_tc_n = (int)(extra / stream_tile_bytes());
    if (plat_gs_tc_slots >= 0) s_tc_n = plat_gs_tc_slots;   /* вимірювання: hm_gssim --tc-slots */
    if (s_tc_n > TCACHE_MAX) s_tc_n = TCACHE_MAX;
    s_tc_lo = s_pool_lo + STREAM_N * stream_tile_bytes();
    s_tex_lo = s_tc_lo + (unsigned)s_tc_n * stream_tile_bytes();
    s_ring = s_tex_lo;
    if (!s_owner) s_owner = (GsSlot **)calloc(n, sizeof(GsSlot *));
    if (!s_owner) gm_alloc_fail("vram owners", (unsigned long)n * sizeof(GsSlot *));
    return s_owner != 0;
}

/* ---- роздільність екрана (D-78, D-80, D-90) ----
 * Збережений вибір (четвертий рядок volume.dat) — до ввімкнення GS; явний --mode головніший. */
static int s_mode_448 HM_BSS_TAIL = PS2_SCREEN_INT2;   /* куди повертатися з 240p */
HM_TAIL void plat_gs_saved_mode(void) {
    if (!s_mode_set && plat_gs_saved_240p() == 1) plat_gs_set_screen_mode(PS2_SCREEN_CRT);
}
/* Пункт меню RESOLUTION (hm_screen_next): у кінці ітерації головного циклу. Кадр, у якому змінили, показується ще в старому режимі;
 * потім екран чорніє, GS починає з нуля, і все, що було у VRAM, передається заново. Рендер-цілі цієї кімнати лишаються з тими самими
 * номером і розміром, але порожні (objTitle малює global.surf1 щокадру в Step); цілі інших кімнат втрачаються, як у D-72. */
HM_TAIL void plat_gs_screen_sync(void) {
    int k;
    unsigned gc;
    if (gm_screen_item <= 0 || gm_screen == (s_mode == PS2_SCREEN_CRT)) return;
    s_paced = 0;
    s_sync_next = 1;
    ensure_paced();        /* показ відкладеного кадру */
    pend_flush();
    plat_surface_target(-1);
    for (k = 0; k < MAX_SURF; k++) {
        if (s_surf[k].kind != 1) continue;
        if (s_surf[k].room_used < s_room_epoch) { surf_lose(k); continue; }
        vram_free_rt(s_surf[k].addr);
        if (s_surf[k].paddr) vram_free_rt(s_surf[k].paddr);
    }
    if (s_shot.used) plat_dyn_free(DYN_SCREEN);
    rtdl_drop();
    vram_evict_range(s_tex_lo, s_rt_lo);
    plat_gs_tile_cache(s_tc_on);
    for (k = 0; k < STREAM_N; k++) if (s_stream_owner[k]) { s_stream_owner[k]->valid = 0; s_stream_owner[k] = 0; }
    plat_gs_black(s_gs);
    s_kick_cyc = plat_cycles();
    finish_dma();
    plat_gs_wait_finish(&gc);
    if (s_mode != PS2_SCREEN_CRT) { s_mode_448 = s_mode; s_mode = PS2_SCREEN_CRT; } else s_mode = s_mode_448;
    plat_gs_video(s_gs);
    vram_layout();
    s_idclut_uploaded = 0;
    frame_state_reset();   /* регістри GS після скидання, кеш регістрів, ціль — новий задній буфер */
    for (k = 0; k < MAX_SURF; k++) {
        Surf *s = &s_surf[k];
        unsigned bytes;
        int w = s->w, h = s->h, fbw = s->fbw, had_p = s->paddr != 0, ru = (int)s->room_used;
        if (s->kind != 1) continue;
        bytes = (unsigned)fbw * 64u * (unsigned)((h + 31) & ~31) * 4u;
        memset(s, 0, sizeof *s);
        if (!vram_alloc_rt(bytes, &s->addr)) { s_lost_seq[k] = ++s_lost_n; printf("[gs] surface id=%d %dx%d lost: screen mode\n", k, w, h); continue; }
        s->kind = 1; s->w = w; s->h = h; s->fbw = fbw; s->room_used = (unsigned)ru; s->p_valid = 1;
        if (!had_p || !vram_alloc_rt(bytes, &s->paddr)) s->paddr = 0;
        plat_surface_target(k);
        plat_clear(0, 0);
    }
    plat_surface_target(-1);
    printf("[gs] screen mode=%d %dx%d vram_pool=0x%06x pool_kb=%u tile_slots=%d tex_pool_free_kb=%lu\n", s_mode, s_gs->Width, s_gs->Height,
           s_pool_lo, (s_pool_hi - s_pool_lo) / 1024u, s_tc_n, plat_gs_vram_free() / 1024ul);
}

/* Маска Рассела (D-99): кольори спрайтів змінилися. Між кадрами: показ попереднього і вся DMA — до кінця, далі розпаковане, місця у
 * VRAM і варіанти палітр — геть. Поверхні лишаються, як були намальовані. Триває, доки видиме не розпакується заново. */
HM_TAIL void plat_textures_reload(void) {
    int k, ch;
    TexEntry *e;
    ensure_paced();
    pend_flush();
    finish_dma();
    rtdl_drop();
    tex_evict_all();
    vram_evict_range(s_tex_lo, s_rt_lo);
    for (k = 0; (e = tex_entry(k)); k++) {
        GsTex *g = (GsTex *)e->plat;
        if (!g || e->kind != GM_TEX_SPRITE) continue;
        for (ch = 0; ch < 4; ch++) { free(g->var_clut[ch]); g->var_clut[ch] = 0; }
        g->grey = -1;
    }
    s_cur_tex0 = ~0ull;
}

HM_TAIL void plat_surface_recolor(int id, GMRecolorFn fn) {
    if (id >= 0 && id < MAX_SURF && s_surf[id].kind == 2) ss_recolor(s_surf[id].soft, fn);
}
HM_TAIL int plat_tex_row(int kind, int index, int frame, int x, int y, int n, unsigned *out) {
    TexEntry *e = tex_entry(tex_find(kind, index, frame));
    int k;
    if (!e || y < 0 || y >= e->h || !tex_use(e, s_pf)) return 0;
    for (k = 0; k < n; k++) out[k] = x + k >= 0 && x + k < e->w ? tex_texel(e, x + k, y) : 0;
    return 1;
}

int plat_gs_init(GSGLOBAL *gs, const unsigned char *tex_file, unsigned long tex_size) {
    gm_rect_fill_eps = 1.0f / 16.0f;   /* крок координат GS (12.4): 0.01 раннера в ньому губиться (draw.c: rect_norm) */
    ss_oom_hook = lose_idle_soft;   /* D-72: нестача RAM для тайлів — втрата неактивної програмної поверхні */
    tex_oom_hook = finish_dma;
    tex_color_hook = gm_cow_pixels;
    ra_tight_hook = reclaim_deferred;
    gm_oom_hook = lose_idle_soft;   /* знімок стану (game_save) без пам'яті — те саме, потім повтор */
    ra_brk_hook = brk_reclaim;
    ss_dma_wait_hook = dma_wait_all;
    ss_dma_busy_hook = dma_busy;   /* DMA ще йде — копія тайла замість очікування (soft_surf.c: tile_writable) */
    ss_clock = clock_fn;   /* тайл з уже виконаного пакета черги — запис на місці після кінця DMA */
    int n;
    s_gs = gs;
    s_rt_lo = s_pool_hi = 4u * 1024u * 1024u;
    if (!vram_layout()) return -1;
#ifdef _EE
    __asm__ volatile (".rept 67\n\tnop\n\t.endr");   /* розмір як до vram_layout — код за цією функцією не зсунуто */
#endif
    /* Бюджет RAM розпакованих текстур — 2 МБ (plat_gs_tex_budget_kb). На hm_gssim шлях Devolver → метро
     * дає 246 / 246 / 247 розпакувань за бюджетів 4 / 3 / 2 МБ: пік 3.6 МБ — кадри Devolver, де вся
     * sprDevolver закріплена DMA кадру. Звільнена RAM потрібна програмним поверхням (ELF + купа ≈ 32 МБ). */
    tex_ct24_on = !(plat_gs_opt_off & 536870912u);   /* --opt-off 536870912 — sprDevolver лишається CT32 */
    n = tex_init(tex_file, tex_size, (unsigned long)plat_gs_tex_budget_kb * 1024ul);
    /* постійний CLUT «індекс → альфа» для перенесення каналів (8 КБ з верху VRAM) */
    {
        unsigned lin[256];
        int i;
        s_idclut_mem = (unsigned *)memalign(64, 2048);
        if (!s_idclut_mem) { gm_alloc_fail("identity clut", 2048ul); return -1; }
        if (!vram_alloc_rt(8192, &s_idclut_addr)) return -1;
        s_aclut_addr = s_idclut_addr + 1024u;   /* той самий блок 8 КБ: 16×16 CT32 займає перші 4 блоки GS (1 КБ) */
        for (i = 0; i < 256; i++) lin[i] = (unsigned)i << 24;
        tex_make_gs_clut(lin, s_idclut_mem);
        for (i = 0; i < 256; i++) { unsigned v = tex_alpha_from_gs((unsigned)i > 128u ? 128u : (unsigned)i); lin[i] = v | (v << 8) | (v << 16) | (255u << 24); }
        tex_make_gs_clut(lin, s_idclut_mem + 256);
    }
    printf("[gs] vram_pool=0x%06x pool_kb=%u textures=%d\n", s_pool_lo, (s_pool_hi - s_pool_lo) / 1024u, n);
    return n > 0 ? 0 : -1;
}
