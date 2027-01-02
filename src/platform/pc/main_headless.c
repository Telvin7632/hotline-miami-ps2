/*
 * main_headless.c — PC-запуск рантайму без вікна: N кадрів, звіт про стан.
 *   build/pc/hm_headless [кадрів] [кімната]
 * Використовується для регресійних тестів і пошуку непідтриманих функцій.
 */
#define _POSIX_C_SOURCE 199309L
#include "rt.h"
#include "lang.h"
#include "path_core.h"
#include "alloc_log.h"
#include "script_input.h"
#include "input_record.h"
#include "debug_carry.h"
#include "debug_objlog.h"
#include "audio_pc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* профіль подій (--prof F0-F1): годинник у нс, звіт у мкс */
static unsigned prof_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned)ts.tv_sec * 1000000000u + (unsigned)ts.tv_nsec;
}
static unsigned prof_ns_to_us(unsigned ns) { return ns / 1000u; }

const unsigned char *gm_masks;
const unsigned char *gm_masks_z;
extern int gm_draw_stats_on;                                     /* draw.c: --draw-stats */
extern unsigned gm_draw_stats_kind[4], gm_draw_stats_spr[4096];


/* --snd-log: команди звуку з кадром (тести); --wav ФАЙЛ: мікс моделі SPU2 (audio_pc.c) */
static int s_snd_log, s_wav_on;
static void audio_hook(int op, int id, int val, const char *file) {
    static const char *const nm[] = { "?", "play", "loop", "stop", "music-play", "music-stop", "music-pause", "music-resume", "music-vol", "mono" };
    if (s_snd_log)
        printf("[snd] f=%ld %s %d %d %s\n", gm_state.frame, nm[op], id, val, op <= GM_AUDIO_STOP ? gm_sound_names[id] : file);
    if (s_wav_on) au_hook(op, id, val, file);
}
static void music_log(const char *op, const char *file, int id) {
    if (op[0] == 'p' && op[1] == 'l') printf("[pc] frame %ld: music play #%d %s\n", gm_state.frame, id, file);
}

static unsigned char *load_file(const char *path) {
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
    return p;
}

/* Сценарний ввід: "--press A@400,START@460,LX=-32767@500-560" або "--autoA 30" (натискати A кожні 30 кадрів).
 * Маски кнопок — XInput (як getid.gml): A=0x1000, B=0x2000, X=0x4000, Y=0x8000, START=0x10, BACK=0x20,
 * UP=1, DOWN=2, LEFT=4, RIGHT=8, LB=0x100, RB=0x200, LSTICK=0x40, RSTICK=0x80. */
static int s_autoA;
static const char *s_trace_obj;
static int s_trace_all;   /* --trace-all: усі інстанси об'єкта */
static long s_trace_from = 0, s_trace_to = -1;

static long s_dump_at = -1;
static long s_dump_vars_at = -1;   /* --dump-vars F: усі змінні всіх інстансів і глобальні — для порівняння двох прогонів (tools/ver_diff.py) */
static void put_value(const char *n, GMValue v) { if (v.s) printf(" %s=\"%s\"", n, v.s); else printf(" %s=%.9g", n, (double)v.r); }
static void dump_vars(void) {
    int k, j;
    GMInstance *in;
    if (gm_state.frame != s_dump_vars_at) return;
    for (k = 0; (in = gm_instance_nth(k)) != 0; k++) {
        printf("[vars] %s id=%d", gm_objects[in->object].name, in->id);
        for (j = 0; j < GM_INST_VAR_COUNT; j++)
            if (j < GM_INST_BUILTIN_COUNT || !GM_IS_UNSET(in->vars[j - GM_INST_BUILTIN_COUNT])) put_value(gm_inst_var_names[j], gm_iget(in, j));
        printf("\n");
    }
    for (k = GM_GLOBAL_BUILTIN_COUNT; k < GM_GLOBAL_VAR_COUNT; k++)
        if (gm_global_is_set(k)) { printf("[vars] global"); put_value(gm_global_var_names[k], gm_gget(k)); printf("\n"); }
}
static void dump(void) {
    int k, n, sel;
    if (gm_state.frame != s_dump_at) return;
    for (sel = GM_INST_BUILTIN_COUNT; sel < GM_INST_VAR_COUNT && strcmp(gm_inst_var_names[sel], "select"); sel++) {}   /* рядок меню */
    printf("[dump] frame %ld room %s:\n", gm_state.frame, gm_rooms[gm_state.room].name);
    for (k = 0; k < gm_object_count; k++) {
        GMIter it;
        GMInstance *in, *first = 0;
        if (!gm_objects[k].name) continue;
        gm_iter_object(&it, k);
        n = 0;
        while ((in = gm_iter_next(&it)) != 0) { if (!first) first = in; n++; }
        if (!n) continue;
        printf("   %-28s x%d  first id=%d at (%d,%d)", gm_objects[k].name, n, first->id, (int)first->x, (int)first->y);
        if (sel < GM_INST_VAR_COUNT && !GM_IS_UNSET(first->vars[sel - GM_INST_BUILTIN_COUNT])) printf(" select=%d", (int)gm_iget(first, sel).r);
        printf("\n");
    }
    for (k = GM_GLOBAL_BUILTIN_COUNT; k < GM_GLOBAL_VAR_COUNT; k++)
        if (!strcmp(gm_global_var_names[k], "xbox") || !strcmp(gm_global_var_names[k], "controller") ||
            !strcmp(gm_global_var_names[k], "myscore") || !strcmp(gm_global_var_names[k], "kills") ||
            !strcmp(gm_global_var_names[k], "maskon") || !strcmp(gm_global_var_names[k], "maskindex") ||
            !strcmp(gm_global_var_names[k], "enemy") || !strcmp(gm_global_var_names[k], "mousex") || !strcmp(gm_global_var_names[k], "mousey"))
            printf("   global.%s = %s\n", gm_global_var_names[k],
                   gm_global_is_set(k) ? gm_value_to_string(gm_gget(k)) : "<unset>");
    printf("   view (%d,%d) %dx%d\n", gm_state.views[0].xview, gm_state.views[0].yview, gm_state.views[0].wview, gm_state.views[0].hview);
}

/* --path-stat: скільки кадрів якийсь інстанс рухається за шляхом, найбільше одночасно, перший такий інстанс
 * (об'єкт і кадр) — щоб знайти сценарій для --trace (R1.8.2) */
static int s_path_stat;
static long s_ps_frames, s_ps_first = -1;
static int s_ps_max, s_ps_first_obj = -1;
static void path_stat(void) {
    GMIter it;
    GMInstance *in;
    int n = 0;
    if (!s_path_stat) return;
    gm_iter_draw(&it);
    while ((in = gm_iter_next(&it)) != 0)
        if (in->path_index >= 0) {
            if (s_ps_first < 0) { s_ps_first = gm_state.frame; s_ps_first_obj = in->object; }
            n++;
        }
    if (n) s_ps_frames++;
    if (n > s_ps_max) s_ps_max = n;
}

static void print_coord_milli(gm_real v) {
    int m = (int)(v * (gm_real)1000);
    int neg = m < 0;
    unsigned a = (unsigned)(neg ? -m : m);
    if (neg) putchar('-');
    printf("%u.%03u", a / 1000u, a % 1000u);
}

static void trace(void) {
    int k;
    if (!s_trace_obj || gm_state.frame < s_trace_from || (s_trace_to >= 0 && gm_state.frame > s_trace_to)) return;
    for (k = 0; k < gm_object_count; k++)
        if (gm_objects[k].name && strcmp(gm_objects[k].name, s_trace_obj) == 0) {
            GMIter it;
            GMInstance *in;
            gm_iter_identity(&it, k);
            while ((in = gm_iter_next(&it)) != 0) {
                /* path_position — у тисячних, direction і image_angle — у десятих градуса (без %f: правило float);
                 * id і ang — у кінці, щоб не змінювати розбір старих полів */
                printf("[trace] f=%ld %s x=", gm_state.frame, s_trace_obj);
                print_coord_milli(in->x);
                printf(" y=");
                print_coord_milli(in->y);
                printf(" spr=%d img=%d path=%d ppos=%d dir=%d pers=%d obj=%s id=%d ang=%d\n",
                       in->sprite_index, (int)(in->image_index * 100),
                       (int)in->path_index, (int)(in->path_position * 1000), (int)(in->direction * 10), in->persistent,
                       gm_objects[in->object].name, in->id, (int)(in->image_angle * 10));
                if (!s_trace_all) break;   /* типово — перший інстанс */
            }
            return;
        }
}

static void apply_input(long f) {
    GMPad pad;
    memset(&pad, 0, sizeof pad);
    pad.connected = 1;
    si_apply(f, &pad);
    if ((s_autoA && f > 0 && (f % s_autoA) < 2) || dc_story_hold()) pad.buttons |= 0x1000;
    gm_pad = pad;
}

GMValue gmb_ds_list_create(GMCtx *, int, const GMValue *), gmb_ds_list_add(GMCtx *, int, const GMValue *),
        gmb_ds_list_shuffle(GMCtx *, int, const GMValue *), gmb_ds_list_find_value(GMCtx *, int, const GMValue *),
        gmb_ds_list_destroy(GMCtx *, int, const GMValue *), gmb_ds_list_sort(GMCtx *, int, const GMValue *);
GMValue gmb_path_add(GMCtx *, int, const GMValue *), gmb_path_start(GMCtx *, int, const GMValue *),
        gmb_path_end(GMCtx *, int, const GMValue *), gmb_path_exists(GMCtx *, int, const GMValue *),
        gmb_path_get_length(GMCtx *, int, const GMValue *), gmb_mp_grid_create(GMCtx *, int, const GMValue *),
        gmb_mp_grid_path(GMCtx *, int, const GMValue *), gmb_collision_line(GMCtx *, int, const GMValue *),
        gmb_move_bounce_solid(GMCtx *, int, const GMValue *);

/* --selftest: семантика рантайму, яку не видно з транспільованого фрагмента (потрібні інстанси й дані гри).
 * Вивід — цілі числа, очікування — у tools/gmlc/tests/test_runtime_smoke.py з посиланням на OpenGMK. */
static int run_selftest(void) {
    static const float v[] = { 2.5f, 3.5f, 7.4f, 7.5f, 7.6f, 0.5f, 1.5f, -1.0f, 60.0f };
    GMInstance *in = gm_instance_nth(0);
    unsigned k;
    if (!in) { printf("selftest: no instance\n"); return 1; }
    printf("selftest alarm:");
    for (k = 0; k < sizeof v / sizeof v[0]; k++) {
        gm_iset2(in, GMV_alarm, gm_num(0), gm_num(3), gm_num((gm_real)v[k]));
        printf(" %d", (int)gm_iget2(in, GMV_alarm, gm_num(0), gm_num(3)).r);
    }
    printf("\n");
    {   /* sprite_index: скидання image_index (OpenGMK set_sprite_index) */
        int one = -1, many = -1, i;
        for (i = 0; i < gm_sprite_count; i++) {
            if (!gm_sprites[i].name) continue;
            if (one < 0 && gm_sprites[i].frames == 1) one = i;
            if (many < 0 && gm_sprites[i].frames >= 4) many = i;
        }
        printf("selftest sprite_index:");
        gm_iset(in, GMV_sprite_index, gm_num(many)); gm_iset(in, GMV_image_index, gm_num((gm_real)2.5f));
        gm_iset(in, GMV_sprite_index, gm_num(many));               /* 2 < кадрів — лишається */
        printf(" %d", (int)(gm_iget(in, GMV_image_index).r * 10));
        gm_iset(in, GMV_sprite_index, gm_num(one));                /* 1 кадр <= floor(2.5) — скидається */
        printf(" %d", (int)(gm_iget(in, GMV_image_index).r * 10));
        gm_iset(in, GMV_image_index, gm_num((gm_real)0.5f));
        gm_iset(in, GMV_sprite_index, gm_num(one));                /* 1 > floor(0.5) = 0 — лишається */
        printf(" %d", (int)(gm_iget(in, GMV_image_index).r * 10));
        gm_iset(in, GMV_sprite_index, gm_num(-1));                 /* неіснуючий: 0 кадрів <= 0 — скидається */
        printf(" %d\n", (int)(gm_iget(in, GMV_image_index).r * 10));
    }
    {   /* ds_list_shuffle з відомим зерном (OpenGMK kernel.rs ds_list_shuffle) */
        GMCtx c;
        GMValue a[7], id;
        int i;
        memset(&c, 0, sizeof c);
        c.self = in; c.other = in;
        id = gmb_ds_list_create(&c, 0, a);
        a[0] = id;
        for (i = 0; i < 6; i++) a[i + 1] = gm_num((gm_real)i);
        gmb_ds_list_add(&c, 7, a);
        gm_state.rand_seed = 12345u;
        gmb_ds_list_shuffle(&c, 1, a);
        printf("selftest shuffle:");
        for (i = 0; i < 6; i++) { a[1] = gm_num((gm_real)i); printf(" %d", (int)gmb_ds_list_find_value(&c, 2, a).r); }
        printf(" seed=%u\n", (unsigned)gm_state.rand_seed);
        gmb_ds_list_destroy(&c, 1, a);
    }
    {   /* ds_list_sort: зростання / спадання, дійсне < рядок (OpenGMK ds::cmp) */
        static const float sv_vals[] = { 5.0f, -2.0f, 9.5f, 0.0f, 5.0f, 3.25f };
        GMCtx c;
        GMValue a[8], id, sv;
        int i, pass;
        memset(&c, 0, sizeof c);
        c.self = in; c.other = in;
        id = gmb_ds_list_create(&c, 0, a);
        a[0] = id;
        for (i = 0; i < 6; i++) a[i + 1] = gm_num((gm_real)sv_vals[i]);
        sv = gm_str_lit(0);
        a[7] = sv;
        gmb_ds_list_add(&c, 8, a);
        for (pass = 0; pass < 2; pass++) {
            a[1] = gm_num((gm_real)(pass == 0));
            gmb_ds_list_sort(&c, 2, a);
            printf(pass == 0 ? "selftest sort asc:" : "selftest sort desc:");
            for (i = 0; i < 7; i++) {
                GMValue r;
                a[1] = gm_num((gm_real)i);
                r = gmb_ds_list_find_value(&c, 2, a);
                if (r.s) printf(" S"); else printf(" %d", (int)(r.r * 100));
            }
            printf("\n");
        }
        a[0] = id;
        gmb_ds_list_destroy(&c, 1, a);
    }
    {   /* шляхи й mp_grid з інстансом (раннер GM 7.0, docs/GM7_RUNNER.md, розділи 4 і 7) */
        GMCtx c;
        GMValue a[7], pid, r;
        GMPath *p;
        int steps = 0, ev = 0, idx, err0;
        memset(&c, 0, sizeof c);
        c.self = in; c.other = in;
        pid = gmb_path_add(&c, 0, a);
        printf("selftest path_add: %d\n", (int)pid.r);
        gm_iset(in, GMV_path_position, gm_num((gm_real)1.5f));
        printf("selftest path_position clamp: %d", (int)(gm_iget(in, GMV_path_position).r * 1000));
        gm_iset(in, GMV_path_position, gm_num((gm_real)-0.5f));
        printf(" %d\n", (int)(gm_iget(in, GMV_path_position).r * 1000));
        for (idx = 0; idx < 6; idx++) a[idx] = gm_num((gm_real)(idx < 2 ? 0 : idx < 4 ? 4 : 16));
        r = gmb_mp_grid_create(&c, 6, a);
        /* координати округлюються (Round, банківське): 2.5 → 2, 3.5 → 4, 40.5 → 40 */
        a[0] = r; a[1] = pid; a[2] = gm_num((gm_real)2.5f); a[3] = gm_num((gm_real)3.5f);
        a[4] = gm_num((gm_real)40.5f); a[5] = gm_num(40); a[6] = gm_num(1);
        r = gmb_mp_grid_path(&c, 7, a);
        p = gm_path_get((int)pid.r);
        printf("selftest mp_grid_path: %d n=%d", (int)r.r, p ? p->npts : -1);
        for (idx = 0; p && idx < p->npts; idx++) printf(" %d,%d", (int)p->pts[idx].x, (int)p->pts[idx].y);
        printf(" len=%d\n", (int)(gmb_path_get_length(&c, 1, &pid).r * 1000));
        in->x = 100; in->y = 100; gm_bbox_dirty(in);
        a[0] = pid; a[1] = gm_num(2); a[2] = gm_num(0); a[3] = gm_num(1);
        gmb_path_start(&c, 4, a);
        printf("selftest path_start: idx=%d x=%d y=%d pos=%d spd=%d\n", (int)in->path_index, (int)in->x, (int)in->y,
               (int)(in->path_position * 1000), (int)in->path_speed);
        ev = gm_path_step(in);
        steps = 1;
        printf("selftest path step1: x=%d y=%d dir=%d speed=%d h=%d ev=%d\n", (int)(in->x * 1000), (int)(in->y * 1000),
               (int)(in->direction * 10), (int)(in->speed * 1000), (int)(in->hspeed * 1000), ev);
        while (!ev && steps < 1000) { ev = gm_path_step(in); steps++; }
        printf("selftest path end: steps=%d idx=%d pos=%d x=%d y=%d\n", steps, (int)in->path_index,
               (int)(in->path_position * 1000), (int)(in->x * 1000), (int)(in->y * 1000));
        a[0] = pid; a[1] = gm_num(2); a[2] = gm_num(0); a[3] = gm_num(0);   /* відносний: від поточної позиції */
        gmb_path_start(&c, 4, a);
        gm_path_step(in);
        printf("selftest path relative: idx=%d x=%d y=%d\n", (int)in->path_index, (int)(in->x * 1000), (int)(in->y * 1000));
        gmb_path_end(&c, 0, a);
        printf("selftest path_end: idx=%d pos=%d spd=%d\n", (int)in->path_index, (int)(in->path_position * 1000),
               (int)in->path_speed);
        a[0] = gm_num(0); r = gmb_path_exists(&c, 1, a);
        printf("selftest path_exists: %d", (int)r.r);
        r = gmb_path_exists(&c, 1, &pid); printf(" %d", (int)r.r);
        a[0] = gm_num(99); r = gmb_path_get_length(&c, 1, a); printf(" len99=%d\n", (int)r.r);
        err0 = gm_state.errors;
        a[0] = gm_num(0); a[1] = gm_num(99);
        r = gmb_mp_grid_path(&c, 7, a);
        printf("selftest mp_grid_path nopath: %d errors=%d\n", (int)r.r, gm_state.errors - err0);
    }
    {   /* collision_line (раннер 0x4ae540 / 0x4a6f80): піксельний спрайт objPlant, відрізки з кінцями кратними 1/4,
         * зокрема вертикальні й горизонтальні; еталон — tools/gmlc/tests/test_runtime_smoke.py (float32 як тут) */
        static const float cfg[2][3] = { { 0.0f, 1.0f, 1.0f }, { 1.3f, 2.0f, 1.0f } };   /* image_index, xscale, yscale */
        GMCtx c;
        GMValue a[7];
        GMInstance *pl = gm_instance_create(300, 300, dc_obj_by_name("objPlant"));
        unsigned seed = 12345u;
        int it_k, q;
        memset(&c, 0, sizeof c);
        c.self = c.other = in;
        for (q = 0; q < 2 && pl; q++) {
            const GMSpriteDef *sp;
            gm_iset(pl, GMV_image_index, gm_num((gm_real)cfg[q][0]));
            gm_iset(pl, GMV_image_angle, gm_num(0));
            gm_iset(pl, GMV_image_xscale, gm_num((gm_real)cfg[q][1]));
            gm_iset(pl, GMV_image_yscale, gm_num((gm_real)cfg[q][2]));
            gm_update_bbox(pl);
            sp = &gm_sprites[pl->mask_index >= 0 ? pl->mask_index : pl->sprite_index];
            printf("selftest line_inst %d %s %d %d %d %d %d %d %d %d\n", q, sp->name, (int)pl->x, (int)pl->y,
                   pl->bbox_left, pl->bbox_top, pl->bbox_right, pl->bbox_bottom, (int)(pl->image_index * 10),
                   (int)(pl->image_xscale * 100));
            for (it_k = 0; it_k < 300; it_k++) {
                int lv[4], j, hp, hb;
                for (j = 0; j < 4; j++) {
                    int lo = (j & 1 ? pl->bbox_top : pl->bbox_left) - 10, hi = (j & 1 ? pl->bbox_bottom : pl->bbox_right) + 10;
                    seed = seed * 1103515245u + 12345u;
                    lv[j] = lo * 4 + (int)((seed >> 8) % (unsigned)((hi - lo) * 4 + 1));
                }
                if (it_k % 10 == 3) lv[2] = lv[0];   /* вертикальний */
                if (it_k % 10 == 7) lv[3] = lv[1];   /* горизонтальний */
                for (j = 0; j < 4; j++) a[j] = gm_num((gm_real)lv[j] / 4);
                a[4] = gm_num((gm_real)pl->id); a[5] = gm_num(1); a[6] = gm_num(0);
                hp = (int)gmb_collision_line(&c, 7, a).r != GM_NOONE;
                a[5] = gm_num(0);
                hb = (int)gmb_collision_line(&c, 7, a).r != GM_NOONE;
                printf("selftest line %d %d %d %d %d %d %d\n", q, lv[0], lv[1], lv[2], lv[3], hp, hb);
            }
        }
        a[0] = gm_num(0); a[1] = gm_num(0); a[2] = gm_num(1); a[3] = gm_num(1);   /* noone; notme; self/other */
        a[4] = gm_num(-4); a[5] = gm_num(1); a[6] = gm_num(1);
        printf("selftest line_misc: %d", (int)gmb_collision_line(&c, 7, a).r);
        if (pl) {
            c.self = pl;
            a[0] = gm_num(pl->x - 30); a[1] = gm_num(pl->y); a[2] = gm_num(pl->x + 30); a[3] = gm_num(pl->y + 1);
            a[4] = gm_num((gm_real)dc_obj_by_name("objPlant")); a[5] = gm_num(0); a[6] = gm_num(1);
            printf(" notme=%d", (int)gmb_collision_line(&c, 7, a).r);
            a[6] = gm_num(0);
            printf(" self=%d\n", (int)gmb_collision_line(&c, 7, a).r == pl->id);
            gm_instance_destroy(pl);
        } else printf("\n");
    }
    {   /* move_bounce_solid (раннер 0x4d8288): дві стіни objWallHeavyV — маска непрозорий прямокутник, тож колізія =
         * перетин bbox; еталон — у тесті. Цілі швидкості: bbox зсувається точно. */
        GMCtx c;
        GMValue a[1];
        GMInstance *w = gm_instance_create(200, 200, dc_obj_by_name("objWallHeavyV"));
        GMInstance *m = gm_instance_create(200, 200, dc_obj_by_name("objWallHeavyV"));
        int bk, dl, dr, dt, db;
        memset(&c, 0, sizeof c);
        gm_iset(m, GMV_solid, gm_num(0));
        gm_update_bbox(w);
        gm_update_bbox(m);
        dl = m->bbox_left - 200; dr = m->bbox_right - 200; dt = m->bbox_top - 200; db = m->bbox_bottom - 200;
        printf("selftest bounce_wall %d %d %d %d\n", w->bbox_left, w->bbox_top, w->bbox_right, w->bbox_bottom);
        for (bk = 0; bk < 6; bk++) {
            /* x, y, xprevious, yprevious, hspeed, vspeed */
            int x = 200, y = 200, px, py, h = 0, vv = 0;
            switch (bk) {
            case 0: x = w->bbox_left - 1 - dr; h = 3; vv = 1; break;                           /* зліва впритул */
            case 1: y = w->bbox_top - 1 - db; h = 1; vv = 3; break;                            /* згори впритул */
            case 2: x = w->bbox_left - 2 - dr; y = w->bbox_top - 2 - db; h = 3; vv = 3; break; /* кут */
            case 3: x = w->bbox_left - 2 - dr; y = w->bbox_top - 2 - db; h = 3; vv = -3; break; /* повз кут */
            case 4: x = 200; y = 200; h = 3; vv = 0; break;                                    /* усередині */
            default: x = 400; y = 400; h = 2; vv = 2; break;                                   /* далеко */
            }
            px = bk == 4 ? w->bbox_left - 1 - dr : x;
            py = y;
            gm_iset(m, GMV_x, gm_num((gm_real)x)); gm_iset(m, GMV_y, gm_num((gm_real)y));
            gm_iset(m, GMV_xprevious, gm_num((gm_real)px)); gm_iset(m, GMV_yprevious, gm_num((gm_real)py));
            gm_set_hvspeed(m, (gm_real)h, (gm_real)vv);
            c.self = c.other = m;
            a[0] = gm_num(0);
            gmb_move_bounce_solid(&c, 1, a);
            printf("selftest bounce %d %d %d %d %d %d %d -> %d %d %d %d\n", bk, x, y, px, py, h, vv, (int)m->x, (int)m->y,
                   gm_round_int(m->hspeed), gm_round_int(m->vspeed));
        }
        printf("selftest bounce_mask %d %d %d %d\n", dl, dt, dr, db);
        gm_instance_destroy(m);
        gm_instance_destroy(w);
    }
    return 0;
}

static char *dup_arg(const char *a) {
    size_t n = strlen(a) + 1;
    char *c = (char *)malloc(n);
    if (c) memcpy(c, a, n);
    return c ? c : (char *)a;
}

/* game_restart (gm_restart_seed_fn): інструмент — те саме фіксоване зерно, що на старті (детермінізм); запис / відтворення —
 * рядок R (input_record.c) */
static unsigned restart_seed(void) { return ir_restart_seed(gm_init_seed); }

int main(int argc, char **argv) {
    unsigned seed = 0;
    long draw_stats_f = -1;
    int masks_z = 0, selftest = 0;
    long mem_stat_f = -1, save_f = -1, load_f = -1;
    unsigned save_seed = 0;
    long restart_f = -1, rr_every = 0, rr_from = 0, ld_every = 0, ld_from = 0;
    long goto_f = -1, prof_from = -1, prof_to = -1, hash_from = -1, hash_to = -1;
    unsigned hash_acc = 0;
    long hash_every = 0;   /* --hash-every N: хеш стану після кожного N-го кадру (рядки shash, tools/shash_diff.py) */
    char goto_room[64] = "";
    int frames = 600, k, last_room = -1, a;
    const char *gset[8];
    int ngset = 0;
    const char *start_room = 0;
    for (a = 1; a < argc; a++) {
        if (!strcmp(argv[a], "--press") && a + 1 < argc) si_parse(dup_arg(argv[++a]));   /* копія: si_parse змінює рядок, а заголовок --record пише argv */
        else if (!strcmp(argv[a], "--autoA") && a + 1 < argc) s_autoA = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--layout") && a + 1 < argc) gm_pad_layout = !strcmp(argv[++a], "ps") ? GM_LAYOUT_PS : GM_LAYOUT_EXE;
        else if (!strcmp(argv[a], "--room") && a + 1 < argc) start_room = argv[++a];
        else if (!strcmp(argv[a], "--gset") && a + 1 < argc && ngset < 8) gset[ngset++] = argv[++a];   /* --gset title=THE METRO */
        else if (!strcmp(argv[a], "--quiet")) gm_log_unimplemented = 0;
        else if (!strcmp(argv[a], "--lang") && a + 1 < argc) a++;   /* si_lang */
        else if (!strcmp(argv[a], "--lang-log")) gm_lang_log = 1;
        else if (!strcmp(argv[a], "--hash") && a + 1 < argc) sscanf(argv[++a], "%ld-%ld", &hash_from, &hash_to);
        else if (!strcmp(argv[a], "--hash-every") && a + 1 < argc) hash_every = atol(argv[++a]);
        else if (!strcmp(argv[a], "--prof") && a + 1 < argc) sscanf(argv[++a], "%ld-%ld", &prof_from, &prof_to);
        else if (!strcmp(argv[a], "--gc-stress")) gm_str_gc_stress = 1;   /* збирання рядків щокадру (перевірка коренів) */
        else if (!strcmp(argv[a], "--selftest")) selftest = 1;   /* перевірки рантайму на справжніх даних гри (тести) */
        else if (!strcmp(argv[a], "--masks-z")) masks_z = 1;   /* стиснуті маски, як на PS2 */
        else if (!strcmp(argv[a], "--draw-stats") && a + 1 < argc) draw_stats_f = atol(argv[++a]);   /* квади кадру F */
        else if (!strcmp(argv[a], "--logo")) gm_upd_logo = 1;   /* заставка Abstraction Games, як на консолі (D-94) */
        else if (!strcmp(argv[a], "--goto") && a + 1 < argc) {   /* --goto 340:rmSequence2 — як у hm_sdl (після меню) */
            char *c = strchr(argv[++a], ':');
            if (c) { goto_f = atol(argv[a]); strncpy(goto_room, c + 1, 63); }
        }
        else if (!strcmp(argv[a], "--carry") && a + 1 < argc) dc_parse(argv[++a]);   /* --carry 400:rmTrainstationDownstairs */
        else if (!strcmp(argv[a], "--leave") && a + 1 < argc) dc_parse_leave(argv[++a]);   /* те саме без допомоги інструмента (debug_carry.c) */
        else if (!strcmp(argv[a], "--story")) dc_story();   /* від меню до титрів без ворогів (debug_carry.c) */
        else if (!strcmp(argv[a], "--rec-ver") && a + 1 < argc) gm_rec_ver = atoi(argv[++a]);   /* поведінка запису вводу версії N (hm_rec, hm_upd) */
        else if (!strcmp(argv[a], "--trace") && a + 1 < argc) s_trace_obj = argv[++a];
        else if (!strcmp(argv[a], "--trace-all")) s_trace_all = 1;
        else if (!strcmp(argv[a], "--seed") && a + 1 < argc) seed = (unsigned)strtoul(argv[++a], 0, 10);   /* R1.8.8 */
        else if (!strcmp(argv[a], "--restart-at") && a + 1 < argc) restart_f = atol(argv[++a]);   /* game_restart у кадрі F (тести) */
        else if (!strcmp(argv[a], "--load-every") && a + 1 < argc) {   /* game_load чекпойнта гри (scrCheckpoint: \\tempsave.sav) кожні N кадрів від F — рестарт після смерті (R1.9.3, «N[:F]») */
            const char *c = strchr(argv[++a], ':');
            ld_every = atol(argv[a]);
            ld_from = c ? atol(c + 1) : ld_every;
        }
        else if (!strcmp(argv[a], "--room-restart-every") && a + 1 < argc) {   /* room_restart кожні N кадрів від F (R1.9.3, «N[:F]») */
            const char *c = strchr(argv[++a], ':');
            rr_every = atol(argv[a]);
            rr_from = c ? atol(c + 1) : rr_every;
        }
        else if (!strcmp(argv[a], "--obj-log") && a + 1 < argc) ol_parse(argv[++a]);   /* debug_objlog.c */
        else if (!strcmp(argv[a], "--dump") && a + 1 < argc) s_dump_at = atol(argv[++a]);
        else if (!strcmp(argv[a], "--dump-vars") && a + 1 < argc) s_dump_vars_at = atol(argv[++a]);
        else if (!strcmp(argv[a], "--path-stat")) s_path_stat = 1;
        else if (!strcmp(argv[a], "--mem-stat") && a + 1 < argc) mem_stat_f = atol(argv[++a]);   /* бюджет RAM (R1.8.6) */
        /* R1.8.6: game_save перед кадром F (хеш стану в цю мить) і game_load на кадрі F (діє в кінці кадру; хеш після —
         * із зерном генератора на момент збереження: генератор GM 7.0 у знімок не входить) */
        else if (!strcmp(argv[a], "--save-at") && a + 1 < argc) save_f = atol(argv[++a]);
        else if (!strcmp(argv[a], "--load-at") && a + 1 < argc) load_f = atol(argv[++a]);
        else if (!strcmp(argv[a], "--snd-log")) s_snd_log = 1;
        else if (!strcmp(argv[a], "--wav") && a + 1 < argc) { s_wav_on = au_init("build/game") && au_wav_open(argv[++a]); if (!s_wav_on) return 1; }
        else if (!strcmp(argv[a], "--save") && a + 1 < argc) ir_save_open(argv[++a]);
        else if (!strcmp(argv[a], "--record") && a + 1 < argc) { if (!ir_record_open(argv[++a], argc, argv)) return 1; }
        else if (!strcmp(argv[a], "--replay") && a + 1 < argc) { if (!ir_replay_open(argv[++a])) return 1; }
        else if (!strcmp(argv[a], "--trace-frames") && a + 1 < argc) sscanf(argv[++a], "%ld-%ld", &s_trace_from, &s_trace_to);
        else frames = atoi(argv[a]);
    }
    gm_masks = load_file("build/game/masks.bin");
    if (!gm_masks) fprintf(stderr, "[pc] WARNING: build/game/masks.bin not found — precise masks disabled\n");
    if (masks_z) { gm_masks_z = load_file("build/game/masks_z.bin"); gm_masks = 0; }   /* шлях PS2 (перевірка) */
    /* DEVIATION(D-46): на PS2 немає Steam, керування — геймпад: маркери, які на ПК створює
     * лаунчер / налаштування гри (steamoff — пропуск питання Steamworks, xbox — режим геймпада). */
    gm_vfs_put("steamoff", "", 0);
    gm_vfs_put("xbox", "", 0);
    gm_music_hook = music_log;
    gm_audio_hook = audio_hook;
    gm_pad.connected = 1;
    gm_init_seed = ir_seed(seed);   /* інструмент: типово 0 (детермінізм); --replay — записане */
    gm_restart_seed_fn = restart_seed;   /* game_restart: те саме фіксоване зерно (детермінізм) */
    si_lang(argc, argv);
    gm_init();
    if (selftest) return run_selftest();
    for (k = 0; k < ngset; k++) if (!gm_debug_gset(gset[k])) fprintf(stderr, "--gset %s: не задано\n", gset[k]);
    if (start_room) {
        for (k = 0; k < gm_room_count; k++)
            if (gm_rooms[k].name && strcmp(gm_rooms[k].name, start_room) == 0) { gm_goto_room(k); break; }
    }
    for (k = 0; k < frames; k++) {
        if (gm_state.room != last_room) {
            printf("[pc] frame %ld: room %d %s, instances %d\n", gm_state.frame, gm_state.room,
                   gm_rooms[gm_state.room].name, gm_instance_count_total());
            last_room = gm_state.room;
        }
        if (gm_state.frame == goto_f && dc_room_by_name(goto_room) >= 0) gm_goto_room(dc_room_by_name(goto_room));
        dc_frame();   /* --carry (debug_carry.c) */
        apply_input(gm_state.frame);
        if (gm_state.frame == save_f) {
            gm_game_save("\\dbgsave.sav");
            save_seed = gm_state.rand_seed;
            printf("[pc] game_save frame %ld room %s: state-hash %08x\n", gm_state.frame, gm_rooms[gm_state.room].name,
                   gm_state_hash());
        }
        if (gm_state.frame == load_f) gm_game_load("\\dbgsave.sav");
        if (ld_every > 0 && gm_state.frame >= ld_from && (gm_state.frame - ld_from) % ld_every == 0)
            gm_game_load("\\tempsave.sav");
        ir_frame(gm_state.frame);   /* --record / --replay (input_record.h) */
        if (gm_state.frame == restart_f) gm_state.pending_room = -3;   /* як gmb_game_restart */
        if (rr_every > 0 && gm_state.frame >= rr_from && (gm_state.frame - rr_from) % rr_every == 0)
            gm_goto_room(gm_state.room);   /* як gmb_room_restart */
        if (gm_state.frame == draw_stats_f) {
            memset(gm_draw_stats_kind, 0, sizeof gm_draw_stats_kind);
            gm_draw_stats_on = 1;
        }
        if (gm_state.frame == prof_from) gm_prof_clock = prof_ns;
        gm_frame();
        if (s_wav_on) { au_commit(); au_wav_frame(); }
        if (gm_prof_clock && gm_state.frame == prof_to) {
            gm_prof_report(gm_state.frame, (unsigned)(prof_to - prof_from), prof_ns_to_us, 25);
            gm_prof_clock = 0;
        }
        if (gm_draw_stats_on) {
            int q, best;
            gm_draw_stats_on = 0;
            printf("[pc] draw-stats f=%ld sprite=%u background/tile=%u font=%u surface=%u\n", draw_stats_f,
                   gm_draw_stats_kind[0], gm_draw_stats_kind[1], gm_draw_stats_kind[2], gm_draw_stats_kind[3]);
            for (q = 0; q < 15; q++) {
                int z;
                best = -1;
                for (z = 0; z < 4096 && z < gm_sprite_count; z++) if (gm_draw_stats_spr[z] && (best < 0 || gm_draw_stats_spr[z] > gm_draw_stats_spr[best])) best = z;
                if (best < 0) break;
                printf("[pc]   %5u  %s\n", gm_draw_stats_spr[best], gm_sprites[best].name);
                gm_draw_stats_spr[best] = 0;
            }
        }
        if (hash_every > 0 && (gm_state.frame - 1) % hash_every == 0)   /* стан після кадру f */
            printf("[pc] shash f=%ld h=%08x\n", gm_state.frame - 1, gm_state_hash());
        if (hash_from >= 0 && gm_state.frame > hash_from && gm_state.frame <= hash_to + 1) {   /* стан після кадрів F0..F1 */
            hash_acc = hash_acc * 31u + gm_state_hash();
            if (gm_state.frame == hash_to + 1) printf("[pc] state-hash frames %ld-%ld: %08x\n", hash_from, hash_to, hash_acc);
        }
        if (load_f >= 0 && gm_state.frame == load_f + 1) {
            unsigned saved_seed = gm_state.rand_seed;
            gm_state.rand_seed = save_seed;
            printf("[pc] game_load frame %ld room %s: state-hash %08x\n", gm_state.frame - 1,
                   gm_rooms[gm_state.room].name, gm_state_hash());
            gm_state.rand_seed = saved_seed;
        }
        trace();
        path_stat();
        if (gm_state.frame == mem_stat_f) {
            int ni;
            long nc, ns;
            gm_mem_stat(&ni, &nc, &ns);
            printf("[pc] mem-stat frame %ld room %s: instances %d, array cells %ld, live string bytes %lu, set vars %ld\n",
                   gm_state.frame, gm_rooms[gm_state.room].name, ni, nc, gm_str_live_bytes(), ns);
        }
        dump();
        dump_vars();
        if (gm_state.pending_room == -2) { printf("[pc] game_end\n"); break; }
    }
    if (s_path_stat)
        printf("[pc] path-stat: frames on path %ld, max simultaneous %d, first frame %ld obj %s\n", s_ps_frames,
               s_ps_max, s_ps_first, s_ps_first_obj >= 0 ? gm_objects[s_ps_first_obj].name : "-");
    printf("[pc] strings: live %lu B, allocated %lu KB, gc runs %lu\n", gm_str_live_bytes(), gm_str_total_bytes / 1024,
           gm_str_gc_runs);
    { int gn; unsigned long gb = gm_grid_mem(&gn); printf("[pc] mp_grid: %d live, %lu KB\n", gn, gb / 1024ul); }
    { int pn; unsigned long pb = gm_path_mem(&pn); printf("[pc] paths: %d live, %lu KB\n", pn, pb / 1024ul); }
    printf("[pc] alloc failures: %lu (last: %s)\n", gm_alloc_fail_count(), gm_alloc_fail_last());
    ir_close();
    if (s_wav_on) { au_wav_close(); au_print_stats("[pc]"); }
    printf("[pc] screen_refresh: %ld presents, sleep %lu us\n", gm_refresh_count, gm_sleep_us_total);
    printf("[pc] done: %ld frames, room %s, instances %d, runtime errors %d\n", gm_state.frame,
           gm_rooms[gm_state.room].name, gm_instance_count_total(), gm_state.errors);
    return 0;
}
