/*
 * plat_ps2.h — внутрішній інтерфейс PS2-платформи (main_ps2.c ↔ plat_gs.c, pad_ps2.c).
 */
#ifndef HM_PLAT_PS2_H
#define HM_PLAT_PS2_H

#include <tamtypes.h>
#include <gsKit.h>

/* Режим показу порту view (рішення 7.1: вибір гравця). DEVIATION(D-66): на PC порт view 1200×768
 * показується у вікні як є; на PS2 екран 640×448, тож потрібне масштабування. */
enum { PS2_SCREEN_LETTERBOX = 0,   /* рівномірно, усе видно: 1200×768 → 640×410, смуги згори/знизу */
       PS2_SCREEN_CROP = 1,        /* рівномірно за висотою: 1200×768 → 700×448, краї обрізано */
       PS2_SCREEN_ASPECT = 2,      /* letterbox з корекцією пропорції ТВ: на 4:3 — 640×382, на 16:9 — ≈563×448 */
       PS2_SCREEN_SWITCHABLE = 3,  /* режими 0..2 перемикаються під час гри; розтягування не робимо (2026-11-08) */
       /* DEVIATION(D-78): CRT — 640×240 без черезрядковості (240p), піксель світу = рівно 2×1 пікселі кадру, тож
        * регулярні візерунки рівні (на 1.6× — «сходинки»). Видно 320×240 пікселів світу з 399×255: на 4:3 обрізано
        * по 40 / 39 зліва / справа, 7 рядків зверху й 8 знизу (рішення автора 2026-11-20; HUD — рядки 8…32 і
        * 233…255 — потребує адаптації, D-66).
        * Відеорежим інший — вмикається лише під час запуску (gsKit_init_screen скидає GS і буфери кадру). */
       PS2_SCREEN_CRT = 3,
       /* DEVIATION(D-80): ціле 2× — той самий 640×448 (448i), піксель світу = рівно 2×2 пікселі кадру: повний екран
        * без смуг і без «сходинок» нецілого масштабу. Видно 320×224 пікселів світу з 399×255 — обрізано по 40 / 39
        * зліва / справа і 16 / 15 рядків зверху / знизу (порівняння з «обрізанням 1.75×» на CRT — прохання автора
        * 2026-12-18; HUD біля країв — як у D-78). */
       PS2_SCREEN_INT2 = 4,
       PS2_SCREEN_MODES = 5 };
#ifndef HM_SCREEN_DEFAULT
#define HM_SCREEN_DEFAULT PS2_SCREEN_LETTERBOX   /* make CRT=1 → PS2_SCREEN_CRT */
#ifdef _EE
#define HM_SCREEN_INT2_DEFAULT 1   /* консоль: типовий режим — ціле 2× (D-80, рішення автора 2026-12-18); hm_gssim — letterbox */
#endif
#endif
/* Пропорція екрана ТВ для PS2_SCREEN_ASPECT: 0 — 4:3, 1 — 16:9 (налаштування консолі, configGetTvScreenType) */
void plat_gs_set_tv_wide(int wide);

/* Лічильник тактів EE (COP0 Count, 294.912 МГц); на хості — 0 */
static inline unsigned plat_cycles(void) {
#ifdef _EE
    unsigned c;
    __asm__ volatile("mfc0 %0, $9" : "=r"(c));
    return c;
#else
    return 0;
#endif
}

int  plat_gs_init(GSGLOBAL *gs, const unsigned char *tex_file, unsigned long tex_size);
void plat_gs_set_screen_mode(int mode);
int  plat_gs_screen_mode(void);
void plat_gs_saved_mode(void);     /* до plat_gs_video: режим, збережений гравцем (D-90), якщо немає --mode */
int  plat_gs_saved_240p(void);     /* четвертий рядок volume.dat: 0 / 1; -1 — немає (screen_mode.c) */
void plat_gs_video(GSGLOBAL *gs);  /* буфери кадру й відеорежим (gsKit_init_screen) за вибраним режимом */
void plat_gs_black(GSGLOBAL *gs);  /* у чергу: чорне на місці буферів кадру обох режимів (screen_mode.c) */
void plat_gs_screen_sync(void);    /* кінець ітерації головного циклу: гравець змінив роздільність у меню (D-90) */
/* Розмір порту (референсний простір координат порту): view-порт або кімната без views. */
void plat_gs_set_ref(int ref_w, int ref_h);
/* Розмір view 0 у пікселях світу (або кімнати без views) — для CRT-режиму: точний масштаб 2×1 на піксель світу */
void plat_gs_set_world(int view_w, int view_h);

typedef struct {
    unsigned long tris, soft_px, upload_bytes, uploads, vram_evictions, passes, queue_drops, queue_peak, queue_flushes;
    unsigned long draw_cyc;     /* такти EE від plat_frame_begin до plat_frame_end (події Draw + платформа) */
    unsigned long plat_cyc;     /* такти EE лише в plat_draw_* / plat_clear (перетворення, пакети, проходи) */
    unsigned long soft_cyc;     /* з них — малювання в програмні поверхні (растеризатор EE) */
    /* розклад plat_cyc за гілками draw_pv (вимірювання часу кадру): такти й кількість викликів */
    unsigned long ssrc_cyc, rtsrc_cyc, tex_cyc, col_cyc, xform_cyc;
    unsigned long ssrc_n, rtsrc_n, tex_n, col_n;
    unsigned long merge_cyc, merge_n;   /* виклики текстур, приєднані до відкритого пакета (draw_pv: s_pend) */
    unsigned long merge_seg;            /* сегментів (текстур) у відправлених багатотекстурних пакетах */
    unsigned long culled_calls, culled_tris;   /* відсічено як повністю поза scissor */
    unsigned long bind_cyc, batch_cyc, emit_cyc;   /* emit — з batch: gs_draw_batch (пакети GS) */   /* у гілці tex: прив'язка текстури (VRAM, CLUT) і пакети / вершини */
    unsigned long soft_rect_px, soft_tri_calls;   /* пікселі швидкого шляху; виклики трикутного шляху */
    /* лічильники подій EE (perfctr.c, --pcr): приріст PCR0 / PCR1 у фазі малювання й лише в plat_draw_quad / _tex_tris */
    unsigned long draw_pc0, draw_pc1, plat_pc0, plat_pc1;
} PlatGsStats;
void plat_gs_stats(PlatGsStats *out, int reset);
/* screen_refresh поза кадром (R1.8.7): показ заднього буфера (як у кінці кадру) і копія показаного буфера в новий
 * задній (D3DSWAPEFFECT_COPY раннера); ціль малювання відновлюється. */
void plat_gs_present(void);
/* R1.9.1 (б), конвеєр EE / GS: головний цикл — plat_gs_iter_begin(); …; gm_frame(); plat_gs_frame_presented(p);
 * plat_gs_iter_end(). Показ кадру N — на початку малювання N+1 або в iter_end; рівно один vsync на ітерацію. */
void plat_gs_iter_begin(void);
void plat_gs_iter_end(void);
void plat_gs_frame_presented(int presented);
int  plat_gs_kicked_this_iter(void);
/* перед кожним показом — адреса буфера, що з'явиться (hm_gssim: знімки) */
void plat_gs_set_present_hook(void (*fn)(unsigned fb_addr));
int plat_gs_vram_shot(unsigned fb_addr, const char *path);   /* DEBUG, EE: кадр з VRAM у PPM (R1.9.6) */
typedef struct { unsigned gs_acc, gs_max, gs_n, pace_wait; unsigned long busy; } PlatGsPipe;
/* gs_* — такти EE від відправлення кадру до кінця GS (сума / макс / к-сть), busy — показів, коли GS ще малював,
 * pace_wait — такти EE в очікуванні показу (наростаючий підсумок, не скидається) */
void plat_gs_pipe_stats(PlatGsPipe *out, int reset);
unsigned plat_gs_pace_wait_cycles(void);
/* R1.9.1 (а): перед показом — чекати кінця малювання GS (DMA і FINISH). 1 — GS ще малював у момент виклику.
 * gs_cyc — такти EE від відправлення черги до кінця (може бути 0). */
int plat_gs_wait_finish(unsigned *gs_cyc);
unsigned long plat_gs_finish_timeouts(void);
/* Налагоджувальний рядок на екрані (ASCII: цифри, великі літери, . / : -, \n); NULL — вимкнено. Текст має жити
 * до наступного виклику. */
void plat_gs_set_overlay(const char *text);
/* R1.9.1 (б): час GS за категоріями (лише консоль): 0 колір / 1 текстури / 2 програмні поверхні (тайли з передачею)
 * / 3 рендер-цілі як джерело / 4 освітлення (перенесення каналу); кадр серіалізується, поки увімкнено */
/* R1.9.1 (б): кеш тайлів програмних поверхонь у VRAM (слоти — лише понад пул 448i, тобто в CRT-режимі) */
void plat_gs_tile_cache(int on);
int  plat_gs_tile_cache_state(int *slots, unsigned long *hits, unsigned long *uploads);
void plat_gs_gsprof(int on);
void plat_gs_hooks_init(void);   /* gm_poll_hook; інтерфейс біля видимого краю (D-80) */
void plat_gs_px_calls(int on);
extern int plat_gs_abin_off;   /* --abin-off: прохід площини P для пакетів з бінарною альфою не пропускати (порівняння) */
void plat_gs_abin_counts(unsigned long *skips, unsigned long *rebuilds);   /* hm_gssim --px-calls: пікселі кожного виклику (лише хост) */
/* R1.9.1 (б): відправлення черги кадру частинами по kb КБ роботи GS (0 — лише в кінці кадру); лічильник частин */
void plat_gs_part_kick(unsigned kb);
/* Конвеєр кадрів (D-92, plat_gs.c: pace_next): 0 — вимкнено, 1 — у важких сценах (типово), 2 — завжди; stop — перед виходом */
void plat_gs_ahead(int mode);
void plat_gs_ahead_stop(void);
void plat_gs_loop_skip(unsigned t0);   /* час від t0 — не робота гри */
extern void (*plat_gs_flip_hook)(unsigned fb_addr);   /* лише hm_gssim: кожен показаний кадр */
/* Налагодження (R1.9.1): вимкнути оптимізації під час виконання — A/B тим самим ELF (те саме розміщення коду в кеші
 * інструкцій EE). Біт 0 — пропуск тайлів програмної поверхні поза ножицями (draw_soft_surface_gs). */
extern unsigned plat_gs_opt_off;
extern int plat_gs_ff;   /* DEBUG --ff: без показу й vsync до кадру F */
extern unsigned long plat_gs_bgrow;   /* пакет вершин переїхав зі scratchpad у RAM (plat_gs.c: batch_grow) */
/* Розклад однієї події (main_ps2.c --sample-ev): ділянки — подія загалом (заповнює main_ps2.c), plat_draw_tex_tris,
 * перетворення вершин, draw_pv (з відправкою), відправка відкладеного пакета (pend_flush) */
enum { PLAT_FOCUS_EVENT, PLAT_FOCUS_TRIS, PLAT_FOCUS_XFORM, PLAT_FOCUS_DRAWPV, PLAT_FOCUS_FLUSH, PLAT_FOCUS_N };
extern int plat_gs_focus;
void plat_gs_focus_add(int i, unsigned cyc, unsigned pc1);
void plat_gs_focus_take(unsigned long cyc[PLAT_FOCUS_N], unsigned long pc1[PLAT_FOCUS_N], unsigned long n[PLAT_FOCUS_N]);
unsigned long plat_gs_part_kicks(int reset, unsigned long *cyc);
unsigned long plat_gs_endkick_cycles(void);
void plat_gs_poll(void);   /* для gm_poll_hook: відкладене відправлення кінця кадру */   /* такти EE в очікуванні GS при відправленні кадру (з початку роботи) */   /* cyc — такти EE у відправленнях */
int  plat_gs_gsprof_on(void);
unsigned plat_gs_gsprof_take(unsigned out[5]);
unsigned long plat_gs_vram_free(void);
unsigned plat_gs_soft_hash(int *n);
void plat_gs_bench_soft(int reps);
void blit_selftest_print(void);   /* blit_selftest.c: швидкі копії ss_draw_rect проти загального шляху */
void plat_gs_dump_soft(const char *prefix);   /* налагодження: програмні поверхні в PPM (hm_gssim --dump-surf) */   /* налагодження: мікробенчмарк soft_surf (--bench-soft N) */   /* налагодження: хеш програмних поверхонь (--surf-hash) */
extern int plat_gs_soft_all;       /* вимірювання: усі поверхні — програмні */
extern int plat_gs_tc_slots;       /* слотів кешу тайлів (-1 — за режимом екрана; hm_gssim --tc-slots) */
extern int plat_gs_tex_budget_kb;  /* бюджет RAM розпакованих текстур, КБ */

/* Ввід (pad_ps2.c) */
int  pad_ps2_init(void);
void pad_ps2_poll(void);

#endif
