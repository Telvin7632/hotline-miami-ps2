/*
 * texstore.h — сховище текстур гри для PS2 (портований C: компілюється й на хості для тестів).
 *
 * Джерело — build/game/textures_ps2.bin (tools/gmlc/pack_data.py: pack_textures_ps2), формат "HMP2":
 * T8 (CLUT 256×RGBA + індекси) або CT32. Записи розпаковуються (zlib) на вимогу в RAM-кеш
 * з LRU-витісненням у межах бюджету; кеш живе в окремому пулі розміром із бюджет (R1.9.6, texstore.c), купа — запас. Запис, використаний у поточному кадрі, не витісняється:
 * GS-передачі в черзі gsKit посилаються на пам'ять EE (DMA REF) до кінця кадру.
 *
 * Альфа в RAM:
 *  - T8: CLUT зі справжньою 8-бітною альфою (clut) + копія для GS (gs_clut: CSM1-свізл, 0x80 = 1.0);
 *  - CT32: пікселі одразу в шкалі GS (0x80 = 1.0); tex_texel() повертає їх у шкалі 0..255
 *    (округлення: 1 біт точності альфи втрачається, лише 16 великих текстур) — [?R4].
 */
#ifndef HM_TEXSTORE_H
#define HM_TEXSTORE_H

enum { TEX_FMT_CT32 = 0, TEX_FMT_T8 = 1, TEX_FMT_CT24 = 2 };
/* CT24 (R1.9.6, заставка Devolver): у файлі — CT32, але для надвеликої (RGBA > TEX_CT24_MIN байтів, рядок кратний
 * 16 пікселям) tex_init позначає запис CT24: у RAM — 3 байти RGB на піксель, альфа 255 (у шкалі GS 0x80 — регістр
 * TEXA.TA0, plat_gs.c). Якщо під час розпакування трапиться альфа < 255 — назавжди назад у CT32 (той самий вигляд).
 * tex_ct24_on = 0 (--opt-off 536870912) — завжди CT32. */
#define TEX_CT24_MIN (2ul * 1024ul * 1024ul)
extern int tex_ct24_on;

typedef struct TexEntry {
    unsigned char kind, fmt;
    unsigned short index, frame, w, h, stride;
    unsigned offset, zsize, rawsize;
    /* стан RAM-кешу */
    unsigned char *pixels;      /* T8: індекси stride×h; CT32: RGBA stride×h (альфа GS); CT24: RGB stride×h */
    unsigned *clut;             /* T8: 256 × 0xAABBGGRR, справжня альфа */
    unsigned *gs_clut;          /* T8: CLUT для GS (свізл CSM1, альфа 0..0x80) */
    unsigned char *block;       /* виділений блок (pixels + clut + gs_clut) */
    long last_frame;
    int lru_prev, lru_next;
    void *plat;                 /* дані платформи (слот VRAM) */
    /* bbox текселів з альфою > 0 (T8; дані незмінні — рахується раз, переживає витіснення пікселів):
     * obb_ok 0 — ще не обчислено, 1 — є, 2 — уся текстура прозора */
    unsigned short obb[4];      /* u0, u1, v0, v1 (включно) */
    unsigned char obb_ok;
} TexEntry;

/* Розбір textures_ps2.bin, що лежить у пам'яті (не копіюється). Повертає кількість записів або -1. */
int tex_init(const unsigned char *file, unsigned long size, unsigned long ram_budget);
/* Файл частинами (R9): байти від split дає rest(зсув від split, довжина) — чекає, доки вони прочитаються; 0 — їх не буде. Викликати до tex_init;
 * size там — повного файла. Без цього виклику весь файл — за однією адресою. */
void tex_set_rest(unsigned long split, const unsigned char *(*rest)(unsigned long at, unsigned long n));
unsigned long tex_fail_count(void);   /* невдалих розпакувань (нестача RAM) */
int tex_find(int kind, int index, int frame);          /* індекс запису або -1 */
TexEntry *tex_entry(int i);
/* Гарантує розпаковані пікселі; позначає використання в кадрі frame. 0 — помилка.
 * Витісняються лише записи з last_frame < tex_pin_from (DMA тих кадрів уже завершено). */
int tex_use(TexEntry *e, long frame);
/* Кольори щойно розпакованого запису (палітра T8 або пікселі CT32; CT24 — лише заставка, не проходить); 0 — без змін */
extern void (*tex_color_hook)(int kind, int index, unsigned *px, unsigned long n);
void tex_evict_all(void);   /* усе розпаковане — геть; платформа вже дочекалась кінця DMA */
void tex_set_pin_from(long frame);
/* Платформа завершує DMA всього відправленого й дописаного (1 — зроблено): тоді жоден блок пулу вже не читається, і його
 * можна звільнити весь. Потрібно, коли закріплений уламок ділить пул навпіл, а купа теж не дає місця: запис автора
 * 2026-12-19, вхід у rmHouse5Upstairs — вільно 2042 КБ, але найбільший шматок 1053 КБ через 5 КБ закріпленого, тайлсет
 * 1344 КБ не розпакувався (1503 відмови за кадр), і рівень лишився без підлоги. */
extern int (*tex_oom_hook)(void);
unsigned long tex_evict_unpinned(unsigned long target_bytes);
/* Справжній RGBA (0xAABBGGRR, альфа 0..255) текселя з обмеженням координат (clamp). */
unsigned tex_texel(const TexEntry *e, int x, int y);
/* bbox непрозорих текселів (T8, пікселі розпаковано): 1 — є (u0..u1, v0..v1 включно), 0 — уся прозора, -1 — невідомо */
int tex_opaque_bbox(TexEntry *e, int *u0, int *u1, int *v0, int *v1);

/* Статистика */
unsigned long tex_ram_used(void);
unsigned long tex_ram_peak(void);
unsigned long tex_decode_count(void);
unsigned long tex_evict_count(void);
unsigned long tex_heap_alloc_count(void);   /* розпакувань у купу (не влізло в пул, R1.9.6) */
unsigned long tex_heap_used(void);          /* байтів розпакованих записів у купі */
int tex_in_pool(const TexEntry *e);
unsigned long tex_pool_size(void);
long tex_pool_check(int *nranges);          /* тести: вільні байти пулу або -1 (порушено впорядкування / злиття) */

/* Свізл CLUT для CSM1 (обмін 8..15 ↔ 16..23 у кожній групі з 32) і шкала альфи GS. */
void tex_make_gs_clut(const unsigned *clut, unsigned *gs_clut);
/* x / 255 без ділення (div на EE повільний): точно для 0 ≤ x ≤ 65534 (перевірено перебором) */
static inline unsigned tex_div255(unsigned x) { return (x + 1u + (x >> 8)) >> 8; }
static inline unsigned tex_alpha_to_gs(unsigned a) { return tex_div255(a * 128u + 127u); }
static inline unsigned tex_alpha_from_gs(unsigned a) { return a >= 128u ? 255u : (a * 255u + 64u) / 128u; }

#endif
