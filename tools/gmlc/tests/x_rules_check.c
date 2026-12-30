/* x_rules_check.c — обв'язка test_x_rules.py: правила × у розкладці PS (padmap.c: gm_x_rules; накладка updated.py: вікно).
 *   x_rules_check window ПРАВИЛА             — rmHotelSuite: гравець біля вікна (480, 256), × утримується; далі карнизом униз
 *   x_rules_check bash ПРАВИЛА МАСКА         — лежачий ворог під гравцем: скільки натискань × до смерті
 *   x_rules_check arrow ПРАВИЛА ОБ'ЄКТ…      — чи є значок × над стрілкою sprArrow, яку малює об'єкт
 *   x_rules_check song 1                     — Restart у меню паузи: пісня рівня після чужої, зупиненої і тієї самої
 * Код гри справжній (build/pc + build/game); інструмент лише ставить гравця на місце й натискає кнопки. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "debug_carry.h"
#include "rt.h"
#include "gm_ids.h"

const unsigned char *gm_masks;
const unsigned char *gm_masks_z;

static unsigned char *load(const char *p) {
    FILE *f = fopen(p, "rb");
    long n;
    unsigned char *b;
    if (!f) return 0;
    fseek(f, 0, SEEK_END); n = ftell(f); rewind(f);
    b = (unsigned char *)malloc((size_t)n + 1);
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = 0; }
    fclose(f);
    return b;
}
static GMInstance *first(const char *obj) {
    GMIter it;
    gm_iter_object(&it, dc_obj_by_name(obj));
    return gm_iter_next(&it);
}
static void run(int n, unsigned buttons, int ly) {
    for (; n > 0; n--) { dc_frame(); gm_pad.buttons = buttons; gm_pad.ly = ly; gm_frame(); }
}
static GMInstance *enter(const char *room, const char *mask) {
    GMInstance *pl;
    int k;
    gm_goto_room(dc_room_by_name(room));
    run(5, 0, 0);
    gm_debug_gset(mask);
    for (k = 0; k < 40 && first("objMaskMenu"); k++) { run(2, GM_PAD_A, 0); run(10, 0, 0); }   /* вибір маски */
    run(60, 0, 0);
    gm_debug_gset(mask);
    pl = first("objPlayerMouse");
    printf("room=%s player=%d menu=%d\n", gm_rooms[gm_state.room].name, pl != 0, first("objMaskMenu") != 0);
    return pl;
}
extern int gm_draw_stats_on;
extern unsigned gm_draw_stats_spr[4096];
GMValue gmb_draw_sprite_ext(GMCtx *ctx, int argc, const GMValue *argv);
static int spr_by_name(const char *n) {
    int s;
    for (s = 0; s < gm_sprite_count; s++) if (gm_sprites[s].name && !strcmp(gm_sprites[s].name, n)) return s;
    return -1;
}
static void arrow_icons(int n, char **obj) {
    int icon = spr_by_name("sprUpdCrossButton"), arrow = spr_by_name("sprArrow"), k;
    GMValue a[9];
    for (k = 0; k < n; k++) {
        GMInstance *in = gm_instance_create(0, 0, dc_obj_by_name(obj[k]));
        GMCtx c;
        memset(&c, 0, sizeof c);
        c.self = c.other = in;
        a[0] = gm_num((gm_real)arrow); a[1] = a[2] = a[3] = a[6] = gm_num(0);
        a[4] = a[5] = a[8] = gm_num(1); a[7] = gm_num(16777215);
        memset(gm_draw_stats_spr, 0, sizeof gm_draw_stats_spr);
        gm_draw_stats_on = 1;
        gmb_draw_sprite_ext(&c, 9, a);
        gm_draw_stats_on = 0;
        printf("%s=%u arrow_%s=%u\n", obj[k], gm_draw_stats_spr[icon], obj[k], gm_draw_stats_spr[arrow]);
    }
}
static void move(GMInstance *in, gm_real x, gm_real y) { gm_iset(in, GMV_x, gm_num(x)); gm_iset(in, GMV_y, gm_num(y)); }

static int s_plays;
static char s_last[96];
static void on_music(const char *op, const char *file, int id) {
    (void)id;
    if (!strcmp(op, "play")) { s_plays++; snprintf(s_last, sizeof s_last, "%s", file); }
}
static void script(GMScriptFn fn, int argc, GMValue v) {   /* скрипт гри від імені довільного інстанса */
    GMCtx c;
    memset(&c, 0, sizeof c);
    c.self = c.other = first("objEffector");
    if (!c.self) c.self = c.other = first("objEffectorHouse");
    if (!c.self) c.self = c.other = first("objTitle");
    if (!c.self) { printf("no instance to call from in %s\n", gm_rooms[gm_state.room].name); exit(3); }
    gm_call_script(fn, &c, argc, &v);
}
static GMValue str(const char *s) { GMValue v; v.r = 0; v.s = s; return v; }
static void restart(const char *tag) {   /* пауза → «вниз» (Puzzle сірий) → × */
    s_plays = 0;
    run(2, GM_PAD_START, 0); run(60, 0, 0);
    run(2, GM_PAD_DOWN, 0); run(20, 0, 0);
    run(2, GM_PAD_A, 0); run(20, 0, 0);
    printf("%s_room=%d %s_plays=%d %s_menu=%d %s_static=%d\n", tag, !strcmp(gm_rooms[gm_state.room].name, "rmTrainstationEntrance"),
           tag, s_plays, tag, first("objMaskMenu") != 0, tag, strstr(s_last, "Static") != 0);
}

int main(int argc, char **argv) {
    GMInstance *pl, *e;
    int k;
    if (argc < 3) return 2;
    gm_log_unimplemented = 0;
    gm_masks = load("build/game/masks.bin");
    gm_vfs_put("steamoff", "", 0);
    gm_vfs_put("xbox", "", 0);
    gm_pad.connected = 1;
    gm_pad_layout = GM_LAYOUT_PS;
    gm_x_rules = atoi(argv[2]);
    gm_init();
    for (k = 0; k < 340; k++) run(1, k % 30 < 2 ? GM_PAD_A : 0, 0);
    if (!strcmp(argv[1], "arrow")) arrow_icons(argc - 3, argv + 3);
    else if (!strcmp(argv[1], "song")) {
        gm_debug_gset("level=@rmTrainstationEntrance");
        gm_debug_gset("title=T"); gm_debug_gset("pretitle=P");
        gm_music_hook = on_music;
        script(gms_sxeasy_play, 1, str("\\Static.mp3"));
        gm_goto_room(dc_room_by_name("rmChapter"));                /* назва глави запам'ятовує пісню */
        for (k = 0; k < 600 && !first("objMaskMenu"); k++) run(1, 0, 0);
        for (k = 0; k < 40 && first("objMaskMenu"); k++) { run(2, GM_PAD_A, 0); run(10, 0, 0); }
        run(60, 0, 0);
        restart("same");                                           /* та сама пісня грає далі */
        for (k = 0; k < 40 && first("objMaskMenu"); k++) { run(2, GM_PAD_A, 0); run(10, 0, 0); }
        run(60, 0, 0);
        script(gms_sxeasy_play, 1, str("\\Crystals.mp3"));
        restart("other");
        for (k = 0; k < 40 && first("objMaskMenu"); k++) { run(2, GM_PAD_A, 0); run(10, 0, 0); }
        run(60, 0, 0);
        script(gms_sxeasy_stop, 0, gm_num(0));
        restart("stopped");
        printf("errors=%d\n", gm_state.errors);
    }
    else if (!strcmp(argv[1], "window")) {
        char spec[64];
        if (!enter("rmHotelEntrance", "maskindex=0")) return 1;
        snprintf(spec, sizeof spec, "%ld:rmHotelSuite", gm_state.frame + 1);   /* поверх без свого гравця: перехід кодом гри */
        dc_parse(spec);
        for (k = 0; k < 400 && strcmp(gm_rooms[gm_state.room].name, "rmHotelSuite"); k++) run(1, 0, 0);
        run(60, 0, 0);
        pl = first("objPlayerMouse");
        printf("room=%s player=%d\n", gm_rooms[gm_state.room].name, pl != 0);
        if (!pl) return 1;
        move(pl, 464, 272);
        run(1, 0, 0);
        run(20, GM_PAD_A, 0);
        printf("open=%d player=%d\n", first("objPlayerOpenWindow") != 0, first("objPlayerMouse") != 0);
        if (!first("objPlayerOpenWindow")) return 0;
        for (k = 0; k < 200 && !first("objPWalkWindow"); k++) run(1, 0, 0);
        printf("ledge=%d\n", first("objPWalkWindow") != 0);
        for (k = 0; k < 1200 && !first("objPlayerMouse"); k++) run(1, k % 20 < 3 ? GM_PAD_A : 0, -32767);   /* × — розмова objJanitorVacuum */
        pl = first("objPlayerMouse");
        printf("back=%d x=%d y=%d errors=%d\n", pl != 0, pl ? (int)pl->x : 0, pl ? (int)pl->y : 0, gm_state.errors);
    } else {
        char m[32];
        int presses = 1, held;
        snprintf(m, sizeof m, "maskindex=%d", atoi(argv[3]));
        if (!(pl = enter("rmTrainstationEntrance", m))) return 1;
        e = gm_instance_create(pl->x, pl->y, dc_obj_by_name("objKnockedOut"));
        gm_iset(e, GMV_sprite_index, gm_num((gm_real)spr_by_name("sprEGetUp")));
        run(1, 0, 0);
        run(2, GM_PAD_A, 0);
        printf("bash_after_2=%d\n", first("objEnemyBash") != 0);
        run(40, GM_PAD_A, 0);                      /* те саме утримуване × */
        held = first("objEnemyBash") != 0;
        while (first("objEnemyBash") && presses < 20) { run(15, 0, 0); run(3, GM_PAD_A, 0); presses++; run(15, 0, 0); }
        printf("held=%d presses=%d dead=%d player=%d errors=%d\n", held, presses, first("objDeadBody") != 0, first("objPlayerMouse") != 0, gm_state.errors);
    }
    return 0;
}
