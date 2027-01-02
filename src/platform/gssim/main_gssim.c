/*
 * main_gssim.c — PS2-рендер нового рушія на PC: той самий src/platform/ps2/plat_gs.c (+ texstore,
 * soft_surf), але черга gsKit виконується симулятором GS (gssim.c). Для самоперевірки рендера без PCSX2.
 *
 *   build/pc/hm_gssim [кадрів] [--autoA N] [--goto F:кімната (до 4)] [--restart-at F (до 4)] [--shot F:файл.ppm] [--shot-refresh N:файл.ppm]
 *                     [--mode 0|1|2|3|4] [--wide] [--late] [--quiet]
 *
 * --ahead 2 — конвеєр кадрів (D-92) завжди, --flip-hash N0-N1 — хеші показаних кадрів; разом із --late — найпізніше читання пам'яті.
 * --late — виконувати чергу кадру лише в наступному dmaKit_wait_fast (найпізніше читання пам'яті
 * EE через DMA REF): так проявляються помилки часу життя буферів текстур і тайлів.
 */
#include <fenv.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>

#include "gm_platform.h"
#include "rt.h"
#include "lang.h"
#include "gssim.h"
#include "script_input.h"
#include "card_demo.h"
#include "input_record.h"
#include "debug_carry.h"
#include "debug_objlog.h"
#include "plat_ps2.h"
#include "soft_surf.h"
#include "ram_split.h"
#include "texstore.h"

const unsigned char *gm_masks;
const unsigned char *gm_masks_z;

static unsigned char *load_file(const char *path, unsigned long *size) {
    FILE *f = fopen(path, "rb");
    long n;
    unsigned char *p;
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    if (n < 0) { fclose(f); return 0; }   /* ftell не вдався: інакше malloc(0) і fread на (size_t)-1 */
    fseek(f, 0, SEEK_SET);
    p = (unsigned char *)malloc((size_t)n + 1);
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) { free(p); p = 0; }
    fclose(f);
    if (size) *size = (unsigned long)n;
    return p;
}

/* screen_refresh поза кадром (R1.8.7): показ, як у кінці кадру (перемикання ActiveBuffer), і знімки показів
 * за номером (--shot-refresh N:файл.ppm; номер — gm_refresh_count від 1) */
#define MAX_RSHOTS 16
static GSGLOBAL gs;
static long s_rshot_n[MAX_RSHOTS];
static char s_rshot_p[MAX_RSHOTS][256];
static int s_nrshots;
static void refresh_shot_hook(unsigned fb_addr) {   /* перед показом screen_refresh — знімок за номером показу */
    int s;
    for (s = 0; s < s_nrshots; s++)
        if (s_rshot_n[s] == gm_refresh_count) {
            gssim_wait();
            if (gssim_save_ppm(s_rshot_p[s], fb_addr, gs.Width, gs.Height))
                printf("[gssim] знімок показу %ld (кадр %ld) → %s\n", gm_refresh_count, gm_state.frame, s_rshot_p[s]);
        }
}
static void gssim_present(void) {
    plat_gs_set_present_hook(refresh_shot_hook);
    plat_gs_present();   /* gsKit_sync_flip симулятора: ActiveBuffer ^= 1 */
    plat_gs_set_present_hook(0);
}

/* --flip-hash N0-N1: хеш кожного показаного кадру за номером показу (від 1). З конвеєром кадрів (--ahead 2) показ N — на ітерацію пізніше,
 * тож звіряти саме послідовність показів. Без gssim_wait: показ чекає кінця GS сам, а решта (--late) лишається пізньою. */
static long s_fl_r[2] = { -1, -2 }, s_fl_n;
static void flip_hash_hook(unsigned fb_addr) {
    s_fl_n++;
    if (s_fl_n >= s_fl_r[0] && s_fl_n <= s_fl_r[1]) printf("[gssim] fliphash n=%ld h=%08x\n", s_fl_n, gssim_hash_fb(fb_addr, gs.Width, gs.Height));
}

/* --text-log файл[:N]: кожен рядок тексту кожного N-го кадру — для tools/loc/screens.py (чи не обрізано, чи не накладається, чи є літери):
 * T кадр кімната шрифт знаків-без-гліфа left top  матриця «піксель шрифту → піксель view»  коди знаків */
extern void (*gm_text_hook)(int font, const char *line, int n, int lost, int left, int top, gm_real x, gm_real y, gm_real xs, gm_real ys, gm_real sn, gm_real cs);
extern void plat_gs_view_matrix(float m[6], int crop[4]);
extern int gm_lang_char(int code);
static FILE *s_tl;
static long s_tl_every = 1;
static int s_tl_lang;
static void text_log(int font, const char *line, int n, int lost, int left, int top, gm_real x, gm_real y, gm_real xs, gm_real ys, gm_real sn, gm_real cs) {
    float m[6], a = (float)(xs * cs), b = (float)(ys * sn), c = (float)(-xs * sn), d = (float)(ys * cs), fx = (float)x, fy = (float)y;
    int crop[4], i;
    if (gm_state.frame % s_tl_every || n < 1 || gm_lang != s_tl_lang) return;
    plat_gs_view_matrix(m, crop);
    fprintf(s_tl, "T %ld %d %d %d %d %d %d,%d,%d,%d %.3f %.3f %.3f %.3f %.3f %.3f", gm_state.frame, gm_state.room, font, lost, left, top, crop[0], crop[1], crop[2], crop[3],
            m[0] * a + m[1] * c, m[0] * b + m[1] * d, m[0] * fx + m[1] * fy + m[2], m[3] * a + m[4] * c, m[3] * b + m[4] * d, m[3] * fx + m[4] * fy + m[5]);
    for (i = 0; i < n; i++) fprintf(s_tl, " %d", gm_lang_char((unsigned char)line[i]));
    fputc('\n', s_tl);
}

#define MAX_SHOTS 16
/* game_restart (gm_restart_seed_fn): інструмент — те саме фіксоване зерно, що на старті (детермінізм); запис / відтворення —
 * рядок R (input_record.c) */
static unsigned restart_seed(void) { return ir_restart_seed(gm_init_seed); }

int main(int argc, char **argv) {
    long frames = 600, shot_f[MAX_SHOTS], goto_f[4] = { -1, -1, -1, -1 }, k, nsh = 0, sh_r[8][2];
    long restart_f[4] = { -1, -1, -1, -1 };   /* --restart-at F (до 4): game_restart у кадрі F (R1.9.4, D-72) */
    int ngoto = 0, nrestart = 0;
    char shot_p[MAX_SHOTS][256], goto_room[4][64] = { "", "", "", "" };   /* --goto F:кімната (до 4) */
    long pxc_f = -1, raster_from = -1, lang_at = -1;
    int lang_to = 0;
    int nshots = 0, autoA = 0, a, last_room = -1, px_log = 0, ngset = 0, g, bench_soft = 0;
    long dump_f[4] = { -1, -1, -1, -1 };   /* --dump-surf можна кілька разів (до 4) */
    char dump_p[4][256];
    int ndump = 0;
    long fs_r[2] = { -1, -2 };   /* --frame-stat F0-F1: покадрові передачі / витіснення / трикутники */
    long fh_r[2] = { -1, -2 };
    long hash_every = 0;   /* --hash-every N: хеш стану гри після кожного N-го кадру (рядки shash, tools/shash_diff.py) */   /* --frame-hash F0-F1: хеш показаного кадру (звірка «без зміни картинки» на кожному кадрі) */
    PlatGsStats fs_prev;
    unsigned long fs_pt = 0, fs_pf = 0;
    const char *gset[8], *ladd[32];
    int nladd = 0;
    unsigned long px_prev = 0;
    unsigned long tsize = 0;
    unsigned char *tex;
    plat_gs_ahead(0);   /* такти тут — час ПК, «важкий кадр» нічого не означає: лише явний --ahead */
    for (a = 1; a < argc; a++) {
        if (card_demo_arg(argc, argv, a)) a++;
        else if (!strcmp(argv[a], "--autoA") && a + 1 < argc) autoA = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--layout") && a + 1 < argc) gm_pad_layout = !strcmp(argv[++a], "ps") ? GM_LAYOUT_PS : GM_LAYOUT_EXE;
        else if (!strcmp(argv[a], "--mode") && a + 1 < argc) plat_gs_set_screen_mode(atoi(argv[++a]));
        else if (!strcmp(argv[a], "--late")) gssim_set_late(1);
        else if (!strcmp(argv[a], "--bilinear")) { extern void gssim_set_bilinear(int on); gssim_set_bilinear(1); }
        else if (!strcmp(argv[a], "--cow-test")) { extern int plat_gs_cow_test; plat_gs_cow_test = 1; }   /* копія тайлів замість очікування DMA — завжди */
        else if (!strcmp(argv[a], "--no-raster")) gssim_set_noraster(1);   /* профіль plat_gs.c без растеризації */
        else if (!strcmp(argv[a], "--raster-from") && a + 1 < argc) { raster_from = atol(argv[++a]); gssim_set_noraster(1); }   /* довгий запис: малювати лише з кадру F */
        else if (!strcmp(argv[a], "--soft-surf")) plat_gs_soft_all = 1;
        else if (!strcmp(argv[a], "--dyn-ref")) { extern int plat_gs_dyn_reference; plat_gs_dyn_reference = 1; }   /* D-65: еталон знімка */
        else if (!strcmp(argv[a], "--rtz")) fesetround(FE_TOWARDZERO);   /* як FPU EE: округлення до нуля */
        else if (!strcmp(argv[a], "--opt-off") && a + 1 < argc) {   /* ті самі біти, що PS2 DEBUG --opt-off (A/B, тести) */
            extern unsigned plat_gs_opt_off;
            gm_rt_opt_off = plat_gs_opt_off = (unsigned)strtoul(argv[++a], 0, 0);
        }
        else if (!strcmp(argv[a], "--wide")) plat_gs_set_tv_wide(1);
        else if (!strcmp(argv[a], "--tex-kb") && a + 1 < argc) plat_gs_tex_budget_kb = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--ram-kb") && a + 1 < argc) {   /* область тайлів N КБ і без місць у купі — нестача RAM, як на PS2 */
            unsigned long n = strtoul(argv[++a], 0, 10) * 1024ul;
            ra_test_region(malloc(n + 64u), n);
            ra_test_heap_tiles(0);
        }
        else if (!strcmp(argv[a], "--px-log")) px_log = 1;
        else if (!strcmp(argv[a], "--list-add") && a + 1 < argc && nladd < 32) ladd[nladd++] = argv[++a];   /* номер:текст — ds_list_add разом із --gset (0 — global.bonuslist) */
        else if (!strcmp(argv[a], "--text-log") && a + 1 < argc) {
            char *c = strrchr(argv[++a], ':');
            if (c) { *c = 0; s_tl_every = atol(c + 1) > 0 ? atol(c + 1) : 1; }
            if (!(s_tl = fopen(argv[a], "w"))) { perror(argv[a]); return 1; }
            gm_text_hook = text_log;
        }
        else if (!strcmp(argv[a], "--abin-off")) plat_gs_abin_off = 1;
        else if (!strcmp(argv[a], "--px-calls") && a + 1 < argc) pxc_f = atol(argv[++a]);   /* пікселі кожного виклику кадру F */
        else if (!strcmp(argv[a], "--quiet")) gm_log_unimplemented = 0;
        else if (!strcmp(argv[a], "--lang") && a + 1 < argc) a++;   /* si_lang */
        else if (!strcmp(argv[a], "--lang-at") && a + 1 < argc) {   /* F:мова — запис іде своєю мовою (картки глав беруть випадкові числа на літеру), а знімок — цією */
            const char *c = strchr(argv[++a], ':');
            lang_at = atol(argv[a]);
            lang_to = c ? gm_lang_by_code(c + 1) : 0;
        }
        else if (!strcmp(argv[a], "--gc-stress")) gm_str_gc_stress = 1;   /* збирання рядків щокадру */
        else if (!strcmp(argv[a], "--dump-surf") && a + 1 < argc) {   /* F:префікс — програмні поверхні після кадру F */
            char *c = strchr(argv[++a], ':');
            if (c && ndump < 4) { dump_f[ndump] = atol(argv[a]); strncpy(dump_p[ndump], c + 1, 255); dump_p[ndump][255] = 0; ndump++; }
        }
        else if (!strcmp(argv[a], "--bench-soft") && a + 1 < argc) bench_soft = atoi(argv[++a]);   /* мікробенчмарк soft_surf */
        else if (!strcmp(argv[a], "--surf-hash") && a + 1 < argc) {   /* хеш програмних поверхонь після кадрів F0-F1 */
            const char *q = argv[++a];   /* діапазони через кому: F0-F1,F2-F3 (до 8) */
            while (nsh < 8 && sscanf(q, "%ld-%ld", &sh_r[nsh][0], &sh_r[nsh][1]) == 2) {
                nsh++;
                q = strchr(q, ',');
                if (!q) break;
                q++;
            }
        }
        else if (!strcmp(argv[a], "--gsprof")) plat_gs_gsprof(1);   /* пікселі за категоріями GSP (у --frame-stat) */
        else if (!strcmp(argv[a], "--tc-slots") && a + 1 < argc) plat_gs_tc_slots = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--kick-kb") && a + 1 < argc) plat_gs_part_kick((unsigned)atoi(argv[++a]));   /* R1.9.1 (б) */
        else if (!strcmp(argv[a], "--ahead") && a + 1 < argc) plat_gs_ahead(atoi(argv[++a]));   /* конвеєр кадрів (D-92): 0 — вимкнено, 2 — завжди, 3 — то вмикати, то вимикати */
        else if (!strcmp(argv[a], "--flip-hash") && a + 1 < argc) { sscanf(argv[++a], "%ld-%ld", &s_fl_r[0], &s_fl_r[1]); plat_gs_flip_hook = flip_hash_hook; }
        else if (!strcmp(argv[a], "--frame-stat") && a + 1 < argc) sscanf(argv[++a], "%ld-%ld", &fs_r[0], &fs_r[1]);
        else if (!strcmp(argv[a], "--frame-hash") && a + 1 < argc) sscanf(argv[++a], "%ld-%ld", &fh_r[0], &fh_r[1]);
        else if (!strcmp(argv[a], "--press") && a + 1 < argc) si_parse(argv[++a]);
        else if (!strcmp(argv[a], "--save") && a + 1 < argc) ir_save_open(argv[++a]);
        else if (!strcmp(argv[a], "--hash-every") && a + 1 < argc) hash_every = atol(argv[++a]);
        else if (!strcmp(argv[a], "--replay") && a + 1 < argc) { if (!ir_replay_open(argv[++a])) return 1; }   /* запис з PS2 / hm_sdl */
        else if (!strcmp(argv[a], "--carry") && a + 1 < argc) dc_parse(argv[++a]);   /* debug_carry.c, як hm_headless */
        else if (!strcmp(argv[a], "--leave") && a + 1 < argc) dc_parse_leave(argv[++a]);
        else if (!strcmp(argv[a], "--story")) dc_story();
        else if (!strcmp(argv[a], "--obj-log") && a + 1 < argc) ol_parse(argv[++a]);   /* debug_objlog.c */
        else if (!strcmp(argv[a], "--gset") && a + 1 < argc && ngset < 8) gset[ngset++] = argv[++a];
        else if (!strcmp(argv[a], "--restart-at") && a + 1 < argc) { if (nrestart < 4) restart_f[nrestart++] = atol(argv[a + 1]); a++; }
        else if (!strcmp(argv[a], "--logo")) gm_upd_logo = 1;   /* заставка Abstraction Games, як на консолі (D-94) */
        else if (!strcmp(argv[a], "--goto") && a + 1 < argc) {
            char *c = strchr(argv[++a], ':');
            if (c && ngoto < 4) { goto_f[ngoto] = atol(argv[a]); strncpy(goto_room[ngoto], c + 1, 63); ngoto++; }
        } else if (!strcmp(argv[a], "--seed") && a + 1 < argc) {   /* зерно генератора (типово 0, R1.8.8) */
            gm_init_seed = (unsigned)strtoul(argv[++a], 0, 10);
        } else if (!strcmp(argv[a], "--overlay") && a + 1 < argc) {   /* рядок вимірів як на PS2 DEBUG; \\n — новий рядок */
            static char ov[256];
            const char *q = argv[++a];
            size_t n = 0;
            for (; *q && n < sizeof ov - 1; q++) {
                if (q[0] == '\\' && q[1] == 'n') { ov[n++] = '\n'; q++; } else ov[n++] = *q;
            }
            ov[n] = 0;
            plat_gs_set_overlay(ov);
        } else if (!strcmp(argv[a], "--shot-refresh") && a + 1 < argc && s_nrshots < MAX_RSHOTS) {
            char *c = strchr(argv[++a], ':');
            if (c) { s_rshot_n[s_nrshots] = atol(argv[a]); strncpy(s_rshot_p[s_nrshots], c + 1, 255); s_rshot_p[s_nrshots][255] = 0; s_nrshots++; }
        } else if (!strcmp(argv[a], "--shot") && a + 1 < argc && nshots < MAX_SHOTS) {
            char *c = strchr(argv[++a], ':');
            if (c) { shot_f[nshots] = atol(argv[a]); strncpy(shot_p[nshots], c + 1, 255); shot_p[nshots][255] = 0; nshots++; }
        } else frames = atol(argv[a]);
    }
    /* розклад VRAM як у gsKit для 640×448 CT24 з подвійною буферизацією (див. журнал main_ps2.c) */
    gs.PSM = GS_PSM_CT24; gs.PSMZ = GS_PSMZ_16S;
    gs.OffsetX = 2048 << 4; gs.OffsetY = 2048 << 4;
    gssim_init(&gs);
    plat_gs_saved_mode();
    plat_gs_video(&gs);   /* 640×448 або 640×240 (D-78) */
    tex = load_file("build/game/textures_ps2.bin", &tsize);
    gm_masks = load_file("build/game/masks.bin", 0);
    if (!tex || plat_gs_init(&gs, tex, tsize) != 0) { fprintf(stderr, "build/game/textures_ps2.bin: make -f Makefile.pc gen\n"); return 1; }
    if (bench_soft > 0) { plat_gs_bench_soft(bench_soft); return 0; }
    gm_vfs_put("steamoff", "", 0);   /* DEVIATION(D-46), як main_ps2.c */
    gm_vfs_put("xbox", "", 0);
    gm_pad.connected = 1;
    gm_present_hook = gssim_present;   /* sleep — без очікування (симулятор не в реальному часі) */
    gm_init_seed = ir_seed(gm_init_seed);   /* --replay: зерно із запису (рядок S) */
    gm_restart_seed_fn = restart_seed;   /* game_restart: те саме фіксоване зерно (детермінізм) */
    plat_gs_hooks_init();   /* як main_ps2.c: gm_poll_hook, інтерфейс біля видимого краю (D-80) */
    si_lang(argc, argv);
    s_tl_lang = gm_lang;
    gm_init();
    plat_gs_stats(&fs_prev, 0);
    for (k = 0; k < frames; k++) {
        long f = gm_state.frame;
        int s;
        {
            int gi;
            for (gi = 0; gi < ngoto; gi++)
                if (f == goto_f[gi]) {
                    int r;
                    if (gi == 0) for (g = 0; g < ngset; g++) if (!gm_debug_gset(gset[g])) fprintf(stderr, "--gset %s: не задано\n", gset[g]);
                    if (gi == 0) for (g = 0; g < nladd; g++) {
                        extern GMValue gmb_ds_list_add(GMCtx *, int, const GMValue *);
                        const char *c = strchr(ladd[g], ':');
                        GMValue v[2] = { gm_num((gm_real)atoi(ladd[g])), { 0, c ? c + 1 : "" } };
                        gmb_ds_list_add(0, 2, v);
                    }
                    if ((r = dc_room_by_name(goto_room[gi])) >= 0) gm_goto_room(r);   /* ім'я або #індекс, як --carry */
                    else fprintf(stderr, "--goto: немає кімнати %s\n", goto_room[gi]);
                }
            for (gi = 0; gi < nrestart; gi++)
                if (f == restart_f[gi]) gm_state.pending_room = -3;   /* як gmb_game_restart (hm_headless --restart-at) */
        }
        if (gm_state.room != last_room) {
            printf("[gssim] кадр %ld: кімната %s tile_order=%08x\n", gm_state.frame, gm_rooms[gm_state.room].name, gm_draw_tile_order_hash());
            last_room = gm_state.room;
        }
        memset(&gm_pad, 0, sizeof gm_pad);
        gm_pad.connected = 1;
        si_apply(f, &gm_pad);
        if ((autoA && f > 0 && (f % autoA) < 2) || dc_story_hold()) gm_pad.buttons |= 0x1000;
        if (lang_at >= 0 && f >= lang_at && gm_lang != lang_to) gm_lang_set(lang_to);
        if (s_tl && gm_lang != s_tl_lang) gm_lang_set(s_tl_lang);   /* --text-log: у записі могли перемкнути мову */
        dc_frame();
        ir_frame(f);   /* --replay: ввід кадру із запису (замість сценарного), як main_ps2.c — перед gm_frame */
        if (gm_state.views_enabled && gm_state.views[0].wport > 0) {
            plat_gs_set_ref(gm_state.views[0].wport, gm_state.views[0].hport);
            plat_gs_set_world(gm_state.views[0].wview, gm_state.views[0].hview);
        } else {
            plat_gs_set_ref(gm_state.width, gm_state.height);
            plat_gs_set_world(gm_state.width, gm_state.height);
        }
        plat_gs_px_calls(f == pxc_f);
        if (f == raster_from) gssim_set_noraster(0);
        plat_gs_iter_begin();   /* R1.9.1 (б): конвеєр EE / GS, як main_ps2.c */
        gm_frame();
        plat_gs_frame_presented(gm_state.presented);
        if (!plat_gs_kicked_this_iter()) plat_gs_iter_end();   /* кадр не малював: відкладений показ — до знімків */
        if (hash_every > 0 && f % hash_every == 0) printf("[gssim] shash f=%ld h=%08x\n", f, gm_state_hash());
        if (px_log && f % 60 == 0) {
            struct mallinfo2 mi = mallinfo2();
            printf("[gssim] кадр %ld: програмно намальовано пікселів за кадр %lu, RAM поверхонь %lu КБ, текстур %lu КБ, "
                   "купа зайнято %zu КБ\n", f, ss_pixels_drawn() - px_prev, ss_ram_used() / 1024ul, tex_ram_used() / 1024ul,
                   mi.uordblks / 1024);
        }
        px_prev = ss_pixels_drawn();
        if (f >= fs_r[0] && f <= fs_r[1]) {
            PlatGsStats st;
            gssim_wait();
            plat_gs_stats(&st, 0);
            unsigned long pt, pf;
            gssim_px_counts(&pt, &pf);
            printf("[gssim] fstat f=%ld room=%s up=%lu up_kb=%lu evict=%lu tris=%lu passes=%lu flush=%lu px_tex=%lu px_flat=%lu\n", f,
                   gm_rooms[gm_state.room].name, st.uploads - fs_prev.uploads, (st.upload_bytes - fs_prev.upload_bytes) / 1024ul,
                   st.vram_evictions - fs_prev.vram_evictions, st.tris - fs_prev.tris, st.passes - fs_prev.passes,
                   st.queue_flushes - fs_prev.queue_flushes, pt - fs_pt, pf - fs_pf);
            if (plat_gs_gsprof_on()) {
                unsigned c[5];
                plat_gs_gsprof_take(c);
                printf("[gssim] gsp f=%ld px_color=%u px_tex=%u px_soft=%u px_rt=%u px_light=%u\n", f, c[0], c[1], c[2], c[3], c[4]);
            }
        }
        if (f >= fs_r[0] - 1 && f <= fs_r[1]) { gssim_wait(); plat_gs_stats(&fs_prev, 0); gssim_px_counts(&fs_pt, &fs_pf); }
        for (g = 0; g < ndump; g++) if (f == dump_f[g]) plat_gs_dump_soft(dump_p[g]);
        for (g = 0; g < nsh; g++) if (f >= sh_r[g][0] && f <= sh_r[g][1]) break;
        if (g < nsh) {
            int n;
            unsigned h = plat_gs_soft_hash(&n);
            printf("[gssim] surfhash f=%ld n=%d h=%08x\n", f, n, h);
        }
        if (f >= fh_r[0] && f <= fh_r[1]) {
            gssim_wait();
            printf("[gssim] fhash f=%ld h=%08x\n", f,
                   gssim_hash_fb(gs.ScreenBuffer[(gs.ActiveBuffer ^ (gm_state.presented ? 0 : 1)) & 1], gs.Width, gs.Height));
        }
        for (s = 0; s < nshots; s++)
            if (shot_f[s] == f) {
                gssim_wait();
                /* знімок того, що на екрані: кадр без показу (зміна кімнати) лишає попередній буфер */
                if (gssim_save_ppm(shot_p[s], gs.ScreenBuffer[(gs.ActiveBuffer ^ (gm_state.presented ? 0 : 1)) & 1], gs.Width, gs.Height))
                    printf("[gssim] знімок кадру %ld → %s\n", f, shot_p[s]);
            }
        plat_gs_iter_end();   /* показ цього кадру — на початку малювання наступного (або тут, див. вище) */
        plat_gs_screen_sync();   /* D-90, як main_ps2.c */
        if (gm_state.pending_room == -2) break;
    }
    {
        PlatGsStats st;
        plat_gs_stats(&st, 0);
        printf("[gssim] кадрів %ld; помилок симулятора %lu; трикутн %lu, проходів %lu, завантажень %lu (%lu КБ), "
               "витіснень VRAM %lu, відкинуто %lu, виконань черги посеред кадру %lu, черга пік %lu КБ/кадр; текстури RAM пік %lu КБ (розпак %lu); поверхні RAM пік %lu КБ; "
               "помилок виконання гри %d; текстур у купу %lu, невдалих розпакувань %lu\n",
               gm_state.frame, gssim_errors(), st.tris, st.passes, st.uploads, st.upload_bytes / 1024ul,
               st.vram_evictions, st.queue_drops, st.queue_flushes, st.queue_peak / 1024ul, tex_ram_peak() / 1024ul, tex_decode_count(), ss_ram_peak() / 1024ul,
               gm_state.errors, tex_heap_alloc_count(), tex_fail_count());
        {
        unsigned pn, pkb;
        unsigned long pks, upk;
        ss_pack_stats(&pn, &pkb, &pks, &upk);
        if (pks) printf("[gssim] стиснені тайли: %u (%u КБ), стискань %lu, розпакувань %lu, відмов %lu\n", pn, pkb, pks, upk, ss_alloc_failures());
    }
    printf("[gssim] пакет вершин: переїздів зі scratchpad у RAM %lu\n", plat_gs_bgrow);
        { unsigned long sk, rb; plat_gs_abin_counts(&sk, &rb); printf("[gssim] площина P: пропущено проходів %lu, відновлень %lu\n", sk, rb); }
    }
    return 0;
}
