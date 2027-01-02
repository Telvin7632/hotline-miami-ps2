/*
 * main_ps2.c — новий рушій на PS2 (R1.7): транспільований код гри + рантайм GM (src/gm) + gsKit.
 *
 * Екран 640×448 NTSC 60 Гц (480i, як legacy), CT24 з подвійною буферизацією.
 * Журнал (printf → tty IOP → лог PCSX2; лише ASCII — кирилицю консоль відкидає): кожні 60 кадрів — час логіки+малювання на EE, статистика GS,
 * пам'ять текстур і поверхонь. Числа — цілі (docs/ARCHITECTURE.md, розділ 4: жодного %f).
 *
 * Збірка: make -f Makefile.ps2 (потрібні build/game/: make -f Makefile.pc gen).
 */
#include <tamtypes.h>
#include <kernel.h>
#include <osd_config.h>
#include <gsKit.h>
#include <dmaKit.h>
#include <malloc.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gm_platform.h"
#include "rt.h"
#include "gm_typed.h"
#include "hm_tail.h"
#include "plat_ps2.h"
#include "snd_ps2.h"
#include "boot_dev.h"
#include "mc_save.h"
#include "soft_surf.h"
#include "texstore.h"
#include <delaythread.h>
#include "path_core.h"
#include "alloc_log.h"
#include "script_input.h"
#include "debug_carry.h"
#include "debug_objlog.h"
#include "sampler.h"
#include "perfctr.h"
#ifdef HM_DEBUG
#include "input_record.h"
#endif
#ifdef HM_DEBUG
#endif

extern const unsigned char hm_textures_bin[], hm_textures_bin_end[];
#ifdef HM_EXT_ART   /* решта текстур — art.bin (data.S, res_load.c) */
#include "res_load.h"
#include "lang.h"
#define TEX_SIZE ((unsigned long)hm_art_info.split + hm_art_info.lang[ART_LANGS])
#else
#define TEX_SIZE ((unsigned long)(hm_textures_bin_end - hm_textures_bin))
#endif
extern const unsigned char hm_masks_bin[], hm_masks_bin_end[];
const unsigned char *gm_masks;
const unsigned char *gm_masks_z;

/* Лічильник тактів EE (COP0 Count, 294.912 МГц) */
static inline u32 cycles(void) {
    u32 c;
    __asm__ volatile("mfc0 %0, $9" : "=r"(c));
    return c;
}
#define EE_HZ 294912000u
#ifdef HM_DEBUG
static unsigned us_of(u32 c) { return (unsigned)((u64)c * 1000ull / 294912ull); }
#endif
#ifdef HM_DEBUG
/* Пік стека головного потоку (аудит 2026-12-16, P0.5: кадри до 59 КБ при _stack_size 128 КБ з linkfile PS2SDK).
 * crt0 PS2SDK (_stack = -1) кладе стек під кінець RAM: [0x02000000 - _stack_size, 0x02000000). На старті вільна
 * частина нижче поточного sp заповнюється шаблоном; пік — найнижче затерте слово. Якщо sp поза цим діапазоном —
 * вимір вимкнено (рядок [ps2] stack off). */
extern char _stack_size[];
#define STK_TOP 0x02000000u
#define STK_PAT 0x5AC3A55Cu
static u32 s_stk_lo, s_stk_hi;   /* зафарбовано [lo, hi) */
static __attribute__((noinline)) void stack_paint(void) {
    u32 sp, size = (u32)_stack_size, *w;
    __asm__ volatile("move %0, $sp" : "=r"(sp));
    if (size == 0 || size > 0x01000000u || sp > STK_TOP || sp < STK_TOP - size) {
        printf("[ps2] stack off sp=0x%08x size=%u\n", (unsigned)sp, (unsigned)size);
        return;
    }
    s_stk_lo = STK_TOP - size + 64u;
    s_stk_hi = (sp - 1024u) & ~15u;   /* запас під кадр самої функції та викликів printf */
    for (w = (u32 *)s_stk_lo; (u32)w < s_stk_hi; w++) *w = STK_PAT;
    printf("[ps2] stack size_kb=%u sp=0x%08x painted_kb=%u\n", (unsigned)(size / 1024u), (unsigned)sp,
           (unsigned)((s_stk_hi - s_stk_lo) / 1024u));
}
/* байтів стека використано на піку (від STK_TOP); 0 — вимір вимкнено */
static u32 stack_peak(void) {
    const u32 *w;
    if (!s_stk_hi) return 0;
    for (w = (const u32 *)s_stk_lo; (u32)w < s_stk_hi && *w == STK_PAT; w++) {}
    return STK_TOP - (u32)w;
}
static unsigned prof_clock(void) { return cycles(); }
#ifdef HM_DEBUG
/* --prof-pcr N: годинник профайлера подій — лічильник подій EE PCR N (perfctr.c; події задає --pcr), одиниця рядків
 * [prof] — події на кадр, а не мкс (лічильники скидаються перед gm_frame; приріст усередині кадру коректний) */
static unsigned prof_pcr0(void) { unsigned a, b; perf_read(&a, &b); return a; }
static unsigned prof_pcr1(void) { unsigned a, b; perf_read(&a, &b); return b; }
static unsigned cnt_of(u32 c) { return (unsigned)c; }
/* --sample-ev ОБ'ЄКТ,ТИП: семплювання лише всередині цієї події у кадрах --sample F0-F1 */
static int s_samp_armed;
static unsigned s_focus_t0, s_focus_p1;
static void samp_focus(int on) {
    unsigned a, b;
    sampler_set(on && s_samp_armed);
    perf_read(&a, &b);
    if (on) { s_focus_t0 = cycles(); s_focus_p1 = b; plat_gs_focus = 1; }
    else { plat_gs_focus = 0; plat_gs_focus_add(PLAT_FOCUS_EVENT, cycles() - s_focus_t0, b - s_focus_p1); }
}
#endif
#endif

/* ---- screen_refresh / sleep (R1.8.7, docs/GM7_RUNNER.md, розділ 10) ---- */
static GSGLOBAL *s_gs_main;
static long s_refresh_n;
static u32 s_refresh_t0;
/* screen_refresh поза кадром: показ так само, як у кінці кадру (gsKit_sync_flip), вміст буфера зберігається */
#ifdef HM_DEBUG
extern int gm_draw_stats_on;                                     /* draw.c: --draw-stats */
extern unsigned gm_draw_stats_kind[4], gm_draw_stats_spr[4096];
/* --vshot F:файл (R1.9.6): знімок кадру F з VRAM консолі (plat_gs_vram_shot) у хуку показу — GS уже домалював */
static long s_vs_f[4], s_vs_drawn = -1;
static char s_vs_path[4][96];
static int s_vs_n;
/* --vshots F0-F1/КРОК:префікс (до 4 серій) — серія кадрів F0, F0+КРОК, … ≤ F1 у файли префікс<кадр>.ppm (менше аргументів, ніж
 * окремі --vshot: PS2Link передає ≤ 15) */
static long s_vss_f0[4], s_vss_f1[4], s_vss_step[4];
static char s_vss_prefix[4][80];
static int s_vss_n;
/* --ff разом зі знімками: біля кожного знімка кадри показуються (без показу хук не викликається), далі — знову перемотування */
static HM_TAIL int vshot_near(long f) {
    int k;
    for (k = 0; k < s_vs_n; k++) if (s_vs_f[k] >= f - 3 && s_vs_f[k] <= f + 4) return 1;
    for (k = 0; k < s_vss_n; k++)
        if (f + 4 >= s_vss_f0[k] && f - 3 <= s_vss_f1[k] && (f + 4 - s_vss_f0[k]) % s_vss_step[k] <= 7) return 1;
    return 0;
}
static void vshot_hook(unsigned fb_addr) {
    int k;
    for (k = 0; k < s_vs_n; k++)
        if (s_vs_f[k] == s_vs_drawn) { plat_gs_vram_shot(fb_addr, s_vs_path[k]); s_vs_f[k] = -1; }
    for (k = 0; k < s_vss_n; k++)
        if (s_vs_drawn >= s_vss_f0[k] && s_vs_drawn <= s_vss_f1[k] && (s_vs_drawn - s_vss_f0[k]) % s_vss_step[k] == 0) {
            char path[112];
            snprintf(path, sizeof path, "%.79s%ld.ppm", s_vss_prefix[k], s_vs_drawn);
            plat_gs_vram_shot(fb_addr, path);
        }
    {   /* маркер для tools/run_ps2link.sh --until: більше знімків не буде */
        static int done;
        int left = 0;
        for (k = 0; k < s_vs_n; k++) if (s_vs_f[k] > s_vs_drawn) left = 1;
        for (k = 0; k < s_vss_n; k++) if (s_vss_f1[k] > s_vs_drawn) left = 1;
        if (!left && !done) { done = 1; printf("[shot] all done f=%ld\n", s_vs_drawn); }
    }
}
#endif
static void ps2_present(void) {
    snd_ps2_flush();     /* цикли «малювання; sleep; screen_refresh» усередині однієї події: звуки — одразу */
    plat_gs_present();   /* кінець GS (R1.9.1 (а)), vsync, перемикання, копія буфера */
    if (s_refresh_n++ == 0) s_refresh_t0 = cycles();
#ifdef HM_DEBUG
    if (s_refresh_n == 1 || s_refresh_n % 20 == 0)
        printf("[ps2] refresh n=%ld us=%u f=%ld\n", s_refresh_n, us_of(cycles() - s_refresh_t0), gm_state.frame);
#endif
}
/* DEVIATION(D-77): на PS2 кадр з'являється лише на vsync, і показ screen_refresh чекає його (як gsKit_sync_flip
 * у кінці кадру), а раннер GM 7.0 показує одразу (синхронізацію в HM не ввімкнено). Тож у циклі коду гри
 * «малювання; sleep(t); screen_refresh()» (scrShowDate, objDateRewind: t = 1000/60 мс) останній неповний
 * кадр очікування поглинає vsync наступного показу: sleep чекає t − період vsync (точно, за лічильником тактів EE),
 * і ітерація триває ≈ t, а не t + кадр. sleep без наступного показу (objBandCredits перед game_end) коротший
 * на один кадр. */
#define VSYNC_US_NTSC 16683   /* 1 / 59.94 Гц (gs->Mode = GS_MODE_NTSC, D-76) */
static void ps2_sleep(long us) {
    long rest = us - VSYNC_US_NTSC;
    snd_ps2_flush();
    while (rest > 0) {   /* шматками ≤ 1 с: COP0 Count 32-бітний (переповнення за 14.5 с) */
        long part = rest > 1000000L ? 1000000L : rest;
        u32 t0 = cycles(), need = (u32)((u64)part * 294912ull / 1000ull);
        while ((u32)(cycles() - t0) < need) { }
        rest -= part;
    }
}

#ifdef HM_DEBUG
/* Самоперевірка FPU EE (R1.9.1, відгук автора 2026-11-20: на консолі сума комбо на екрані рахунку — «5400.00», у
 * PCSX2 — ні). За GML значення ціле (лише +1 і добутки цілих), string() — як у раннері GM 7.0 (0x552d30: ціле лише
 * при точній рівності Round(x) = x). Гіпотеза: MUL.S / ADD.S заліза дають похибку в останньому біті навіть там,
 * де точний результат представний у float; PCSX2 за замовчуванням цього не емулює. Перевірка: добутки й суми
 * цілих (точний результат < 2^24) порівнюються з точним значенням; кількість розбіжностей — у журналі й на екрані. */
static unsigned s_fpu_mul_bad, s_fpu_add_bad, s_fpu_n;
static float s_fpu_ex_a, s_fpu_ex_b, s_fpu_ex_p;
static void fpu_selftest(void) {
    volatile float va, vb;
    unsigned i, j;
    for (i = 1; i <= 4096; i++)
        for (j = 1; j <= 4096; j += 3) {
            float a, b, p, s;
            unsigned long exact = (unsigned long)i * j;
            va = (float)(int)i; vb = (float)(int)j;
            a = va; b = vb;
            p = a * b;
            s = a + b;
            s_fpu_n++;
            if (exact < (1ul << 24) && p != (float)(int)exact) {
                if (!s_fpu_mul_bad) { s_fpu_ex_a = a; s_fpu_ex_b = b; s_fpu_ex_p = p; }
                s_fpu_mul_bad++;
            }
            if (s != (float)(int)(i + j)) s_fpu_add_bad++;
        }
    printf("[ps2] fpu_selftest n=%u mul_bad=%u add_bad=%u first=%d*%d->%d.%06d\n", s_fpu_n, s_fpu_mul_bad, s_fpu_add_bad,
           (int)s_fpu_ex_a, (int)s_fpu_ex_b, (int)s_fpu_ex_p, (int)((s_fpu_ex_p - (float)(int)s_fpu_ex_p) * 1000000.0f));
}
#endif

#ifdef HM_DEBUG
/* Швидкі шляхи типізованих функцій (R1.9.2) проти повних на справжньому FPU EE: merge_color і lengthdir_x з таблицею cos —
 * ті самі біти. Аргументи — як у плитки танцполу (objDanceFloor). На ПК — tools/gmlc/tests/test_typeinfer.py. */
gm_real gm_merge_color_full(gm_real k1, gm_real k2, gm_real a);   /* draw.c */
static void typed_selftest(void) {
    static const float mul[6] = {1.0f, 9.0f, 0.2f, 12.0f, 30.0f, 7.0f};
    unsigned k, x = 0x2545F491u, mbad = 0, lbad = 0;
    for (k = 0; k < 200000u; k++) {
        union { float f; unsigned u; } p, q;
        float a, d, len;
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        a = (float)(int)(x >> 8) * (1.0f / 16777216.0f);
        if (!(k & 15u)) a = (float)(int)(k >> 4 & 256u ? 256u : k >> 4 & 255u) * (1.0f / 256.0f);
        p.f = gmn_merge_color((float)(int)(x & 0xFFFFFFu), (float)(int)((x * 0x9E3779B1u) >> 8), a);
        q.f = gm_merge_color_full((float)(int)(x & 0xFFFFFFu), (float)(int)((x * 0x9E3779B1u) >> 8), a);
        mbad += p.u != q.u;
        d = gmn_mul((float)(int)(k / 600u) + (float)(int)(k % 18u) * 8.0f, mul[k % 6u]);
        len = k & 1u ? 0.5f : a;
        p.f = gmn_lengthdir_x(len, d);
        q.f = gmn_mulf(len, cosf(gm_deg2rad_dir(d)));
        if (GM_RUN7) q.f = gmn_fudge(q.f);
        lbad += p.u != q.u;
    }
    printf("[ps2] typed_selftest n=%u merge_bad=%u lengthdir_bad=%u\n", k, mbad, lbad);
}
/* кінець round_selftest: виклик того самого розміру, що й колишній printf, — main і код за ним не зсуваються */
static HM_TAIL void round_report(const char *fmt, unsigned n, unsigned bad, unsigned first_bits) {
    printf(fmt, n, bad, first_bits);
    typed_selftest();
}
#endif

#ifdef HM_DEBUG
/* gm_round_int (rt.h, цілі операції над бітами) = (int)gm_round на справжньому FPU EE (DEVIATION(D-70): округлення до нуля, без
 * денормалізованих): півцілі k/2 для |k| ≤ 2^20 і сусіди ±1 ulp, а також псевдовипадкові біти з |r| < 2^30. На ПК —
 * повний перебір (tools/gmlc/tests/test_round_exact.py). */
static void round_selftest(void) {
    unsigned n = 0, bad = 0, x = 0x9E3779B9u, k;
    int first_bits = 0;
    for (k = 0; k < 2u * 1048576u + 1u; k++) {
        volatile float h = (float)((int)k - 1048576) * 0.5f;
        union { float f; unsigned u; } v[3];
        int i;
        v[0].f = h; v[1].f = h; v[2].f = h;
        v[1].u += 1u; v[2].u -= 1u;
        for (i = 0; i < 3; i++) {
            if (((v[i].u >> 23) & 0xFFu) >= 157u) continue;
            n++;
            if (gm_round_int(v[i].f) != (int)gm_round(v[i].f)) { if (!bad) first_bits = (int)v[i].u; bad++; }
        }
    }
    for (k = 0; k < 400000u; k++) {
        union { float f; unsigned u; } v;
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        v.u = x;
        if (((v.u >> 23) & 0xFFu) >= 157u) v.u &= ~(0x40u << 23);   /* |r| < 2^30 */
        n++;
        if (gm_round_int(v.f) != (int)gm_round(v.f)) { if (!bad) first_bits = (int)v.u; bad++; }
    }
    round_report("[ps2] round_selftest n=%u bad=%u first_bits=%08x\n", n, bad, (unsigned)first_bits);
}
#endif

static void music_log(const char *op, const char *file, int id) {
    if (!strcmp(op, "play")) printf("[ps2] music play #%d %s\n", id, file);
}

/* game_restart (gm_restart_seed_fn): як System.Randomize раннера — від COP0 Count; DEBUG з ключами запуску — те саме
 * фіксоване зерно, що на старті; запис / відтворення — рядок R (input_record.c) */
static int s_fixed_seed;
static unsigned restart_seed(void) {
    unsigned s = s_fixed_seed ? gm_init_seed : cycles();
#ifdef HM_DEBUG
    s = ir_restart_seed(s);
#endif
    return s;
}

/* Кінець гри (EXIT GAME → титри → game_end). Програма завершується, і консоль повертається до браузера, як ПК-версія — на робочий стіл. Через PS2Link
 * (host:) — лишаємось на останньому кадрі: вихід обірвав би зв'язок із ПК, і PS2Link довелося б запускати з консолі заново. Після рядка
 * «quit done» консоль повертає у PS2Link tools/run_ps2link.sh. --quit-exit — справжній вихід і з host: (перевірка). */
#ifdef HM_DEBUG
static int s_quit_exit HM_BSS_TAIL = 0;
static HM_TAIL void hash_print(long f) {
    unsigned t0 = cycles();
    printf("[ps2] shash f=%ld h=%08x\n", f, gm_state_hash());
    plat_gs_loop_skip(t0);
}
#endif
static HM_TAIL void flip_wait(void) { gsKit_sync_flip(s_gs_main); }
static HM_TAIL void quit(GSGLOBAL *gs, const char *self) {
    int k;
#ifdef HM_DEBUG
    ir_close();   /* останні кадри запису (скидається раз на 60) */
#endif
    plat_gs_ahead_stop();   /* останній кадр — на екрані, далі показ — звичайним gsKit_sync_flip */
    for (k = 0; k < 30; k++) { snd_ps2_flush(); gsKit_sync_flip(gs); }   /* sound_stop, bgm_Close — до модуля IOP */
    mc_save_finish(flip_wait);
#ifdef HM_DEBUG
    printf("[ps2] quit done\n");
    if (s_quit_exit) self = 0;
#endif
    while (self && !strncmp(self, "host", 4)) gsKit_sync_flip(gs);
    Exit(0);
}

int main(int argc, char **argv) {
    GSGLOBAL *gs;
    long last_room = -1;
    int nacc = 0;
#ifdef HM_DEBUG
    u32 acc_frame = 0, max_frame = 0;
    /* R1.9.1: час GS (від відправлення черги до FINISH), показів при зайнятому GS, початок вікна (FPS) */
    u32 win_t0 = cycles();
    unsigned long endk0 = 0;   /* plat_gs_endkick_cycles на початку вікна */
    unsigned long swait0 = 0;   /* ss_dma_wait_cycles на початку вікна: очікування DMA тайлів (мкс / кадр у журналі) */
    static char overlay[240];
    int overlay_on = 1;
#endif
    /* stderr — рядковий з вирівняним буфером. Через PS2Link (запис у tty через fio) з невирівняного на 16 буфера
     * доходить лише «голова» до межі 16 байтів, решта губиться: небуферизований stderr друкував `[gm] ERROR (frame `
     * без решти рядка, буфер за адресою …8 — 8 байтів. Перевірено тестовою програмою на консолі 2026-11-21. */
    static char stderr_buf[512] __attribute__((aligned(64)));
    setvbuf(stderr, stderr_buf, _IOLBF, sizeof stderr_buf);
#ifdef HM_DEBUG
    stack_paint();
#endif
    gm_pad_layout = GM_LAYOUT_PS;   /* DEVIATION(D-71): типова розкладка — як у версіях PlayStation (рішення автора) */
    /* Зерно генератора — як System.Randomize раннера на старті гри (0x5405dc): від таймера (тут — COP0 Count EE).
     * DEBUG: з будь-якими ключами запуску — 0, як hm_gssim / hm_headless (звірки кадрів), або --seed N. */
    unsigned seed = cycles();
    int use_card = 1;   /* D-91; DEBUG з ключами запуску — лише з --mc: запис вводу й звірки починаються з відомого збереження */
#ifdef HM_DEBUG
    if (argc > 1) seed = 0, use_card = 0;
    /* налагодження (аргументи з PCSX2 -gameargs): --goto F:кімната, --autoA N (натискати × кожні N кадрів),
     * --mode M (режим екрана), --hold F (після кадру F логіка й малювання зупиняються — для порівняння знімків
     * з hm_gssim того самого кадру), --prof (профіль подій/скриптів кожні 60 кадрів), --sample F0-F1
     * (семплювальний профіль EE, зводиться tools/ps2_prof.py) — для автоматичних запусків tools/run_pcsx2.sh */
    long ds_from = -1, ds_to = -1, ff_to = -1;
    long goto_f[4] = { -1, -1, -1, -1 }, hold_f = -1, samp_from = -1, samp_to = -1, nsh = 0, sh_r[8][2], hash_every = 0;
    long pxc_f = -1;   /* --px-calls F */
    long quiet_f0 = -1, quiet_f1 = -1;   /* --quiet F0-F1 (кратні 60): без журналу, як у release; наприкінці — рядок [ps2] quiet */
    u64 q_ee = 0, q_win = 0;
    u32 q_max = 0;
    int quiet = 0;
    long restart_f[4] = { -1, -1, -1, -1 };   /* --restart-at F (до 4): game_restart у кадрі F, як у hm_headless (R1.9.4, D-72) */
    int ngoto = 0, nrestart = 0;
    unsigned slow_us = 0;
    int bench_soft = 0;
    unsigned pcr_e0 = 0, pcr_e1 = 0, pcr_acc0 = 0, pcr_acc1 = 0;
    int pcr_set = 0, pcr_cal = 0, prof_cnt = 0;   /* prof_cnt: рядки [prof] у подіях лічильника, не в мкс */
    const char *gset[8];
    int ngset = 0;
    char goto_room[4][64] = { "", "", "", "" };   /* --goto F:кімната (до 4; --gset — на першому) */
    int autoA = 0, a;
    {   /* буфер аргументів crt0 ps2sdk — 256 байтів на всі аргументи разом: довший рядок -gameargs затирає .bss */
        unsigned total = 0;
        for (a = 0; a < argc; a++) total += (unsigned)strlen(argv[a]) + 1u;
        if (total > 256u) printf("[ps2] ERROR args_bytes=%u limit=256 bss_corrupted=1 use=--scenario\n", total);
        if (argc >= 16) printf("[ps2] ERROR argc=%d: PS2Link passes at most 16 argv entries, the rest may be lost\n", argc);
        printf("[ps2] argc=%d bytes=%u:", argc, total);   /* що саме дійшло від PS2Link / PCSX2 */
        for (a = 1; a < argc; a++) printf(" %s", argv[a]);
        printf("\n");
    }
    for (a = 1; a < argc; a++) {
        if (!strcmp(argv[a], "--autoA") && a + 1 < argc) autoA = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--mode") && a + 1 < argc) plat_gs_set_screen_mode(atoi(argv[++a]));
        else if (!strcmp(argv[a], "--hold") && a + 1 < argc) hold_f = atol(argv[++a]);
        else if (!strcmp(argv[a], "--slow") && a + 1 < argc) slow_us = (unsigned)atoi(argv[++a]);   /* кадри довші за N мкс: рядки [ps2] slow */
        else if (!strcmp(argv[a], "--quit-exit")) s_quit_exit = 1;
        else if (!strcmp(argv[a], "--quiet") && a + 1 < argc) sscanf(argv[++a], "%ld-%ld", &quiet_f0, &quiet_f1);
        else if (!strcmp(argv[a], "--lang") && a + 1 < argc) a++;   /* si_lang */
        else if (!strcmp(argv[a], "--prof")) gm_prof_clock = prof_clock;
        else if (!strcmp(argv[a], "--sample-ev") && a + 1 < argc) {
            char nm[64];
            int ty = -1, o;
            if (sscanf(argv[++a], "%63[^,],%d", nm, &ty) == 2) {
                for (o = 0; o < gm_object_count; o++)
                    if (gm_objects[o].name && !strcmp(gm_objects[o].name, nm)) { gm_ev_focus_owner = o; gm_ev_focus_type = ty; break; }
                if (gm_ev_focus_owner < 0) printf("[ps2] ERROR sample-ev: no object %s\n", nm);
                else { gm_ev_focus_hook = samp_focus; printf("[ps2] sample-ev %s owner=%d type=%d\n", nm, gm_ev_focus_owner, ty); }
            } else printf("[ps2] ERROR sample-ev: bad argument %s\n", argv[a]);
        }
        else if (!strcmp(argv[a], "--prof-pcr") && a + 1 < argc) { gm_prof_clock = atoi(argv[++a]) ? prof_pcr1 : prof_pcr0; prof_cnt = 1; }   /* профіль подій і скриптів GML: рядки [prof] */
        else if (!strcmp(argv[a], "--ff") && a + 1 < argc) { ff_to = atol(argv[++a]); plat_gs_ff = ff_to > 0; }   /* перемотування до кадру F */
        else if (!strcmp(argv[a], "--draw-stats") && a + 1 < argc) {   /* F0-F1: рядки [ps2] draw-stats (вимикає раннє відсікання draw.c) */
            if (sscanf(argv[++a], "%ld-%ld", &ds_from, &ds_to) != 2) ds_from = ds_to = -1;
        }
        else if (!strcmp(argv[a], "--sample-hz") && a + 1 < argc) sampler_set_hz((unsigned)atoi(argv[++a]));   /* перед --sample */
        else if (!strcmp(argv[a], "--sample") && a + 1 < argc) {   /* семплювальний профіль кадрів F0-F1: рядки [samp] */
            if (sscanf(argv[++a], "%ld-%ld", &samp_from, &samp_to) == 2) sampler_init();
        }
        else if (!strcmp(argv[a], "--ram-hold") && a + 1 < argc) {   /* забрати N КБ купи на весь запуск: нестача RAM, як після довгої гри */
            unsigned long n = (unsigned long)atol(argv[++a]) * 1024ul;
            static void *volatile hold HM_BSS_TAIL = 0;   /* volatile: невживаний malloc GCC викидає зовсім */
            hold = malloc(n);
            printf("[ps2] ram-hold %lu KB: %s\n", n / 1024ul, hold ? "ok" : "failed");
        }
        else if (!strcmp(argv[a], "--bench-soft") && a + 1 < argc) bench_soft = atoi(argv[++a]);   /* мікробенчмарк soft_surf (з профілем) */
        else if (!strcmp(argv[a], "--surf-hash") && a + 1 < argc) {   /* хеш програмних поверхонь після кадрів F0-F1: рядки [ps2] surfhash */
            const char *q = argv[++a];   /* діапазони через кому: F0-F1,F2-F3 (до 8) */
            while (nsh < 8 && sscanf(q, "%ld-%ld", &sh_r[nsh][0], &sh_r[nsh][1]) == 2) {
                nsh++;
                q = strchr(q, ',');
                if (!q) break;
                q++;
            }
        }
        else if (!strcmp(argv[a], "--layout") && a + 1 < argc) gm_pad_layout = !strcmp(argv[++a], "exe") ? GM_LAYOUT_EXE : GM_LAYOUT_PS;
        else if (!strcmp(argv[a], "--gc-stress")) gm_str_gc_stress = 1;   /* збирання рядків щокадру: вартість у фазі room профілю */
        else if (!strcmp(argv[a], "--scenario") && a + 1 < argc) {   /* вбудований сценарій tools/scenarios/ІМ'Я.txt */
            extern const char hm_scn_tutorial_combat[], hm_scn_tutorial_combat_end[];
            extern const char hm_scn_metro_kill[], hm_scn_metro_kill_end[], hm_scn_metro_death[], hm_scn_metro_death_end[];
            extern const char hm_scn_metro_kill_ps[], hm_scn_metro_kill_ps_end[];
            static const struct { const char *name, *b, *e; } scn[] = {
                { "tutorial_combat", hm_scn_tutorial_combat, hm_scn_tutorial_combat_end },
                { "metro_kill", hm_scn_metro_kill, hm_scn_metro_kill_end },
                { "metro_kill_ps", hm_scn_metro_kill_ps, hm_scn_metro_kill_ps_end },   /* розкладка PS (типова на PS2) */
                { "metro_death", hm_scn_metro_death, hm_scn_metro_death_end },
            };
            const char *nm = argv[++a];
            unsigned si;
            for (si = 0; si < sizeof scn / sizeof scn[0] && strcmp(nm, scn[si].name); si++) { }
            if (si < sizeof scn / sizeof scn[0]) {
                size_t n = (size_t)(scn[si].e - scn[si].b);
                char *buf = (char *)malloc(n + 1);   /* si_parse змінює рядок (strtok); лишається до кінця роботи */
                if (buf) {
                    memcpy(buf, scn[si].b, n);
                    buf[n] = 0;
                    while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
                    si_parse(buf);
                } else gm_alloc_fail("scenario text", (unsigned long)n + 1);
            } else printf("[ps2] ERROR unknown_scenario=%s\n", nm);
        }
        else if (!strcmp(argv[a], "--press") && a + 1 < argc) si_parse(argv[++a]);   /* сценарний ввід, як hm_headless */
        else if (!strcmp(argv[a], "--seed") && a + 1 < argc) seed = (unsigned)strtoul(argv[++a], 0, 10);
        else if (!strcmp(argv[a], "--pcr") && a + 1 < argc) {   /* лічильники подій EE за кадр: рядки [ps2] pcr (perfctr.c) */
            unsigned e0 = 0, e1 = 0;
            if (sscanf(argv[++a], "%u,%u", &e0, &e1) == 2) pcr_e0 = e0, pcr_e1 = e1, pcr_set = 1;
        }
        else if (!strcmp(argv[a], "--pcr-cal")) pcr_cal = 1;
        else if (!strcmp(argv[a], "--replay") && a + 1 < argc) {   /* відтворення запису hm_sdl --record (input_record.h) */
            static char path[128];
            const char *f = argv[++a];
            snprintf(path, sizeof path, "%s%s", strchr(f, ':') ? "" : "host:", f);   /* без пристрою — тека збірки (PS2Link) */
            if (ir_replay_open(path)) printf("[ps2] replay %s\n", path);
            else printf("[ps2] ERROR replay: cannot open %s\n", path);
        }   /* калібрування подій (промахи кешів) на старті */
        else if (!strcmp(argv[a], "--record") && a + 1 < argc) {   /* запис вводу консолі (R1.9.6): --replay тут, у hm_gssim / hm_headless */
            static char path[128];
            const char *f = argv[++a];
            snprintf(path, sizeof path, "%s%s", strchr(f, ':') ? "" : "host:", f);
            if (ir_record_open(path, argc, argv)) printf("[ps2] record %s\n", path);
            else printf("[ps2] ERROR record: cannot open %s\n", path);
        }
        else if (!strcmp(argv[a], "--save") && a + 1 < argc) {   /* збереження гри у файлі (input_record.h) */
            static char path[128];
            const char *f = argv[++a];
            snprintf(path, sizeof path, "%s%s", strchr(f, ':') ? "" : "host:", f);
            printf("[ps2] save %s: %s\n", path, ir_save_open(path) ? "loaded" : "new");
        }
        else if (!strcmp(argv[a], "--mc")) use_card = 1;   /* Memory Card, як без ключів */
        else if (!strcmp(argv[a], "--hash-every") && a + 1 < argc) hash_every = atol(argv[++a]);   /* рядки shash (tools/shash_diff.py) */
        else if (!strcmp(argv[a], "--vshot") && a + 1 < argc && s_vs_n < 4) {   /* F:файл.ppm — кадр з VRAM консолі */
            char *c = strchr(argv[++a], ':');
            if (c) {
                s_vs_f[s_vs_n] = atol(argv[a]);
                snprintf(s_vs_path[s_vs_n], sizeof s_vs_path[0], "%s%s", strchr(c + 1, ':') ? "" : "host:", c + 1);
                s_vs_n++;
                plat_gs_set_present_hook(vshot_hook);
            }
        }
        else if (!strcmp(argv[a], "--vshots") && a + 1 < argc) {   /* F0-F1/КРОК:префікс — серія знімків з VRAM */
            char *e, *c = strchr(argv[++a], ':');
            long f0 = strtol(argv[a], &e, 10), f1 = f0, st = 1;
            if (*e == '-') f1 = strtol(e + 1, &e, 10);
            if (*e == '/') st = strtol(e + 1, &e, 10);
            if (c && st > 0 && f1 >= f0 && s_vss_n < 4) {
                s_vss_f0[s_vss_n] = f0; s_vss_f1[s_vss_n] = f1; s_vss_step[s_vss_n] = st;
                snprintf(s_vss_prefix[s_vss_n], sizeof s_vss_prefix[0], "%s%s", strchr(c + 1, ':') ? "" : "host:", c + 1);
                s_vss_n++;
                plat_gs_set_present_hook(vshot_hook);
            } else printf("[ps2] ERROR --vshots F0-F1/STEP:prefix\n");
        }
        else if (!strcmp(argv[a], "--opt-off") && a + 1 < argc) gm_rt_opt_off = plat_gs_opt_off = (unsigned)strtoul(argv[++a], 0, 0);   /* A/B оптимізацій тим самим ELF */
        else if (!strcmp(argv[a], "--no-overlay")) overlay_on = 0;   /* без рядка вимірів (знімки; SELECT + R3 повертає) */
        else if (!strcmp(argv[a], "--gsprof")) plat_gs_gsprof(1);   /* час GS за категоріями (як SELECT + □) */
        else if (!strcmp(argv[a], "--abin-off")) plat_gs_abin_off = 1;   /* прохід P з бінарною альфою — як раніше */
        else if (!strcmp(argv[a], "--px-calls") && a + 1 < argc) pxc_f = atol(argv[++a]);   /* такти GS кожного виклику кадру F */
        else if (!strcmp(argv[a], "--kick-kb") && a + 1 < argc) plat_gs_part_kick((unsigned)atoi(argv[++a]));   /* черга частинами, 0 — вимк. */
        else if (!strcmp(argv[a], "--carry") && a + 1 < argc) dc_parse(argv[++a]);   /* перехід на поверх (debug_carry.c) */
        else if (!strcmp(argv[a], "--leave") && a + 1 < argc) dc_parse_leave(argv[++a]);   /* вийти без допомоги інструмента */
        else if (!strcmp(argv[a], "--story")) dc_story();   /* вся гра від меню до титрів */
        else if (!strcmp(argv[a], "--obj-log") && a + 1 < argc) ol_parse(argv[++a]);   /* debug_objlog.c */
        else if (!strcmp(argv[a], "--gset") && a + 1 < argc && ngset < 8) gset[ngset++] = argv[++a];   /* після кадру F — лише показ */
        else if (!strcmp(argv[a], "--goto") && a + 1 < argc) {
            char *c = strchr(argv[++a], ':');
            if (c && ngoto < 4) { goto_f[ngoto] = atol(argv[a]); strncpy(goto_room[ngoto], c + 1, 63); ngoto++; }
        }
        else if (!strcmp(argv[a], "--restart-at") && a + 1 < argc) { if (nrestart < 4) restart_f[nrestart++] = atol(argv[a + 1]); a++; }
    }
    si_logo(argc, argv);
    si_lang(argc, argv);
#else
    (void)argc; (void)argv;
    gm_upd_logo = 1;   /* заставка Abstraction Games після Devolver (D-94) */
#endif

    boot_dev_init(argc > 0 ? argv[0] : 0);
    pad_ps2_init();
#ifdef HM_EXT_ART
    snd_ps2_open(argc > 0 ? argv[0] : 0);
    mc_save_boot(use_card);
    res_load_start(argc > 0 ? argv[0] : 0);   /* після карти: поки IOP читає диск, модуль карти не відповідав (PCSX2, образ: «no mcserv») */
    tex_set_rest(hm_art_info.split, res_load_get);
    gm_lang_on_fonts(res_load_lang);
#else
    snd_ps2_init(argc > 0 ? argv[0] : 0);
    mc_save_boot(use_card);
#endif
#ifdef HM_DEBUG
    if (ir_replaying()) gm_card = 0;   /* відповіді екрана карт — із запису (D-96) */
#endif

    dmaKit_init(D_CTRL_RELE_OFF, D_CTRL_MFD_OFF, D_CTRL_STS_UNSPEC, D_CTRL_STD_OFF, D_CTRL_RCYC_8, 1 << DMA_CHANNEL_GIF);
    dmaKit_chan_init(DMA_CHANNEL_GIF);
    /* черга ONESHOT: 2 пули по 768 КБ (подвійна буферизація gsKit). Виміряний пік після пакетування
     * проходів: 292 КБ/кадр у метро (PCSX2), 335 КБ на hm_gssim за весь шлях Devolver → метро;
     * пул кадру скінчився — черга виконується посеред кадру (plat_gs.c: queue_room, лічильник qflush у журналі). */
    gs = gsKit_init_global_custom(768 * 1024, GS_RENDER_QUEUE_PER_POOLSIZE);
    gs->Mode = GS_MODE_NTSC;
    gs->PSM = GS_PSM_CT24;
    gs->PSMZ = GS_PSMZ_16S;
    gs->ZBuffering = GS_SETTING_OFF;
    gs->DoubleBuffering = GS_SETTING_ON;
    plat_gs_saved_mode();
    plat_gs_video(gs);   /* 640×448 черезрядковий або 640×240 (D-78) */
    __asm__ volatile (".rept 16\n\tnop\n\t.endr");   /* розмір main як до plat_gs_video — код за нею не зсунуто */
    printf("[ps2] gs %dx%d ct24 fb0=0x%06x fb1=0x%06x vram_used=0x%06x queue_pool=0x%08x/0x%08x\n", gs->Width, gs->Height,
           (unsigned)gs->ScreenBuffer[0], (unsigned)gs->ScreenBuffer[1], (unsigned)gs->CurrentPointer,
           (unsigned)gs->Os_Queue->pool[0], (unsigned)gs->Per_Queue->pool[0]);

    if (plat_gs_init(gs, hm_textures_bin, TEX_SIZE) != 0) {
        printf("[ps2] ERROR textures_ps2.bin parse failed\n");
        for (;;) gsKit_sync_flip(gs);
    }
#ifdef HM_DEBUG
    if (bench_soft > 0) {
        sampler_init();
        sampler_set(1);
        plat_gs_bench_soft(bench_soft);
        sampler_dump();
    }
#endif
    gm_masks = 0;
    gm_masks_z = hm_masks_bin;   /* masks_z.bin: ~224 КБ замість 2.5 МБ сирих масок у RAM */
    /* тип ТВ із системних налаштувань консолі: 4:3 / Full / 16:9 (Full — картинку розтягує широкий ТВ) */
    {
        int tv = configGetTvScreenType();
        plat_gs_set_tv_wide(tv != TV_SCREEN_43);
        printf("[ps2] tv_screen_type=%d (0=4:3 1=full 2=16:9)\n", tv);
    }
    printf("[ps2] elf_data masks_kb=%u textures_kb=%u\n", (unsigned)(hm_masks_bin_end - hm_masks_bin) / 1024u,
           (unsigned)(hm_textures_bin_end - hm_textures_bin) / 1024u);

    /* DEVIATION(D-46): на PS2 немає Steam і клавіатури — маркери, які на ПК створюють лаунчер і налаштування */
    gm_vfs_put("steamoff", "", 0);
    gm_vfs_put("xbox", "", 0);
    gm_music_hook = music_log;
    s_gs_main = gs;
    gm_present_hook = ps2_present;
    gm_sleep_hook = ps2_sleep;
    plat_gs_hooks_init();   /* gm_poll_hook (R1.9.1 (б)) і інтерфейс біля видимого краю (D-80) */
    gm_log_unimplemented = 1;
#ifdef HM_DEBUG
    fpu_selftest();
    round_selftest();
    if (pcr_cal) perf_calibrate();
    if (pcr_set) { perf_setup(pcr_e0, pcr_e1); printf("[ps2] pcr e0=%u e1=%u\n", pcr_e0, pcr_e1); }
#endif
#ifdef HM_DEBUG
    seed = ir_seed(seed);   /* --replay: зерно із запису (рядок S) */
    s_fixed_seed = argc > 1;   /* як на старті: з ключами запуску — фіксоване */
#endif
    gm_init_seed = seed;
    gm_restart_seed_fn = restart_seed;   /* game_restart: нове зерно від COP0 Count, як Randomize раннера */
    printf("[ps2] seed=%u\n", seed);
    gm_init();

    int host = argc > 0 && !strncmp(argv[0], "host", 4);
    for (;;) {
#ifdef HM_DEBUG
        u32 t0, dt, pw0;
        PlatGsStats st0;
        unsigned long dec0, fast0, wait0;
        plat_gs_px_calls(gm_state.frame + 1 == pxc_f);   /* кадр, який зараз почнеться (gm_frame збільшує лічильник) */
#endif
        plat_gs_iter_begin();   /* R1.9.1 (б): конвеєр EE / GS (plat_gs.c) */
        pad_ps2_poll();
#ifdef HM_DEBUG
        if (autoA || si_active()) {   /* сценарний ввід як у hm_gssim/hm_headless: фізичний геймпад ігнорується */
            memset(&gm_pad, 0, sizeof gm_pad);
            gm_pad.connected = 1;
            si_apply(gm_state.frame, &gm_pad);
            if ((autoA && gm_state.frame > 0 && (gm_state.frame % autoA) < 2) || dc_story_hold()) gm_pad.buttons |= 0x1000;
        }
        dc_frame();
        {
            int gi;
            for (gi = 0; gi < ngoto; gi++)
                if (gm_state.frame == goto_f[gi]) {
                    int r, g;
                    if (gi == 0) for (g = 0; g < ngset; g++) if (!gm_debug_gset(gset[g])) printf("[ps2] gset failed: %s\n", gset[g]);
                    /* ім'я або #індекс, як --carry (раніше лише ім'я: «#59» мовчки не діяв, і гра йшла в туторіал) */
                    if ((r = dc_room_by_name(goto_room[gi])) >= 0) gm_goto_room(r);
                    else printf("[ps2] ERROR --goto: no room %s\n", goto_room[gi]);
                }
            for (gi = 0; gi < nrestart; gi++)
                if (gm_state.frame == restart_f[gi]) gm_state.pending_room = -3;   /* як gmb_game_restart (hm_headless --restart-at) */
        }
        {   /* налагодження: SELECT + □ — час GS за категоріями увімк. / вимк. (R1.9.1 (б); кадр серіалізується) */
            static int prev_g;
            int now = (gm_pad.buttons & 0x20) && (gm_pad.buttons & 0x4000);
            if (now && !prev_g) { plat_gs_gsprof(!plat_gs_gsprof_on()); printf("[ps2] gsprof=%d\n", plat_gs_gsprof_on()); }
            prev_g = now;
        }
        {   /* налагодження: SELECT + △ — кеш тайлів програмних поверхонь увімк. / вимк. (R1.9.1 (б), порівняння) */
            static int prev_t;
            int now = (gm_pad.buttons & 0x20) && (gm_pad.buttons & 0x8000);
            if (now && !prev_t) {
                plat_gs_tile_cache(!plat_gs_tile_cache_state(0, 0, 0));
                printf("[ps2] tile_cache=%d\n", plat_gs_tile_cache_state(0, 0, 0));
            }
            prev_t = now;
        }
        {   /* налагодження: SELECT + R3 — рядок вимірів на екрані увімк. / вимк. (R1.9.1) */
            static int prev_o;
            int now = (gm_pad.buttons & 0x20) && (gm_pad.buttons & 0x80);
            if (now && !prev_o) { overlay_on = !overlay_on; plat_gs_set_overlay(overlay_on ? overlay : 0); }
            prev_o = now;
        }
#endif
        if (gm_state.views_enabled && gm_state.views[0].wport > 0) {
            plat_gs_set_ref(gm_state.views[0].wport, gm_state.views[0].hport);
            plat_gs_set_world(gm_state.views[0].wview, gm_state.views[0].hview);
        } else {
            plat_gs_set_ref(gm_state.width, gm_state.height);
            plat_gs_set_world(gm_state.width, gm_state.height);
        }
        if (gm_state.room != last_room) {
#ifdef HM_DEBUG
            ir_flush();   /* --record: хвіст попередньої кімнати — у файл (гру зупиняє reset, ir_close не настає) */
#endif
            printf("[ps2] room frame=%ld id=%d name=%s instances=%d tile_order=%08x\n", gm_state.frame, gm_state.room,
                   gm_rooms[gm_state.room].name, gm_instance_count_total(), gm_draw_tile_order_hash());
            last_room = gm_state.room;
        }
#ifdef HM_DEBUG
        /* без перемикання: інакше екран чергує два останні буфери (знімки «того самого» кадру різнились) */
        if (hold_f >= 0 && gm_state.frame > hold_f) {
            plat_gs_iter_end();
            /* 2026-11-28: без блокування потоку `ps2client reset` під час утримання не спрацьовував (далі PS2Link не
             * приймав execee, консоль доводилось вимикати): команду на EE обробляє потік PS2Link, а він отримує процесор,
             * лише коли наш потік блокується. У звичайних кадрах це робить друк вимірів раз на 60 кадрів (RPC до IOP),
             * в утриманні друку немає — лише опитування vsync. Перевірено на консолі: гра без --hold → reset → працює. */
            DelayThread(2000);
            /* лічильники подій (--pcr) скидаються лише перед gm_frame: в утриманні опитування vsync (PCR1 рахує й
             * некешовані читання, perfctr.c) за кілька хвилин доводило лічильник до старшого біта — виняток переповнення,
             * EE зависав, і PS2Link повідомляв "reset not delivered" (2026-11-29) */
            if (pcr_set) perf_clear();
            continue;
        }
        if (gm_state.frame == samp_from) { if (gm_ev_focus_hook) s_samp_armed = 1; else sampler_set(1); }
        if (gm_state.frame == samp_to) { s_samp_armed = 0; sampler_set(0); sampler_dump(); }
        if (ff_to > 0 && gm_state.frame < ff_to) plat_gs_ff = !vshot_near(gm_state.frame);
        else if (ff_to > 0) { ff_to = -1; plat_gs_ff = 0; printf("[ps2] ff done f=%ld\n", gm_state.frame); }
        if (gm_state.frame == ds_from) {   /* --draw-stats: виклики малювання за видами й спрайтами (як hm_headless) */
            memset(gm_draw_stats_kind, 0, sizeof gm_draw_stats_kind);
            memset(gm_draw_stats_spr, 0, sizeof gm_draw_stats_spr);
            gm_draw_stats_on = 1;
        }
        if (gm_draw_stats_on && gm_state.frame == ds_to) {
            int q, z, best;
            long nf = ds_to - ds_from;
            gm_draw_stats_on = 0;
            printf("[ps2] draw-stats f=%ld-%ld frames=%ld sprite=%u background/tile=%u font=%u surface=%u\n", ds_from, ds_to, nf,
                   gm_draw_stats_kind[0], gm_draw_stats_kind[1], gm_draw_stats_kind[2], gm_draw_stats_kind[3]);
            for (q = 0; q < 20; q++) {
                best = -1;
                for (z = 0; z < 4096 && z < gm_sprite_count; z++)
                    if (gm_draw_stats_spr[z] && (best < 0 || gm_draw_stats_spr[z] > gm_draw_stats_spr[best])) best = z;
                if (best < 0) break;
                printf("[ps2]   %6u  %s\n", gm_draw_stats_spr[best], gm_sprites[best].name);
                gm_draw_stats_spr[best] = 0;
            }
            printf("[ps2] draw-stats end\n");
        }
        plat_gs_stats(&st0, 0);
        dec0 = tex_decode_count();
        fast0 = ss_pixels_fast();
        wait0 = ss_dma_wait_cycles();
        t0 = cycles();
        pw0 = plat_gs_pace_wait_cycles();
        if (pcr_set) perf_clear();
        ir_frame(gm_state.frame);   /* --replay: ввід кадру із запису (замість геймпада) */
#endif
        gm_frame();
        snd_ps2_flush();
#ifdef HM_DEBUG
        if (pcr_set) { unsigned c0, c1; perf_read(&c0, &c1); pcr_acc0 += c0; pcr_acc1 += c1; }
        dt = cycles() - t0 - (plat_gs_pace_wait_cycles() - pw0);   /* час EE без очікування показу попереднього кадру */
        quiet = gm_state.frame > quiet_f0 && gm_state.frame <= quiet_f1;
        /* поза виміряним dt: хеш обходить увесь стан, а скидання запису — мережевий виклик PS2Link */
        if (hash_every > 0 && (gm_state.frame - 1) % hash_every == 0 && !quiet)
            hash_print(gm_state.frame - 1);
        if (gm_state.frame % 60 == 0) ir_flush();
        if (plat_gs_kicked_this_iter()) s_vs_drawn = gm_state.frame - 1;   /* показ цього кадру — у pace (vshot_hook) */
#endif
        plat_gs_frame_presented(gm_state.presented);
#ifdef HM_DEBUG
        if (dt > 294912u * 200u && !quiet) {   /* кадр довший за 200 мс (вхід у кімнату): розклад часу саме цього кадру */
            PlatGsStats st;
            plat_gs_stats(&st, 0);
            printf("[ps2] long_frame f=%ld us=%u draw_us=%u plat_us=%u soft_us=%u rect_px=%lu fast_px=%lu tri_calls=%lu tex_dec=%lu\n",
                   gm_state.frame, us_of(dt), us_of((u32)(st.draw_cyc - st0.draw_cyc)), us_of((u32)(st.plat_cyc - st0.plat_cyc)),
                   us_of((u32)(st.soft_cyc - st0.soft_cyc)), st.soft_rect_px - st0.soft_rect_px, ss_pixels_fast() - fast0,
                   st.soft_tri_calls - st0.soft_tri_calls, tex_decode_count() - dec0);
        }
        {
            int si;
            for (si = 0; si < nsh; si++) if (gm_state.frame - 1 >= sh_r[si][0] && gm_state.frame - 1 <= sh_r[si][1]) break;
            if (si < nsh) {
                int n;
                unsigned h = plat_gs_soft_hash(&n);
                printf("[ps2] surfhash f=%ld n=%d h=%08x\n", gm_state.frame - 1, n, h);
            }
        }
        if (slow_us && us_of(dt) > slow_us) {   /* повільний кадр: розклад (і профіль подій цього кадру з --prof) */
            PlatGsStats st;
            plat_gs_stats(&st, 0);
            /* soft_wait — з soft: очікування кінця DMA перед записом у тайл, уже відправлений у GS */
            printf("[ps2] slow f=%ld us=%u draw_us=%u plat_us=%u tex=%u/%lu col=%u/%lu ssrc=%u soft=%u soft_wait=%u\n", gm_state.frame - 1, us_of(dt),
                   us_of((u32)(st.draw_cyc - st0.draw_cyc)), us_of((u32)(st.plat_cyc - st0.plat_cyc)),
                   us_of((u32)(st.tex_cyc - st0.tex_cyc)), st.tex_n - st0.tex_n, us_of((u32)(st.col_cyc - st0.col_cyc)),
                   st.col_n - st0.col_n, us_of((u32)(st.ssrc_cyc - st0.ssrc_cyc)), us_of((u32)(st.soft_cyc - st0.soft_cyc)),
                   us_of((u32)(ss_dma_wait_cycles() - wait0)));
            if (gm_prof_clock) gm_prof_report(gm_state.frame - 1, 1, prof_cnt ? cnt_of : us_of, 8);
        } else if (slow_us && gm_prof_clock) gm_prof_report(-1, 1, us_of, 0);   /* профіль лише повільних кадрів */
        acc_frame += dt;
        if (dt > max_frame) max_frame = dt;
        if (quiet) { q_ee += dt; if (dt > q_max) q_max = dt; }
        if (nacc == 59 && !quiet) {
            PlatGsStats st;
            int stored_n = 0, grid_n = 0;   /* R1.8.6: збережені persistent-кімнати (stored_kb / stored_n) і останній game_save (save_kb) */
            unsigned long grid_b = gm_grid_mem(&grid_n);   /* R1.9.3: mp_grid лише накопичуються (як у раннері) */
            struct mallinfo mi = mallinfo();
            plat_gs_stats(&st, 1);
            /* ASCII: консоль IOP у PCSX2 відкидає кирилицю. Поля: ee_avg/ee_max — мкс кадру gm_frame на EE,
             * tris, passes (проходи по каналах), up/up_kb — передачі в GS, evict — витіснення VRAM, drop — відкинуто
             * (черга), tex_kb/tex_peak_kb/tex_dec — RAM текстур, surf_kb — RAM поверхонь, soft_px — пікселі
             * програмно (з початку), surf_fail — невдалих виділень тайлів (нестача RAM), heap_kb/arena_kb — купа newlib, q_peak_kb — пік черги gsKit, draw_avg — мкс
             * малювання (події Draw + платформа), plat_avg — мкс лише в plat_gs.c; логіка GML ≈ ee_avg − draw_avg */
            printf("[ps2] stat f=%ld ee_avg=%u ee_max=%u tris=%lu passes=%lu up=%lu up_kb=%lu evict=%lu drop=%lu qflush=%lu "
                   "tex_kb=%lu tex_peak_kb=%lu tex_dec=%lu tex_fail=%lu surf_kb=%lu surf_fail=%lu soft_px=%lu heap_kb=%u arena_kb=%u q_peak_kb=%lu "
                   "draw_avg=%u plat_avg=%u str_b=%lu str_gc=%lu stored_kb=%lu stored_n=%d save_kb=%lu dyn_kb=%lu dyn_n=%lu dyn_cache_kb=%lu tex_heap=%lu tex_heap_kb=%lu grid_n=%d grid_kb=%lu alloc_fail=%lu\n",
                   gm_state.frame, us_of(acc_frame / 60u), us_of(max_frame),
                   st.tris, st.passes, st.uploads, st.upload_bytes / 1024ul, st.vram_evictions, st.queue_drops, st.queue_flushes,
                   tex_ram_used() / 1024ul, tex_ram_peak() / 1024ul, tex_decode_count(), tex_fail_count(), ss_ram_used() / 1024ul, ss_alloc_failures(),
                   ss_pixels_drawn(), (unsigned)mi.uordblks / 1024u, (unsigned)mi.arena / 1024u, st.queue_peak / 1024ul,
                   us_of((u32)(st.draw_cyc / 60ul)), us_of((u32)(st.plat_cyc / 60ul)), gm_str_live_bytes(), gm_str_gc_runs,
                   gm_stored_rooms_bytes(&stored_n) / 1024ul, stored_n, gm_last_save_bytes() / 1024ul, ss_snap_total_bytes() / 1024ul,
                   ss_snap_count(), ss_snap_cache_bytes() / 1024ul,
                   tex_heap_alloc_count(), tex_heap_used() / 1024ul, grid_n, grid_b / 1024ul, gm_alloc_fail_count());   /* tex_heap: розпакувань у купу (не влізло в пул, R1.9.6) */
            if (s_stk_hi) {
                u32 pk = stack_peak();
                printf("[ps2] stack f=%ld peak_b=%u free_b=%u\n", gm_state.frame, (unsigned)pk, (unsigned)((u32)_stack_size - pk));
            }
            { extern void plat_gs_print_early(long frame); plat_gs_print_early(gm_state.frame); }
            snd_ps2_log(gm_state.frame);
            if (gm_ev_focus_hook) {   /* --sample-ev: розклад події за ділянками платформи, мкс і PCR1 на кадр */
                static const char *nm[PLAT_FOCUS_N] = { "event", "tris", "xform", "drawpv", "flush" };
                unsigned long fc[PLAT_FOCUS_N], fp[PLAT_FOCUS_N], fn[PLAT_FOCUS_N];
                int i;
                plat_gs_focus_take(fc, fp, fn);
                printf("[ps2] focus f=%ld", gm_state.frame);
                for (i = 0; i < PLAT_FOCUS_N; i++) printf(" %s=%u/%lu/%lu", nm[i], us_of((u32)(fc[i] / 60ul)), fp[i] / 60ul, fn[i] / 60ul);
                printf(" (us/pcr1/calls per frame)\n");
            }
            if (pcr_set) {   /* середнє за кадр (gm_frame, разом з очікуванням показу попереднього кадру) */
                printf("[ps2] pcr f=%ld e0=%u e1=%u c0=%u c1=%u draw=%lu/%lu plat=%lu/%lu\n", gm_state.frame, pcr_e0, pcr_e1,
                       pcr_acc0 / 60u, pcr_acc1 / 60u, st.draw_pc0 / 60ul, st.draw_pc1 / 60ul, st.plat_pc0 / 60ul, st.plat_pc1 / 60ul);
                pcr_acc0 = pcr_acc1 = 0;
            }
            if (!slow_us) gm_prof_report(gm_state.frame, 60, prof_cnt ? cnt_of : us_of, prof_cnt ? 24 : 14);   /* з --slow — профіль окремих повільних кадрів */
            printf("[ps2] plat f=%ld bind=%u batch=%u emit=%u xform=%u tex=%u/%lu ssrc=%u/%lu rtsrc=%u/%lu col=%u/%lu soft=%u merged=%u/%lu culled=%lu/%lu grow=%lu (us per frame / calls per 60; culled calls/tris; batch scratchpad->RAM moves total)\n",
                   gm_state.frame, us_of((u32)(st.bind_cyc / 60ul)), us_of((u32)(st.batch_cyc / 60ul)), us_of((u32)(st.emit_cyc / 60ul)), us_of((u32)(st.xform_cyc / 60ul)), us_of((u32)(st.tex_cyc / 60ul)), st.tex_n,
                   us_of((u32)(st.ssrc_cyc / 60ul)), st.ssrc_n, us_of((u32)(st.rtsrc_cyc / 60ul)), st.rtsrc_n,
                   us_of((u32)(st.col_cyc / 60ul)), st.col_n, us_of((u32)(st.soft_cyc / 60ul)),
                   us_of((u32)(st.merge_cyc / 60ul)), st.merge_n, st.culled_calls, st.culled_tris, plat_gs_bgrow);
            {   /* R1.9.1: FPS за вікно з 60 кадрів логіки, час GS, покази при зайнятому GS, тайм-аути FINISH */
                u32 win = cycles() - win_t0;
                unsigned fps10 = win ? (unsigned)(600ull * EE_HZ / win) : 0;
                PlatGsPipe pp;
                u32 gs_avg;
                unsigned busy;
                plat_gs_pipe_stats(&pp, 1);
                gs_avg = pp.gs_n ? pp.gs_acc / pp.gs_n : 0;
                busy = (unsigned)pp.busy;
                int tc_slots;
                unsigned long tc_hits, tc_up;
                unsigned long kick_cyc, kicks = plat_gs_part_kicks(1, &kick_cyc);   /* у вікні: частини черги й такти в них */
                int tc_on = plat_gs_tile_cache_state(&tc_slots, &tc_hits, &tc_up);
                printf("[ps2] gs f=%ld fps10=%u gs_avg=%u gs_max=%u busy=%u/%u finish_timeouts=%lu tile_cache=%d slots=%d hits=%lu tile_uploads=%lu fpu_fix_mul=%lu fpu_fix_add=%lu kicks=%lu kick_us=%u swait_us=%u endkick_us=%u\n",
                       gm_state.frame, fps10, us_of(gs_avg), us_of(pp.gs_max), busy, pp.gs_n, plat_gs_finish_timeouts(),
                       tc_on, tc_slots, tc_hits, tc_up, gm_fpu_fix_mul, gm_fpu_fix_add, kicks, us_of((u32)(kick_cyc / 60ul)),
                       us_of((u32)((ss_dma_wait_cycles() - swait0) / 60ul)), us_of((u32)((plat_gs_endkick_cycles() - endk0) / 60ul)));
                swait0 = ss_dma_wait_cycles();
                endk0 = plat_gs_endkick_cycles();
                snprintf(overlay, sizeof overlay, "FPS %u.%u EE %u.%u/%u.%u GS %u.%u/%u.%u\nBUSY %u TO %lu UP %luK HEAP %uK SF %lu\nFPU MUL %u ADD %u FIX %lu/%lu TC %d %s",
                         fps10 / 10u, fps10 % 10u, us_of(acc_frame / 60u) / 1000u, us_of(acc_frame / 60u) / 100u % 10u,
                         us_of(max_frame) / 1000u, us_of(max_frame) / 100u % 10u,
                         us_of(gs_avg) / 1000u, us_of(gs_avg) / 100u % 10u, us_of(pp.gs_max) / 1000u,
                         us_of(pp.gs_max) / 100u % 10u, busy, plat_gs_finish_timeouts(), st.upload_bytes / 1024ul / 60ul,
                         (unsigned)mi.uordblks / 1024u, ss_alloc_failures(), s_fpu_mul_bad, s_fpu_add_bad,
                         gm_fpu_fix_mul, gm_fpu_fix_add, tc_slots,
                         plat_gs_tile_cache_state(0, 0, 0) ? "ON" : "OFF");
                if (plat_gs_gsprof_on()) {   /* мс GS на кадр: колір, текстури, програмні поверхні, рендер-цілі, світло */
                    unsigned c[5], len = (unsigned)strlen(overlay);
                    unsigned nf = plat_gs_gsprof_take(c);
                    unsigned long ab_sk, ab_rb;
                    plat_gs_abin_counts(&ab_sk, &ab_rb);
                    printf("[ps2] gsp f=%ld frames=%u color_us=%u tex_us=%u soft_us=%u rt_us=%u light_us=%u p_skip=%lu p_rebuild=%lu\n",
                           gm_state.frame, nf, us_of(c[0]), us_of(c[1]), us_of(c[2]), us_of(c[3]), us_of(c[4]), ab_sk, ab_rb);
                    snprintf(overlay + len, sizeof overlay - len, "\nGSP C %u.%u T %u.%u S %u.%u R %u.%u L %u.%u",
                             us_of(c[0]) / 1000u, us_of(c[0]) / 100u % 10u, us_of(c[1]) / 1000u, us_of(c[1]) / 100u % 10u,
                             us_of(c[2]) / 1000u, us_of(c[2]) / 100u % 10u, us_of(c[3]) / 1000u, us_of(c[3]) / 100u % 10u,
                             us_of(c[4]) / 1000u, us_of(c[4]) / 100u % 10u);
                }
                plat_gs_set_overlay(overlay_on ? overlay : 0);
                win_t0 = cycles();
            }
            acc_frame = 0; max_frame = 0;
        }
#endif
        if (++nacc == 60) {   /* раз на секунду. У release вимірів і друку немає: рядки журналу коштували пропущених vsync (docs/PERFORMANCE.md, розділ 3) */
            nacc = 0;
#ifdef HM_DEBUG
            if (quiet) {   /* --quiet: те саме, що release, — лише час вікна */
                q_win += cycles() - win_t0;
                win_t0 = cycles();
                acc_frame = 0; max_frame = 0;
                if (host) DelayThread(200);
                if (gm_state.frame + 60 > quiet_f1) {
                    unsigned n = (unsigned)(quiet_f1 - quiet_f0);
                    printf("[ps2] quiet f=%ld-%ld fps10=%u ee_avg=%u ee_max=%u\n", quiet_f0, quiet_f1, (unsigned)(10ull * n * EE_HZ / q_win), us_of((u32)(q_ee / n)), us_of(q_max));   /* 64 біти — цілі, без double */
                }
            }
#else
            if (host) DelayThread(200);   /* PS2Link: `reset` виконує його потік, а той отримує процесор, лише коли гра блокується */
#endif
        }
        /* кадр зі зміною кімнати не показується (як GM8, gm_state.presented): буфер не перемикається, наступний
         * кадр малюється в той самий задній буфер (plat_gs: FRAME з gs->ActiveBuffer); темп — той самий vsync.
         * Показ відкладено (R1.9.1 (б)): на початку малювання наступного кадру або тут, якщо в цій ітерації його ще не
         * було (кадр не малював) — рівно один vsync на ітерацію */
        // DEVIATION(D-76): темп кадру — vsync NTSC (≈ 59.94 Гц), а не таймер GM за room_speed (60; кімнати з 30 не враховано)
        plat_gs_iter_end();
#ifdef HM_EXT_ART
        if (res_load_error()) plat_gs_set_overlay(res_load_error());
#endif
        plat_gs_screen_sync();   /* D-90: роздільність змінено в меню */
        mc_save_tick();
        if (gm_state.pending_room == -2) { printf("[ps2] game_end\n"); break; }
    }
    quit(gs, argc > 0 ? argv[0] : 0);
    return 0;
}
