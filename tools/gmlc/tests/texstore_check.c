/* texstore_check.c — хостова перевірка пулу текстур (src/platform/ps2/texstore.c, R1.9.6).
 *
 * Синтетичний textures_ps2.bin (HMP2): велика CT32 896×384 (як background0, 1 376 256 Б), три середні CT32,
 * 300 дрібних T8 і одна CT32 більша за пул. 4000 «кадрів» випадкового використання з закріпленням попереднього кадру
 * (як plat_gs.c); між кадрами — купа ріжеться блоками 64 КБ (як тайли поверхонь). Перевіряється: пікселі й CLUT
 * кожного розпакованого запису = очікувані; пул цілий (tex_pool_check) і вільне = пул − зайняте; велика текстура
 * завжди в пулі; у купу йде лише запис, більший за пул; tex_evict_unpinned не чіпає пул. Друкує рядок
 * "texpool frames=… fails=… heap=… bad=… big_in_pool=…" (test_texstore.py).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <zlib.h>

#include "texstore.h"
#include "alloc_log.h"

/* texstore.c збирається з -DTEX_TEST_ALLOC: g_heap_fail = 1 — купа відмовляє (run_heap_oom) */
static int g_heap_fail;
void *tex_test_alloc(unsigned long n) { return g_heap_fail ? 0 : memalign(64, n); }

#define NSMALL 300
#define NMED 3
#define NTEX (1 + NMED + NSMALL + 1)

static unsigned char *s_file;
static unsigned long s_len, s_cap;

static void put(const void *p, unsigned long n) {
    while (s_len + n > s_cap) { s_cap = s_cap ? s_cap * 2 : 1 << 20; s_file = realloc(s_file, s_cap); }
    memcpy(s_file + s_len, p, n);
    s_len += n;
}
static void wr16(unsigned char *p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
static void wr32(unsigned char *p, unsigned v) { wr16(p, v & 0xffffu); wr16(p + 2, v >> 16); }

static unsigned px_ct32(int i, int x, int y) { return (unsigned)(i * 2654435761u) ^ (unsigned)(x * 40503u) ^ (unsigned)(y * 69069u); }
static unsigned char px_t8(int i, int x, int y) { return (unsigned char)(i * 7 + x * 3 + y * 5); }
static unsigned clut_t8(int i, int k) { return ((unsigned)(k * 0x01010101u) ^ (unsigned)(i * 0x9e3779b9u)); }

typedef struct { int fmt, w, h; } Spec;
static Spec s_spec[NTEX];

static void build(void) {
    unsigned char hdr[8 + 24 * NTEX];
    unsigned long data_off = sizeof hdr;
    unsigned char *blobs[NTEX];
    unsigned long zs[NTEX], rs[NTEX];
    int i, x, y;
    unsigned seed = 12345;
    s_spec[0] = (Spec){ 0, 896, 384 };
    for (i = 1; i <= NMED; i++) s_spec[i] = (Spec){ 0, 200 + 8 * i, 200 };
    for (; i < 1 + NMED + NSMALL; i++) {
        seed = seed * 1103515245u + 12345u;
        s_spec[i] = (Spec){ 1, 8 + (int)((seed >> 8) % 120u), 8 + (int)((seed >> 16) % 120u) };
    }
    s_spec[i] = (Spec){ 0, 1024, 1024 };   /* 4 МБ — більша за пул */
    memcpy(hdr, "HMP2", 4);
    wr32(hdr + 4, NTEX);
    for (i = 0; i < NTEX; i++) {
        int w = s_spec[i].w, h = s_spec[i].h;
        unsigned long raw_n = s_spec[i].fmt ? 1024ul + (unsigned long)w * h : 4ul * w * h;
        unsigned char *raw = malloc(raw_n);
        uLongf zn = compressBound(raw_n);
        if (s_spec[i].fmt) {
            for (x = 0; x < 256; x++) wr32(raw + 4 * x, clut_t8(i, x));
            for (y = 0; y < h; y++) for (x = 0; x < w; x++) raw[1024 + y * w + x] = px_t8(i, x, y);
        } else {
            for (y = 0; y < h; y++) for (x = 0; x < w; x++) wr32(raw + 4 * (y * w + x), px_ct32(i, x, y));
        }
        blobs[i] = malloc(zn);
        compress2(blobs[i], &zn, raw, raw_n, 1);
        zs[i] = zn;
        rs[i] = raw_n;
        free(raw);
        hdr[8 + 24 * i] = 0;                                  /* kind */
        hdr[8 + 24 * i + 1] = (unsigned char)s_spec[i].fmt;
        wr16(hdr + 8 + 24 * i + 2, (unsigned)i);              /* index */
        wr16(hdr + 8 + 24 * i + 4, 0);
        wr16(hdr + 8 + 24 * i + 6, (unsigned)w);
        wr16(hdr + 8 + 24 * i + 8, (unsigned)h);
        wr16(hdr + 8 + 24 * i + 10, (unsigned)w);             /* stride */
        wr32(hdr + 8 + 24 * i + 12, (unsigned)data_off);
        wr32(hdr + 8 + 24 * i + 16, (unsigned)zs[i]);
        wr32(hdr + 8 + 24 * i + 20, (unsigned)rs[i]);
        data_off += zs[i];
    }
    put(hdr, sizeof hdr);
    for (i = 0; i < NTEX; i++) { put(blobs[i], zs[i]); free(blobs[i]); }
}

/* пікселі й CLUT запису = очікувані (вибірка точок) */
static int verify(int i) {
    TexEntry *e = tex_entry(tex_find(0, i, 0));
    int k, w = s_spec[i].w, h = s_spec[i].h;
    if (!e || !e->pixels) return 0;
    for (k = 0; k < 16; k++) {
        int x = (k * 37) % w, y = (k * 53) % h;
        if (s_spec[i].fmt) {
            if (e->pixels[y * e->stride + x] != px_t8(i, x, y)) return 0;
            if (e->clut[k * 13 % 256] != clut_t8(i, k * 13 % 256)) return 0;
        } else {
            const unsigned char *p = e->pixels + 4 * (y * e->stride + x);
            unsigned v = px_ct32(i, x, y);
            if (p[0] != (v & 255u) || p[1] != ((v >> 8) & 255u) || p[2] != ((v >> 16) & 255u)) return 0;
            if (p[3] != tex_alpha_to_gs(v >> 24)) return 0;
        }
    }
    return 1;
}

/* heavy = 0: помірне навантаження (у hm_gssim на туторіалі, метро й Overdose промахів пулу 0) — велика текстура
 * мусить завжди бути в пулі; heavy = 1: закріплених більше, ніж уміщає пул поруч із великою, — лише цілісність пулу,
 * правильні пікселі й запасний шлях через купу. */
static int run(int heavy) {
    const unsigned long pool = 2048ul * 1024ul;
    long f, frames = 4000;
    unsigned seed = 777;
    int bad = 0, big_heap = 0, n, k;
    void *chunks[256];
    int nch = 0;
    n = tex_init(s_file, s_len, pool);
    if (n != NTEX || tex_pool_size() != pool) { printf("init failed n=%d pool=%lu\n", n, tex_pool_size()); return 1; }
    for (f = 0; f < frames; f++) {
        int uses = heavy ? 8 + (int)(f % 9) : 3 + (int)(f % 4);
        tex_set_pin_from(f - 1);   /* як plat_gs.c: кадр f і попередній (DMA ще може читати) закріплені */
        for (k = 0; k < uses; k++) {
            int i;
            seed = seed * 1103515245u + 12345u;
            i = 1 + NMED + (int)((seed >> 8) % NSMALL);
            if (!tex_use(tex_entry(tex_find(0, i, 0)), f) || !verify(i)) bad++;
        }
        if (f % 3 == 0) {   /* тайлсет — майже щокадру, як background0 на рівні */
            if (!tex_use(tex_entry(tex_find(0, 0, 0)), f) || !verify(0)) bad++;
            if (!tex_in_pool(tex_entry(tex_find(0, 0, 0))) && !big_heap) big_heap = (int)f + 1;
        }
        if (f % 7 == 0) {
            int i = 1 + (int)(f / 7 % NMED);
            if (!tex_use(tex_entry(tex_find(0, i, 0)), f) || !verify(i)) bad++;
        }
        /* купа між кадрами ріжеться блоками 64 КБ (тайли поверхонь): пулу це не стосується */
        if (nch < 256 && f % 5 == 0) chunks[nch++] = malloc(65536 + 72);
        if (nch > 0 && f % 11 == 0) {
            int m = nch / 2;
            free(chunks[m]);
            nch--;
            chunks[m] = chunks[nch];
        }
        {
            int nr;
            long fr = tex_pool_check(&nr);
            if (fr < 0 || (unsigned long)fr + tex_ram_used() - tex_heap_used() != pool) {
                printf("pool broken f=%ld free=%ld used=%lu heap=%lu\n", f, fr, tex_ram_used(), tex_heap_used());
                return 1;
            }
        }
    }
    {   /* більша за пул — у купу; tex_evict_unpinned звільняє лише її, пул не чіпає */
        unsigned long used0, heap0 = tex_heap_alloc_count(), hb0, freed;
        int i = NTEX - 1;
        tex_set_pin_from(frames);
        if (!tex_use(tex_entry(tex_find(0, i, 0)), frames) || !verify(i)) bad++;
        if (tex_heap_alloc_count() != heap0 + 1) bad++;
        tex_set_pin_from(frames + 1);
        used0 = tex_ram_used();
        hb0 = tex_heap_used();
        freed = tex_evict_unpinned(0);
        /* звільнено рівно записи з купи (велика + ті, що не влізли раніше); пул не зменшився */
        if (hb0 < 4ul * 1024 * 1024 || freed != hb0 || tex_ram_used() != used0 - freed || tex_heap_used() != 0) {
            printf("evict_unpinned freed=%lu hb0=%lu\n", freed, hb0);
            bad++;
        }
        if (tex_pool_check(0) < 0 || (unsigned long)tex_pool_check(0) + tex_ram_used() - tex_heap_used() != pool) bad++;
    }
    while (nch > 0) free(chunks[--nch]);
    printf("texpool heavy=%d frames=%ld fails=%lu heap=%lu bad=%d big_in_pool=%d decodes=%lu\n", heavy, frames,
           tex_fail_count(), tex_heap_alloc_count(), bad, big_heap == 0, tex_decode_count());
    if (big_heap) printf("big texture outside pool at frame %d\n", big_heap - 1);
    return bad || tex_fail_count() || (!heavy && big_heap) ? 1 : 0;
}

/* Купа відмовляє (аудит 2026-12-16, P1.1): текстура, більша за пул (у грі — sprDevolver 1200×768, 3.6 МБ), іде лише
 * в купу. Відмова купи — чесний 0 з tex_use (+1 до tex_fail_count), без пошкодження пулу й обліку; закріплені записи
 * не витісняються; коли купа знову дає — те саме розпакування вдається з правильними пікселями. */
static int run_heap_oom(void) {
    const unsigned long pool = 2048ul * 1024ul;
    unsigned long fail0, afail0;
    long fr;
    int k, ok, ok2, pinned_ok = 1;
    if (tex_init(s_file, s_len, pool) != NTEX) { printf("init failed\n"); return 1; }
    tex_set_pin_from(0);
    for (k = 1; k <= 1 + NMED; k++) tex_use(tex_entry(tex_find(0, k, 0)), 0);   /* закріплені (кадр 0) */
    fail0 = tex_fail_count();
    afail0 = gm_alloc_fail_count();
    g_heap_fail = 1;
    ok = tex_use(tex_entry(tex_find(0, NTEX - 1, 0)), 0);
    g_heap_fail = 0;
    for (k = 1; k <= 1 + NMED; k++) if (!tex_entry(tex_find(0, k, 0))->block || !verify(k)) pinned_ok = 0;
    fr = tex_pool_check(0);
    ok2 = tex_use(tex_entry(tex_find(0, NTEX - 1, 0)), 1) && verify(NTEX - 1);
    printf("texoom ok=%d fails=%lu pinned_ok=%d pool_ok=%d retry_ok=%d afails=%lu\n", ok, tex_fail_count() - fail0, pinned_ok,
           fr >= 0 && (unsigned long)fr + tex_ram_used() - tex_heap_used() == pool, ok2, gm_alloc_fail_count() - afail0);
    return ok || tex_fail_count() - fail0 != 1 || !pinned_ok || fr < 0 || !ok2;
}

/* CT24 (R1.9.6, заставка Devolver): CT32 понад TEX_CT24_MIN з рядком, кратним 16, — кандидат. Непрозора (уся альфа
 * 255) стає CT24 (3 байти на піксель у RAM), tex_texel — ті самі RGBA; з альфою < 255 — назад у CT32 (лічильник
 * купи — одне розпакування); tex_ct24_on = 0 — завжди CT32. Рядок "texct24 opaque=1 fallback=1 off=1 ram=1". */
static unsigned char *ct24_file(unsigned long *len, int w, int h) {
    unsigned long n = (unsigned long)w * h, raw_n = 4ul * n, off = 8 + 24 * 2, k;
    unsigned char *f = malloc(off + 2 * compressBound(raw_n)), *raw = malloc(raw_n);
    int i;
    memcpy(f, "HMP2", 4); wr32(f + 4, 2);
    for (i = 0; i < 2; i++) {
        uLongf zn = compressBound(raw_n);
        unsigned char *h0 = f + 8 + 24 * i;
        for (k = 0; k < n; k++) {
            unsigned v = px_ct32(i + 7, (int)(k % (unsigned)w), (int)(k / (unsigned)w));
            if (i == 0 || k % 997u) v |= 0xFF000000u;   /* №1: альфа < 255 лише в кількох пікселях */
            else v &= 0x7FFFFFFFu;
            wr32(raw + 4 * k, v);
        }
        compress2(f + off, &zn, raw, raw_n, 1);
        memset(h0, 0, 24);
        h0[0] = 0; h0[1] = 0; wr16(h0 + 2, (unsigned)i); wr16(h0 + 4, 0);
        wr16(h0 + 6, (unsigned)w); wr16(h0 + 8, (unsigned)h); wr16(h0 + 10, (unsigned)w);
        wr32(h0 + 12, (unsigned)off); wr32(h0 + 16, (unsigned)zn); wr32(h0 + 20, (unsigned)raw_n);
        off += zn;
    }
    free(raw);
    *len = off;
    return f;
}
static int ct24_pixels_ok(const TexEntry *e, int i, int w, int h) {
    int x, y;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            unsigned long k = (unsigned long)y * w + x;
            unsigned v = px_ct32(i + 7, x, y);
            if (i == 0 || k % 997u) v |= 0xFF000000u; else v &= 0x7FFFFFFFu;
            if (e->fmt != TEX_FMT_CT24) v = (v & 0x00FFFFFFu) | (tex_alpha_from_gs(tex_alpha_to_gs(v >> 24)) << 24);
            if (tex_texel(e, x, y) != v) return 0;
        }
    return 1;
}
static int run_ct24(void) {
    const int w = 1024, h = 640;   /* 2.5 МБ RGBA > TEX_CT24_MIN, рядок кратний 16 */
    unsigned long len, heap0;
    unsigned char *f = ct24_file(&len, w, h);
    TexEntry *e0, *e1;
    int opaque, fallback, off, ram;
    tex_set_pin_from(1L << 30); tex_evict_unpinned(0);   /* купа попередніх перевірок — до повторного tex_init */
    tex_ct24_on = 1;
    if (tex_init(f, len, 1024ul * 1024ul) != 2) { printf("ct24 init failed\n"); return 1; }
    e0 = tex_entry(tex_find(0, 0, 0)); e1 = tex_entry(tex_find(0, 1, 0));
    opaque = e0->fmt == TEX_FMT_CT24 && tex_use(e0, 0) && e0->fmt == TEX_FMT_CT24 && ct24_pixels_ok(e0, 0, w, h);
    ram = tex_ram_used() == (3ul * w * h + 63ul) / 64ul * 64ul;
    heap0 = tex_heap_alloc_count();
    fallback = e1->fmt == TEX_FMT_CT24 && tex_use(e1, 0) && e1->fmt == TEX_FMT_CT32 && ct24_pixels_ok(e1, 1, w, h) &&
               tex_heap_alloc_count() == heap0 + 1;
    tex_set_pin_from(1L << 30); tex_evict_unpinned(0);   /* блоки в купі — звільнити до повторного tex_init */
    tex_ct24_on = 0;
    if (tex_init(f, len, 1024ul * 1024ul) != 2) { printf("ct24 init failed\n"); return 1; }
    e0 = tex_entry(tex_find(0, 0, 0));
    off = e0->fmt == TEX_FMT_CT32 && tex_use(e0, 0) && e0->fmt == TEX_FMT_CT32 && ct24_pixels_ok(e0, 0, w, h);
    tex_set_pin_from(1L << 30); tex_evict_unpinned(0);
    tex_ct24_on = 1;
    printf("texct24 opaque=%d fallback=%d off=%d ram=%d\n", opaque, fallback, off, ram);
    free(f);
    return !(opaque && fallback && off && ram);
}

/* Пул поділено закріпленим (запис автора 2026-12-19, rmHouse5Upstairs): велика текстура вміщується в пул, але не поспіль,
 * а купа відмовляє. Без tex_oom_hook — відмова; з ним (платформа завершила DMA) пул звільняється весь. */
static int g_hook_n;
static int dma_done(void) { g_hook_n++; return 1; }
static int run_split_pool(void) {
    const unsigned long pool = 2048ul * 1024ul;
    int k, without, with, ok;
    long fr;
    tex_set_pin_from(1000000);
    tex_evict_unpinned(0);   /* блок купи попередньої перевірки: tex_init його не звільняє */
    if (tex_init(s_file, s_len, pool) != NTEX) { printf("init failed\n"); return 1; }
    tex_set_pin_from(5);
    g_heap_fail = 1;
    for (k = 1; k < NTEX - 1; k++) tex_use(tex_entry(tex_find(0, k, 0)), 5);   /* усе закріплене поточним кадром */
    without = tex_use(tex_entry(tex_find(0, 0, 0)), 5);
    tex_oom_hook = dma_done;
    with = tex_use(tex_entry(tex_find(0, 0, 0)), 5) && verify(0) && tex_in_pool(tex_entry(tex_find(0, 0, 0)));
    fr = tex_pool_check(0);
    ok = fr >= 0 && (unsigned long)fr + tex_ram_used() - tex_heap_used() == pool;
    tex_oom_hook = 0;
    g_heap_fail = 0;
    printf("texsplit without=%d with=%d hooks=%d pool_ok=%d\n", without, with, g_hook_n, ok);
    return without || !with || g_hook_n != 1 || !ok;
}

int main(void) {
    int r;
    build();
    r = run(0);
    r |= run(1);
    r |= run_heap_oom();
    r |= run_split_pool();
    r |= run_ct24();
    return r;
}
