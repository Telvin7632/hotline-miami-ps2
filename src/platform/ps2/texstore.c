/*
 * texstore.c — сховище текстур (див. texstore.h). Портований C: zlib + malloc.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "texstore.h"
#include "alloc_log.h"
#include "hm_tail.h"

#include <malloc.h>   /* memalign: newlib (EE) і glibc (хост) */

int tex_ct24_on = 1;
#ifdef TEX_TEST_ALLOC   /* тести (texstore_check.c): свій розподільник — імітація відмови купи */
void *tex_test_alloc(unsigned long n);
#define TEX_ALLOC(n) tex_test_alloc(n)
#else
#define TEX_ALLOC(n) memalign(64, (n))
#endif
static unsigned long s_fail;   /* невдалих розпакувань (нестача RAM — текстура не малюється) */
unsigned long tex_fail_count(void) { return s_fail; }
int (*tex_oom_hook)(void) HM_BSS_TAIL = 0;

/* Пул розпакованих текстур (R1.9.6). Консоль, запис автора 2026-12-10: Overdose після ~10 рестартів — background0
 * (тайлсет рівня, CT32 896×384, 1 376 256 Б) не розпаковувався навіть з порожнім кешем текстур ("[tex] decode: out
 * of memory (1376256 B, cache 16 KB)"; купа 12.8 МБ зайнято з 19.9 МБ арени): 64-КБ тайли програмних поверхонь, що
 * на кожному рестарті звільняються й виділяються знову, порізали купу на шматки менші за 1.3 МБ — без тайлсету зникла
 * графіка рівня (tex_fail 0 → 2499). Тепер текстури живуть в окремому блоці розміром із бюджет, виділеному на старті:
 * купу ріжуть лише вони самі, а після витіснення незакріплених вільне місце пулу = пул − закріплені.
 * Розміщення: великі блоки (≥ POOL_BIG: background0, кілька спрайтів-світел і тіней) — з верхнього кінця; решта —
 * з нижнього, причому верхню зону розміром із найбільший такий блок (s_reserve) займають, лише коли нижче місця
 * немає. Інакше закріплені дрібні розповзаються вгору й 1.3 МБ суцільних не лишається, хоча вільного досить
 * (texstore_check.c: промах на 60 КБ при 1.8 МБ вільних). Шрифти (до 366 КБ) — «решта»: зверху вони різали б місце
 * тайлсету. Не влізло в пул навіть після витіснення (sprDevolver 3.6 МБ на старті) — купа, як раніше. */
#define POOL_BIG (512ul * 1024ul)
typedef struct { unsigned long off, len; } PoolRange;
static unsigned char *s_pool;
static unsigned long s_pool_size;
static PoolRange *s_free;           /* вільні проміжки пулу за зростанням off, без сусідніх (злиті) */
static int s_nfree, s_free_cap;     /* проміжків щонайбільше «блоків у пулі + 1» ≤ s_ntex + 1 */
static unsigned long s_heap_allocs; /* розпакувань у купу (не влізло в пул) */
static unsigned long s_heap_used;   /* байтів розпакованих записів у купі */
static unsigned long s_reserve;     /* верхня зона для великих: найбільший блок ≥ POOL_BIG, що вміщається в пул */
unsigned long tex_heap_alloc_count(void) { return s_heap_allocs; }
unsigned long tex_heap_used(void) { return s_heap_used; }

static unsigned long block_size(const TexEntry *e);
static int in_pool(const unsigned char *b) { return s_pool && b >= s_pool && b < s_pool + s_pool_size; }
int tex_in_pool(const TexEntry *e) { return e && e->block && in_pool(e->block); }

static unsigned char *pool_alloc(unsigned long need) {
    int k, best = -1;
    unsigned long off;
    if (!s_pool) return 0;
    if (need >= POOL_BIG) {   /* найвищий проміжок, що вміщає — з його кінця */
        for (k = s_nfree - 1; k >= 0; k--) if (s_free[k].len >= need) { best = k; break; }
        if (best < 0) return 0;
        off = s_free[best].off + s_free[best].len - need;
        s_free[best].len -= need;
    } else {                  /* найнижчий — з початку; спершу лише нижче зони великих */
        unsigned long lim = s_pool_size - s_reserve;
        for (k = 0; k < s_nfree && s_free[k].off + need <= lim; k++) if (s_free[k].len >= need) { best = k; break; }
        if (best < 0) for (k = 0; k < s_nfree; k++) if (s_free[k].len >= need) { best = k; break; }
        if (best < 0) return 0;
        off = s_free[best].off;
        s_free[best].off += need;
        s_free[best].len -= need;
    }
    if (!s_free[best].len) {
        memmove(&s_free[best], &s_free[best + 1], sizeof *s_free * (size_t)(s_nfree - best - 1));
        s_nfree--;
    }
    return s_pool + off;
}

static void pool_free(unsigned char *b, unsigned long len) {
    unsigned long off = (unsigned long)(b - s_pool);
    int k = 0, lo, hi;
    while (k < s_nfree && s_free[k].off < off) k++;   /* вставка перед k */
    lo = k > 0 && s_free[k - 1].off + s_free[k - 1].len == off;
    hi = k < s_nfree && off + len == s_free[k].off;
    if (lo && hi) {
        s_free[k - 1].len += len + s_free[k].len;
        memmove(&s_free[k], &s_free[k + 1], sizeof *s_free * (size_t)(s_nfree - k - 1));
        s_nfree--;
    } else if (lo) s_free[k - 1].len += len;
    else if (hi) { s_free[k].off = off; s_free[k].len += len; }
    else {
        memmove(&s_free[k + 1], &s_free[k], sizeof *s_free * (size_t)(s_nfree - k));
        s_free[k].off = off;
        s_free[k].len = len;
        s_nfree++;
    }
}

/* Перевірка для тестів: проміжки впорядковані, не злипаються, у межах пулу; повертає вільні байти або -1. */
long tex_pool_check(int *nranges) {
    unsigned long sum = 0;
    int k;
    if (nranges) *nranges = s_nfree;
    for (k = 0; k < s_nfree; k++) {
        if (!s_free[k].len || s_free[k].off + s_free[k].len > s_pool_size) return -1;
        if (k > 0 && s_free[k - 1].off + s_free[k - 1].len >= s_free[k].off) return -1;
        sum += s_free[k].len;
    }
    return (long)sum;
}
unsigned long tex_pool_size(void) { return s_pool_size; }

static const unsigned char *s_file;
static TexEntry *s_tex;
static int s_ntex;
static int *s_lookup;
static int s_lookup_cap, s_lookup_shift;
static int s_lru_head = -1, s_lru_tail = -1;   /* head — найсвіжіший */
static unsigned long s_budget, s_used, s_peak, s_decodes, s_evicts;
static long s_pin_from;

void tex_set_pin_from(long frame) { s_pin_from = frame; }

static const unsigned char *(*s_rest)(unsigned long at, unsigned long n) HM_BSS_TAIL = 0;
static unsigned long s_split HM_BSS_TAIL = ~0ul;
HM_TAIL void tex_set_rest(unsigned long split, const unsigned char *(*rest)(unsigned long at, unsigned long n)) { s_rest = rest; s_split = split; }
static HM_TAIL const unsigned char *tex_stream(const TexEntry *e) {
    return e->offset < s_split ? s_file + e->offset : s_rest(e->offset - s_split, e->zsize);
}

static unsigned rd16(const unsigned char *p) { return (unsigned)p[0] | ((unsigned)p[1] << 8); }
static unsigned rd32(const unsigned char *p) { return rd16(p) | (rd16(p + 2) << 16); }
static unsigned key_of(int kind, int index, int frame) { return ((unsigned)kind << 28) ^ ((unsigned)index << 12) ^ (unsigned)frame; }
/* Фібоначчієве хешування — старші біти добутку. Молодші біти (як було) залежать лише від молодших бітів
 * ключа, тобто від номера кадру (index << 12): усі кадри 0 лягали в один кластер, пошук ставав лінійним
 * (tex_find — 5.4 % часу EE у туторіалі за семплювальним профілем). */
static unsigned slot_of(int kind, int index, int frame) { return (key_of(kind, index, frame) * 2654435761u) >> s_lookup_shift; }

/* пам'ять останнього tex_find (див. tex_find) */
static int s_last_kind = -999, s_last_index, s_last_frame, s_last_i;
int tex_init(const unsigned char *file, unsigned long size, unsigned long ram_budget) {
    int k;
    s_last_kind = -999;
    if (!file || size < 8 || memcmp(file, "HMP2", 4) != 0) return -1;
    s_file = file;
    free(s_tex); free(s_lookup);   /* повторний виклик (тести) */
    s_tex = 0; s_lookup = 0;
    s_ntex = (int)rd32(file + 4);
    if (s_ntex <= 0 || s_ntex > 0x100000 || 8ul + 24ul * (unsigned long)s_ntex > size) return -1;   /* 0 → зсув 32 у slot_of */
    s_tex = (TexEntry *)calloc((size_t)s_ntex, sizeof(TexEntry));
    for (s_lookup_cap = 1, s_lookup_shift = 32; s_lookup_cap < s_ntex * 2; s_lookup_cap <<= 1) s_lookup_shift--;
    s_lookup = (int *)malloc(sizeof(int) * (size_t)s_lookup_cap);
    if (!s_tex || !s_lookup) {
        gm_alloc_fail("texture table", (unsigned long)s_ntex * sizeof(TexEntry) + (unsigned long)s_lookup_cap * sizeof(int));
        return -1;
    }
    for (k = 0; k < s_lookup_cap; k++) s_lookup[k] = -1;
    for (k = 0; k < s_ntex; k++) {
        const unsigned char *p = file + 8 + 24 * k;
        TexEntry *e = &s_tex[k];
        unsigned h;
        e->kind = p[0]; e->fmt = p[1];
        e->index = (unsigned short)rd16(p + 2); e->frame = (unsigned short)rd16(p + 4);
        e->w = (unsigned short)rd16(p + 6); e->h = (unsigned short)rd16(p + 8); e->stride = (unsigned short)rd16(p + 10);
        e->offset = rd32(p + 12); e->zsize = rd32(p + 16); e->rawsize = rd32(p + 20);
        e->last_frame = -1000;
        e->lru_prev = e->lru_next = -1;
        if ((unsigned long)e->offset + e->zsize > size || e->offset > size || !e->w || !e->h || e->stride < e->w) return -1;
        if (tex_ct24_on && e->fmt == TEX_FMT_CT32 && 4ul * e->stride * e->h > TEX_CT24_MIN && !(e->stride & 15u) &&
            e->rawsize == 4ul * e->stride * e->h)
            e->fmt = TEX_FMT_CT24;   /* кандидат; непрозорість перевіряє розпакування (tex_use) */
        h = slot_of(e->kind, e->index, e->frame);
        while (s_lookup[h] >= 0) h = (h + 1) & (unsigned)(s_lookup_cap - 1);
        s_lookup[h] = k;
    }
    s_budget = ram_budget;
    s_used = s_peak = s_decodes = s_evicts = s_heap_allocs = s_heap_used = 0;
    free(s_pool); free(s_free);
    s_pool = 0; s_free = 0; s_nfree = 0; s_pool_size = 0;
    s_free_cap = s_ntex + 1;
    s_free = (PoolRange *)malloc(sizeof *s_free * (size_t)s_free_cap);
    if (s_free && ram_budget >= 64) {
        s_pool_size = ram_budget & ~63ul;
        s_pool = (unsigned char *)TEX_ALLOC(s_pool_size);
    }
    if (s_pool) { s_free[0].off = 0; s_free[0].len = s_pool_size; s_nfree = 1; }
    else {
        if (ram_budget >= 64) gm_alloc_fail(s_free ? "texture pool" : "texture pool ranges",
                                            s_free ? s_pool_size : (unsigned long)s_free_cap * sizeof *s_free);
        s_pool_size = 0;
    }   /* без пулу — лише купа, як до R1.9.6 */
    s_reserve = 0;
    for (k = 0; k < s_ntex; k++) {
        unsigned long b = block_size(&s_tex[k]);
        if (b >= POOL_BIG && b <= s_pool_size && b > s_reserve) s_reserve = b;
    }
    s_lru_head = s_lru_tail = -1;
    return s_ntex;
}

/* Останній результат tex_find (R1.9.1, метро: objSolid Draw — тінь і стіна тим самим спрайтом і кадром; plat_tex_size,
 * а для видимого — ще й draw_pv шукають той самий запис). Таблицю s_lookup будує лише tex_init, тож результат для
 * тих самих (kind, index, frame) не змінюється; tex_init скидає пам'ять. */
int tex_find(int kind, int index, int frame) {
    unsigned h;
    int r = -1;
    if (kind == s_last_kind && index == s_last_index && frame == s_last_frame) return s_last_i;
    if (!s_lookup) return -1;
    h = slot_of(kind, index, frame);
    while (s_lookup[h] >= 0) {
        const TexEntry *e = &s_tex[s_lookup[h]];
        if (e->kind == kind && e->index == index && e->frame == frame) { r = s_lookup[h]; break; }
        h = (h + 1) & (unsigned)(s_lookup_cap - 1);
    }
    s_last_kind = kind; s_last_index = index; s_last_frame = frame; s_last_i = r;
    return r;
}

TexEntry *tex_entry(int i) { return (i >= 0 && i < s_ntex) ? &s_tex[i] : 0; }

static void lru_unlink(int i) {
    TexEntry *e = &s_tex[i];
    if (e->lru_prev >= 0) s_tex[e->lru_prev].lru_next = e->lru_next; else if (s_lru_head == i) s_lru_head = e->lru_next;
    if (e->lru_next >= 0) s_tex[e->lru_next].lru_prev = e->lru_prev; else if (s_lru_tail == i) s_lru_tail = e->lru_prev;
    e->lru_prev = e->lru_next = -1;
}
static void lru_push_front(int i) {
    TexEntry *e = &s_tex[i];
    e->lru_prev = -1;
    e->lru_next = s_lru_head;
    if (s_lru_head >= 0) s_tex[s_lru_head].lru_prev = i;
    s_lru_head = i;
    if (s_lru_tail < 0) s_lru_tail = i;
}

static unsigned long block_size(const TexEntry *e) {
    unsigned long px = (unsigned long)e->stride * e->h * (e->fmt == TEX_FMT_T8 ? 1u : e->fmt == TEX_FMT_CT24 ? 3u : 4u);
    px = (px + 63) & ~63ul;
    return px + (e->fmt == TEX_FMT_T8 ? 2048ul : 0ul);
}

static void evict(int i) {
    TexEntry *e = &s_tex[i];
    lru_unlink(i);
    if (in_pool(e->block)) pool_free(e->block, block_size(e)); else { free(e->block); s_heap_used -= block_size(e); }
    s_used -= block_size(e);
    e->block = e->pixels = 0;
    e->clut = e->gs_clut = 0;
    s_evicts++;
}

void (*tex_color_hook)(int kind, int index, unsigned *px, unsigned long n) HM_BSS_TAIL;
HM_TAIL void tex_evict_all(void) { while (s_lru_tail >= 0) evict(s_lru_tail); }

/* Для програмних поверхонь (нестача купи): звільняє лише записи в купі — витіснення з пулу купі не допомагає. */
unsigned long tex_evict_unpinned(unsigned long target_bytes) {
    unsigned long freed = 0;
    int i = s_lru_tail;
    while (i >= 0 && s_tex[i].last_frame < s_pin_from) {
        int prev = s_tex[i].lru_prev;
        if (!in_pool(s_tex[i].block)) {
            freed += block_size(&s_tex[i]);
            evict(i);
            if (target_bytes && freed >= target_bytes) break;
        }
        i = prev;
    }
    return freed;
}

void tex_make_gs_clut(const unsigned *clut, unsigned *gs_clut) {
    int i;
    for (i = 0; i < 256; i++) {
        int j = i;
        unsigned c = clut[i];
        if ((i & 0x18) == 0x08) j = i + 8;          /* 8..15 → 16..23 */
        else if ((i & 0x18) == 0x10) j = i - 8;     /* 16..23 → 8..15 */
        gs_clut[j] = (c & 0x00FFFFFFu) | (tex_alpha_to_gs(c >> 24) << 24);
    }
}

/* zlib-потік без перевірки adler32 (inflate сирого deflate після 2-байтного заголовка): ті самі байти, що й
 * uncompress. Дані вбудовані в ELF з pack_data.py — контрольна сума тут нічого не захищає, а коштувала ~8 %
 * кадру входу в кімнату на EE (розпакування background0). 1 — успіх, рівно dlen байтів. */
static int inflate_exact(unsigned char *dst, unsigned long dlen, const unsigned char *src, unsigned long slen) {
    z_stream z;
    int r;
    if (slen < 2 || (src[0] & 0x0Fu) != 8u || (src[1] & 0x20u)) return 0;   /* CM = deflate, без FDICT */
    memset(&z, 0, sizeof z);
    z.next_in = (Bytef *)(src + 2); z.avail_in = (uInt)(slen - 2);
    z.next_out = dst; z.avail_out = (uInt)dlen;
    if (inflateInit2(&z, -MAX_WBITS) != Z_OK) return 0;
    r = inflate(&z, Z_FINISH);
    inflateEnd(&z);
    return r == Z_STREAM_END && z.total_out == dlen;
}

/* CT24: потік RGBA (n пікселів) — у dst по 3 байти RGB. 1 — успіх; 0 — пошкоджений потік; -1 — є альфа < 255
 * (запис лишається CT32). Буфер 4 КБ на стеку: піксель може розірватися між порціями inflate — хвіст переноситься. */
static int inflate_ct24(unsigned char *dst, unsigned long n, const unsigned char *src, unsigned long slen) {
    z_stream z;
    unsigned char buf[4096];
    unsigned long done = 0;
    unsigned rem = 0;
    int r, res = 1;
    if (slen < 2 || (src[0] & 0x0Fu) != 8u || (src[1] & 0x20u)) return 0;
    memset(&z, 0, sizeof z);
    z.next_in = (Bytef *)(src + 2); z.avail_in = (uInt)(slen - 2);
    if (inflateInit2(&z, -MAX_WBITS) != Z_OK) return 0;
    do {
        unsigned got, k;
        z.next_out = buf + rem; z.avail_out = (uInt)(sizeof buf - rem);
        r = inflate(&z, Z_NO_FLUSH);
        if (r != Z_OK && r != Z_STREAM_END) { res = 0; break; }
        got = rem + (unsigned)(sizeof buf - rem - z.avail_out);
        for (k = 0; k + 4 <= got; k += 4) {
            if (buf[k + 3] != 255u) { res = -1; break; }
            if (done >= n) { res = 0; break; }
            dst[3 * done] = buf[k]; dst[3 * done + 1] = buf[k + 1]; dst[3 * done + 2] = buf[k + 2];
            done++;
        }
        if (res != 1) break;
        rem = got - k;
        if (rem) memmove(buf, buf + k, rem);
        if (r != Z_STREAM_END && got == 0 && z.avail_in == 0) { res = 0; break; }
    } while (r != Z_STREAM_END);
    inflateEnd(&z);
    if (res == 1 && (done != n || rem)) res = 0;
    return res;
}

/* Те саме для T8: перші n0 байтів потоку (CLUT) — у dst0, решта (рівно n1 індексів) — у dst1; без проміжного буфера
 * розміром із текстуру (до 366 КБ у купі на кожне розпакування). */
static int inflate_split(unsigned char *dst0, unsigned long n0, unsigned char *dst1, unsigned long n1,
                         const unsigned char *src, unsigned long slen) {
    z_stream z;
    int r;
    if (slen < 2 || (src[0] & 0x0Fu) != 8u || (src[1] & 0x20u)) return 0;
    memset(&z, 0, sizeof z);
    z.next_in = (Bytef *)(src + 2); z.avail_in = (uInt)(slen - 2);
    z.next_out = dst0; z.avail_out = (uInt)n0;
    if (inflateInit2(&z, -MAX_WBITS) != Z_OK) return 0;
    r = inflate(&z, Z_SYNC_FLUSH);
    if ((r == Z_OK || r == Z_BUF_ERROR) && z.avail_out == 0) {
        z.next_out = dst1; z.avail_out = (uInt)n1;
        r = inflate(&z, Z_FINISH);
    } else r = Z_DATA_ERROR;
    inflateEnd(&z);
    return r == Z_STREAM_END && z.total_out == n0 + n1;
}

/* Найстаріший незакріплений запис (з хвоста LRU); keep_big — пропускати великі в пулі. -1 — немає. */
static int evictable(int keep_big) {
    int i;
    for (i = s_lru_tail; i >= 0 && s_tex[i].last_frame < s_pin_from; i = s_tex[i].lru_prev)
        if (!keep_big || !in_pool(s_tex[i].block) || block_size(&s_tex[i]) < POOL_BIG) return i;
    return -1;
}

static void pool_miss_report(unsigned long need) {   /* що заважає (перші 20 разів) */
    static int said;
    unsigned long fr = 0, big = 0, pinned = 0;
    int k;
    if (said >= 20) return;
    said++;
    for (k = 0; k < s_nfree; k++) { fr += s_free[k].len; if (s_free[k].len > big) big = s_free[k].len; }
    for (k = s_lru_head; k >= 0; k = s_tex[k].lru_next)
        if (s_tex[k].last_frame >= s_pin_from && in_pool(s_tex[k].block)) pinned += block_size(&s_tex[k]);
    printf("[tex] pool miss %lu B: free %lu KB in %d ranges (largest %lu KB), pinned in pool %lu KB\n", need,
           fr / 1024ul, s_nfree, big / 1024ul, pinned / 1024ul);
}

/* Блок для розпакування. Великий (≥ POOL_BIG): пул з витісненням будь-яких незакріплених, інакше купа. Менший: пул
 * з витісненням лише менших; не влізло — купа (дрібному блоку місце в купі знайти легко); лише тоді витіснення
 * великих. Інакше середній блок, що не знайшов суцільного місця серед закріплених дрібних, витісняв тайлсет і займав
 * його зону — а наступного кадру тайлсет уже не мав куди лягти (texstore_check.c, кадр 2661). */
/* Останній засіб (tex_oom_hook, texstore.h), інакше — журнал відмови. Окремо від tex_use: той — гарячий, його розмір закріплено */
static HM_TAIL unsigned char *pool_after_dma(unsigned long need) {
    long pin = s_pin_from;
    unsigned char *b = 0;
    int i;
    if (s_pool && need <= s_pool_size && tex_oom_hook && tex_oom_hook()) {
        s_pin_from = s_lru_head >= 0 ? s_tex[s_lru_head].last_frame + 1 : pin;   /* DMA завершено — витіснити можна все */
        while (!(b = pool_alloc(need)) && (i = evictable(0)) >= 0) evict(i);
        s_pin_from = pin;
    }
    return b;
}
static void pool_miss_report(unsigned long need);
/* Промах пулу. Великий — не в купу: тайлсет рівня лежав би там весь рівень (1.3 МБ ≈ 20 тайлів підлоги) при вільному пулі */
static HM_TAIL unsigned char *pool_miss(unsigned long need) {
    pool_miss_report(need);
    return need >= POOL_BIG ? pool_after_dma(need) : 0;
}
static HM_TAIL unsigned char *alloc_after_dma(unsigned long need) {
    unsigned char *b = pool_after_dma(need);
    if (b) return b;
    gm_alloc_fail("texture decode", need);
    if (!s_fail++) printf("[tex] decode: out of memory (%lu B, cache %lu KB)\n", need, s_used / 1024ul);
    return 0;
}
static unsigned char *alloc_block(unsigned long need) {
    int big = need >= POOL_BIG, i;
    unsigned char *b = pool_alloc(need);
    if (s_pool && need <= s_pool_size)
        while (!b && (i = evictable(!big)) >= 0) { evict(i); b = pool_alloc(need); }
    if (b) return b;
    if (s_pool && need <= s_pool_size && (b = pool_miss(need)) != 0) return b;
    b = (unsigned char *)TEX_ALLOC(need);
    if (!b && s_pool && need <= s_pool_size && !big) {   /* купа не дала: тепер і великі */
        while (!b && (i = evictable(0)) >= 0) { evict(i); b = pool_alloc(need); }
        if (b) return b;
    }
    /* бракує купи (фрагментована): витіснити незакріплені купові записи з хвоста LRU і повторити. Записи пулу купі
     * не звільняють ні байта (аудит 2026-12-16, P1.1 п.2). Страховка: зараз незакріплених записів пулу тут уже немає —
     * їх вичищають цикли evictable(0) вище, а для need > пулу — бюджетне витіснення в tex_use */
    for (i = s_lru_tail; !b && i >= 0 && s_tex[i].last_frame < s_pin_from;) {
        int prev = s_tex[i].lru_prev;
        if (!in_pool(s_tex[i].block)) {
            evict(i);
            b = (unsigned char *)TEX_ALLOC(need);
        }
        i = prev;
    }
    if (b) s_heap_allocs++;
    return b;
}

static void free_block(unsigned char *b, unsigned long len) {
    if (in_pool(b)) pool_free(b, len); else free(b);
}

int tex_use(TexEntry *e, long frame) {
    int i = (int)(e - s_tex);
    if (e->block) {
        e->last_frame = frame;
        if (s_lru_head != i) { lru_unlink(i); lru_push_front(i); }
        return 1;
    }
    {
        unsigned long need = block_size(e);
        const unsigned char *src = tex_stream(e);
        unsigned char *raw;
        if (!src) return 0;
        /* витіснення з хвоста LRU, крім закріплених (їх ще може читати DMA) */
        while (s_used + need > s_budget && s_lru_tail >= 0 && s_tex[s_lru_tail].last_frame < s_pin_from) evict(s_lru_tail);
        e->block = alloc_block(need);
        if (!e->block && !(e->block = alloc_after_dma(need))) return 0;
        if (e->fmt == TEX_FMT_T8) {
            unsigned long px = ((unsigned long)e->stride * e->h + 63) & ~63ul;
            unsigned char clut_raw[1024];
            int k;
            e->pixels = e->block;
            e->clut = (unsigned *)(e->block + px);
            e->gs_clut = (unsigned *)(e->block + px + 1024);
            if (e->rawsize != 1024u + (unsigned long)e->stride * e->h ||
                !inflate_split(clut_raw, 1024, e->pixels, (unsigned long)e->stride * e->h, src, e->zsize)) {
                free_block(e->block, need); e->block = 0; e->pixels = 0; e->clut = 0; e->gs_clut = 0; return 0;
            }
            for (k = 0; k < 256; k++) e->clut[k] = rd32(clut_raw + 4 * k);
            if (tex_color_hook) tex_color_hook(e->kind, e->index, e->clut, 256ul);
            tex_make_gs_clut(e->clut, e->gs_clut);
        } else if (e->fmt == TEX_FMT_CT24) {
            int r = inflate_ct24(e->block, (unsigned long)e->stride * e->h, src, e->zsize);
            if (r <= 0) {
                /* невдала спроба CT24 — не розпакування: лічильник купи (tex_heap_alloc_count) як без неї */
                if (r < 0 && !in_pool(e->block)) s_heap_allocs--;
                free_block(e->block, need); e->block = 0; e->pixels = 0;
                if (r < 0) { e->fmt = TEX_FMT_CT32; return tex_use(e, frame); }   /* не непрозора — звичайний CT32 */
                return 0;
            }
            e->pixels = e->block;
        } else {
            unsigned long k, n = (unsigned long)e->stride * e->h;
            raw = e->block;
            unsigned char a2gs[256];
            if (e->rawsize != 4ul * n || !inflate_exact(raw, e->rawsize, src, e->zsize)) {
                free_block(e->block, need); e->block = 0; e->pixels = 0; return 0;
            }
            for (k = 0; k < 256; k++) a2gs[k] = (unsigned char)tex_alpha_to_gs((unsigned)k);   /* та сама функція */
            for (k = 0; k < n; k++) raw[4 * k + 3] = a2gs[raw[4 * k + 3]];
            if (tex_color_hook) tex_color_hook(e->kind, e->index, (unsigned *)(void *)raw, n);
            e->pixels = raw;
        }
        s_used += need;
        if (!in_pool(e->block)) s_heap_used += need;
        if (s_used > s_peak) s_peak = s_used;
        s_decodes++;
        e->last_frame = frame;
        lru_push_front(i);
        return 1;
    }
}

unsigned tex_texel(const TexEntry *e, int x, int y) {
    if (x < 0) x = 0; else if (x >= e->w) x = e->w - 1;
    if (y < 0) y = 0; else if (y >= e->h) y = e->h - 1;
    if (e->fmt == TEX_FMT_T8) return e->clut[e->pixels[(unsigned)y * e->stride + (unsigned)x]];
    if (e->fmt == TEX_FMT_CT24) {
        const unsigned char *p = e->pixels + 3u * ((unsigned)y * e->stride + (unsigned)x);
        return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | (255u << 24);
    }
    {
        const unsigned char *p = e->pixels + 4u * ((unsigned)y * e->stride + (unsigned)x);
        return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | (tex_alpha_from_gs(p[3]) << 24);
    }
}

int tex_opaque_bbox(TexEntry *e, int *u0, int *u1, int *v0, int *v1) {
    if (e->obb_ok == 0) {
        int x, y, a0 = e->w, a1 = -1, b0 = e->h, b1 = -1;
        if (e->fmt != TEX_FMT_T8 || !e->pixels) return -1;
        for (y = 0; y < e->h; y++) {
            const unsigned char *r = e->pixels + (unsigned)y * e->stride;
            for (x = 0; x < e->w; x++)
                if (e->clut[r[x]] >> 24) {
                    if (x < a0) a0 = x;
                    if (x > a1) a1 = x;
                    if (y < b0) b0 = y;
                    b1 = y;
                }
        }
        if (a1 < 0) e->obb_ok = 2;
        else { e->obb[0] = (unsigned short)a0; e->obb[1] = (unsigned short)a1; e->obb[2] = (unsigned short)b0; e->obb[3] = (unsigned short)b1; e->obb_ok = 1; }
    }
    if (e->obb_ok == 2) return 0;
    *u0 = e->obb[0]; *u1 = e->obb[1]; *v0 = e->obb[2]; *v1 = e->obb[3];
    return 1;
}

unsigned long tex_ram_used(void) { return s_used; }
unsigned long tex_ram_peak(void) { return s_peak; }
unsigned long tex_decode_count(void) { return s_decodes; }
unsigned long tex_evict_count(void) { return s_evicts; }   /* не викликається, але без неї 63 гарячі функції зсуваються на 0x10 (аудит 2026-12-21) */
