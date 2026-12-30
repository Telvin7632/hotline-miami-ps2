/*
 * soft_surf.h — програмні поверхні GM для PS2 (D-60). Портований C.
 *
 * Поверхня має логічний розмір, який задає гра (lw×lh), а зберігається з масштабом scale ≤ 1
 * (DEVIATION D-60: для поверхонь room×3 — 2/3 від оригіналу). Сховище — тайли SS_TILE×SS_TILE
 * у RAM; тайл без пікселів «однорідний» (колір fill) і пам'яті не займає (draw_clear, порожні зони).
 *
 * Формат пікселя: 0xAABBGGRR, RGB 0..255, альфа в шкалі GS (0x80 = 1.0) — тайл без перетворень
 * іде в GS як текстура CT32. Змішування рахується в шкалі 0..255 (див. ss_draw_tris).
 *
 * Малювання — растеризатор трикутників на EE: правило покриття — центр пікселя (x+0.5, y+0.5)
 * з правилом «верх-ліво», як у OpenGL-еталоні PC-збірки; вибірка текстури — найближчий тексель.
 */
#ifndef HM_SOFT_SURF_H
#define HM_SOFT_SURF_H

#include "hm_tail.h"

#define SS_TILE_SHIFT 7
#define SS_TILE (1 << SS_TILE_SHIFT)

typedef struct {
    unsigned *px;       /* SS_TILE*SS_TILE пікселів або NULL (однорідний) */
    unsigned fill;      /* колір однорідного тайла */
    unsigned gen;       /* лічильник змін (для кешу VRAM) */
    unsigned sync_gen;  /* gen, на якому px востаннє скинуто з кешу EE (SyncDCache); sync_ok = 1 — дійсне */
    unsigned char sync_ok;
    unsigned char packed;   /* 1 — вміст стиснено (ss_pack_cold): px = 0, fill = 0xFF000000 | номер запису */
    long dma_frame;     /* кадр останнього вживання px: запис або DMA (холодні тайли — ss_pack_cold) */
    unsigned dma_batch; /* номер пакета черги (ss_queue_kicked), у якому px поставлено в DMA */
    void *plat;         /* слот VRAM платформи */
} SSTile;

typedef struct SoftSurf {
    int lw, lh;         /* логічний розмір (GM) */
    float scale;        /* масштаб сховища */
    int sw, sh;         /* розмір сховища в пікселях */
    int tx, ty;         /* тайлів по осях */
    SSTile *tiles;
    struct SoftSurf *next;   /* усі живі поверхні (ss_compact) */
    int fx;             /* зменшене сховище й швидке змішування (soft_fx.c, D-93): 1 — вибірка на екран найближча, 2 — білінійна */
    int fx_y0, fx_y1;   /* fx: рядки сховища, які справді потрібні (решту закривають чорні смуги) */
} SoftSurf;

unsigned *ss_tile_writable(SSTile *t);   /* пікселі тайла для запису або 0 (soft_fx.c) */

/* Вершина растеризатора: x, y — пікселі сховища; u, v — у текселях джерела; колір і альфа 0..1. */
typedef struct {
    float x, y, u, v;
    float r, g, b, a;
} SSVert;

/* Джерело текстури: fetch(x, y) повертає 0xAABBGGRR зі справжньою альфою (0..255), з clamp.
 * Тексель = (floor(u*uscale), floor(v*uscale)). */
typedef struct SSampler {
    unsigned (*fetch)(const struct SSampler *s, int x, int y);
    const void *src;
    float uscale;
    int kind;   /* для швидкого шляху: 0 — лише fetch, 1 — src це SoftSurf, 2 — src це TexEntry (texstore.h) */
} SSampler;

/* Стан змішування: фактори GM (1 zero … 11 src_alpha_sat), туман (колір 0xBBGGRR). */
typedef struct {
    int src, dst;
    int fog;
    unsigned fog_color;
} SSBlend;

SoftSurf *ss_create(int lw, int lh, float scale);
void ss_free(SoftSurf *s);
/* Раз на кадр, після ss_frame: переносить один найнижчий тайл у вільне місце вище (ram_split.h), якщо DMA його не читає.
 * Вміст той самий, міняється лише адреса. 1 — перенесено. */
int ss_compact(void);
/* Нестача RAM (автор, `play14`: у rmHouse4Middle лишилось 10 КБ — знімок підлоги не створився, і після повернення на поверх підлоги не
 * було). Тайл, якого не вживали idle кадрів, стискається без втрат (pxlz) у купу — туди, де 64 КБ поспіль уже немає. 1 — стиснено.
 * Розпаковується, щойно знадобиться: ss_tile_unpack (0 — немає пам'яті). */
int ss_pack_cold(long idle);
int ss_pack_for_heap(void);   /* те саме для тайлів, не вжитих у цьому кадрі, але з malloc (ra_brk_hook): копія — лише у сторінку */
int ss_tile_unpack(SSTile *t);
void ss_pack_stats(unsigned *n, unsigned *kb, unsigned long *packs, unsigned long *unpacks);
/* draw_clear_alpha: колір 0xBBGGRR, альфа 0..1 */
void ss_clear(SoftSurf *s, unsigned color, float alpha);
/* Трикутники (n кратне 3). tex == NULL — без текстури. clip — {x0, y0, x1, y1} у пікселях сховища (x1, y1 не включно). */
void ss_draw_tris(SoftSurf *s, const SSVert *v, int n, const SSampler *tex, const SSBlend *b, const int clip[4]);
void ss_draw_lines(SoftSurf *s, const SSVert *v, int n, const SSBlend *b, const int clip[4]);
/* Швидкий шлях: осе-вирівняний прямокутник з кутами a (x0, y0, u0, v0) і b (x1, y1, u1, v1), u лінійне
 * за x, v — за y, колір і альфа сталі (з a). Покриття й змішування — як у ss_draw_tris для тих самих
 * двох трикутників (центр пікселя, ліва й верхня межі включно). */
void ss_draw_rect(SoftSurf *s, const SSVert *a, const SSVert *b, const SSampler *tex, const SSBlend *bl, const int clip[4]);
/* Пікселі сховища (для вибірки з поверхні й тестів): справжня альфа 0..255 */
unsigned ss_pixel(const SoftSurf *s, int x, int y);
SSTile *ss_tile(SoftSurf *s, int tx, int ty);
/* Вибірка з поверхні як з текстури (u, v — логічні пікселі) */
void ss_sampler(const SoftSurf *s, SSampler *out);

/* Знімок поверхні (sprite_create_from_surface, D-65): копія всіх тайлів, неоднорідні — стиснені без втрат
 * pxlz (рішення автора 7.8 (б)). Малювання — вибіркою kind 0 з розпакуванням тайлів на вимогу (кеш на кілька тайлів), без
 * тимчасової поверхні розміром зі знімок. colorkey — прапорець transparent GM 7.0 (раннер 0x48c70c): пікселі з
 * RGB лівого нижнього пікселя (логічний (0, lh−1)) отримують альфу 0. */
typedef struct SSSnap SSSnap;
SSSnap *ss_snap_create(const SoftSurf *s, int colorkey);   /* 0 — немає пам'яті */
void ss_snap_free(SSSnap *p);
void ss_snap_size(const SSSnap *p, int *lw, int *lh);
void ss_snap_sampler(SSSnap *p, SSampler *out);             /* kind 0, uscale — масштаб сховища */
SoftSurf *ss_snap_expand(const SSSnap *p);
int ss_snap_draw_same(SoftSurf *s, const SSSnap *p);                  /* налагодження: повна поверхня (еталон точності) */
unsigned long ss_snap_bytes(const SSSnap *p);
unsigned long ss_snap_total_bytes(void);                    /* усі живі знімки (журнал) */
unsigned long ss_snap_cache_bytes(void);                    /* R1.9.3: їхній розпакований кеш тайлів (SNAP_CACHE на знімок) */
unsigned long ss_snap_count(void);
unsigned long ss_snap_cache_peak(void);                     /* піки з початку гри */
unsigned long ss_snap_count_peak(void);

/* Кадр: буфери тайлів, які ще читає DMA попереднього кадру, звільняються тут (виклик — після
 * завершення DMA). Запис у тайл із dma_frame == frame спершу копіює буфер. */
void ss_frame(long frame);
void ss_frame_busy(long frame, unsigned batch);   /* DMA ще читає пакет batch і пізніші */
unsigned ss_batch(void);
void ss_mark_dma(SSTile *t);
/* Платформа: черга з усіма поставленими досі завантаженнями виконана (gsKit_queue_exec) — далі нові пакети.
 * Тайл з уже виконаного пакета можна писати на місці після ss_dma_wait_hook (кінець DMA), без копії 64 КБ. */
void ss_queue_kicked(void);
extern void (*ss_dma_wait_hook)(void);
/* DMA черги ще йде (1) / завершено (0). Якщо гачок є і DMA ще йде — тайл копіюється замість очікування (R1.9.1). */
extern int (*ss_dma_busy_hook)(void);
extern unsigned (*ss_clock)(void);
unsigned long ss_dma_wait_cycles(void);   /* такти в ss_dma_wait_hook з тайлів (запис у тайл з черги DMA) */
unsigned long ss_dma_wait_count(void);

/* Замінити пікселі, що дорівнюють шуканим (gm_platform.h: plat_surface_recolor); кімната — у 3 рази менша за логічний розмір */
void ss_recolor(SoftSurf *s, void (*fn)(int x, int y, int w, int h, unsigned *from, unsigned *to));
unsigned ss_hash(const SoftSurf *s, unsigned h);   /* налагодження: FNV-1a вмісту (--surf-hash) */
unsigned long ss_ram_used(void);
unsigned long ss_ram_peak(void);
unsigned long ss_pixels_drawn(void);
unsigned long ss_pixels_fast(void);   /* з них — цілочисельний швидкий шлях */

unsigned long ss_alloc_failures(void);   /* невдалих виділень тайлів */
extern int (*ss_oom_hook)(void);
int  ss_deferred_count(void);            /* буферів, відкладених до кінця DMA кадру */
void ss_free_deferred(void);             /* звільнити їх (лише коли DMA черги кадру завершено) */         /* нестача RAM для тайла: платформа звільняє (1 — повторити) */
#endif
