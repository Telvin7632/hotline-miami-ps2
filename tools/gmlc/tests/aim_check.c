/* aim_check.c — обв'язка test_aim.py (D-87): перемикання захопленої цілі і стрілка на краю екрана.
 *   aim_check switch   — правила вибору наступної цілі на розставлених інстансах; стік — gm_pad, скрипт — справжній транспільований
 *   aim_check arrow    — hm_lock_arrow: рамка намальованого спрайта в пікселях світу (plat_draw_quad перехоплено через --wrap) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "debug_carry.h"
#include "gm_platform.h"
#include "rt.h"
#include "gm_ids.h"

const unsigned char *gm_masks;
const unsigned char *gm_masks_z;
GMValue gmb_hm_lock_arrow(GMCtx *ctx, int argc, const GMValue *argv);
extern int (*gm_hud_crop)(int m[4]);

static int s_spr = -1, s_drawn;
static float s_x0, s_x1, s_y0, s_y1;
int __wrap_plat_draw_quad(int kind, int index, int frame, const GMVert *q) {
    int k;
    (void)frame;
    if (kind != GM_TEX_SPRITE || index != s_spr) return 0;
    s_drawn++;
    s_x0 = s_x1 = (float)q[0].x; s_y0 = s_y1 = (float)q[0].y;
    for (k = 1; k < 4; k++) {
        if ((float)q[k].x < s_x0) s_x0 = (float)q[k].x;
        if ((float)q[k].x > s_x1) s_x1 = (float)q[k].x;
        if ((float)q[k].y < s_y0) s_y0 = (float)q[k].y;
        if ((float)q[k].y > s_y1) s_y1 = (float)q[k].y;
    }
    return 1;
}
static int crop2x(int m[4]) { m[0] = 40; m[1] = 16; m[2] = 39; m[3] = 15; return 1; }   /* «ціле 2×», D-80 */
static int crop240(int m[4]) { m[0] = 40; m[1] = 7; m[2] = 39; m[3] = 8; return 1; }   /* 240p: крайні рядки ховає рамка ТВ, D-78 */
static void arrow(const char *tag, int x, int y) {
    GMValue a[2];
    GMCtx c;
    memset(&c, 0, sizeof c);
    a[0] = gm_num((gm_real)x); a[1] = gm_num((gm_real)y);
    s_drawn = 0;
    gmb_hm_lock_arrow(&c, 2, a);
    if (s_drawn) printf("%s %d %d %d %d\n", tag, (int)(s_x0 * 10 + (s_x0 < 0 ? -.5f : .5f)), (int)(s_y0 * 10 + .5f), (int)(s_x1 * 10 + .5f), (int)(s_y1 * 10 + .5f));
    else printf("%s none\n", tag);
}

static GMInstance *s_pl;
static void flick(int rx, int ry) {
    GMCtx c;
    memset(&c, 0, sizeof c);
    c.self = c.other = s_pl;
    gm_pad.rx = rx; gm_pad.ry = ry;
    gm_call_script(gms_scrUpdatedLockSwitch, &c, 0, 0);
}
static int s_id[16], s_n;
static int put(int x, int y, const char *obj) { s_id[s_n] = gm_instance_create(x, y, dc_obj_by_name(obj))->id; return s_n++; }
static void lock(int k) { char b[40]; snprintf(b, sizeof b, "enemy=%d", s_id[k]); gm_debug_gset(b); }
static int locked(void) {
    int k, v = -1;
    for (k = GM_GLOBAL_BUILTIN_COUNT; k < GM_GLOBAL_VAR_COUNT; k++)
        if (!strcmp(gm_global_var_names[k], "enemy")) v = (int)gm_gget(k).r;
    for (k = 0; k < s_n; k++) if (s_id[k] == v) return k;
    return -1;
}

int main(int argc, char **argv) {
    GMIter it;
    int k;
    if (argc < 2) return 2;
    gm_log_unimplemented = 0;
    gm_vfs_put("steamoff", "", 0);
    gm_vfs_put("xbox", "", 0);
    gm_pad.connected = 1;
    gm_pad_layout = GM_LAYOUT_PS;
    gm_init();
    for (k = 0; k < 340; k++) { dc_frame(); gm_pad.buttons = k % 30 < 2 ? GM_PAD_A : 0; gm_frame(); }
    gm_goto_room(dc_room_by_name("rmTrainstationEntrance"));
    for (k = 0; k < 200; k++) {   /* вибір маски */
        gm_iter_object(&it, dc_obj_by_name("objMaskMenu"));
        dc_frame(); gm_pad.buttons = k > 5 && k % 12 < 2 && gm_iter_next(&it) ? GM_PAD_A : 0; gm_frame();
    }
    gm_state.errors = 0;
    if (!strcmp(argv[1], "arrow")) {
        for (k = 0; k < gm_sprite_count; k++) if (gm_sprites[k].name && !strcmp(gm_sprites[k].name, "sprUpdOffscreenLock")) s_spr = k;
        gm_state.views[0].xview = 100; gm_state.views[0].yview = 50;
        for (k = 0; k < 3; k++) {
            gm_hud_crop = k == 2 ? crop240 : k ? crop2x : 0;
            arrow("center", 300, 170); arrow("edge", 450, 280);
            arrow("up", 299, -400); arrow("down", 299, 900); arrow("left", -500, 178); arrow("right", 1200, 178);
        }
        return 0;
    }
    gm_iter_object(&it, dc_obj_by_name("objPlayerMouse"));
    if (!(s_pl = gm_iter_next(&it))) return 1;
    put(10000, 10000, "objEnemy");            /* 0 — поточна */
    put(10100, 10030, "objEnemy");            /* 1 — праворуч, близько, але 30 убік від променя */
    put(10400, 10010, "objEnemyIdle");        /* 2 — праворуч, далеко, зате 10 убік */
    put(9900, 10000, "objCEO");               /* 3 — ліворуч; в exe такого не захопити */
    put(10000, 9000, "objEnemy");             /* 4 — угорі: рівно на промені */
    put(11100, 12000, "objEnemy");            /* 5 — праворуч униз, 2000 убік від променя «праворуч» */
    lock(0); flick(32767, 0); printf("right=%d", locked());
    flick(-32767, 0); printf(" held=%d", locked());                /* стік не відпущено: засувка */
    flick(0, 0); flick(-32767, 0); printf(" back=%d\n", locked());
    flick(0, 0); lock(0); flick(-32767, 0); printf("left=%d", locked());
    flick(0, 0); lock(0); flick(0, 32767); printf(" up=%d", locked());
    flick(0, 0); lock(0); flick(22500, 0); printf(" weak=%d", locked());
    flick(0, 0); lock(0); flick(20000, 22600); printf(" diag=%d\n", locked());
    flick(0, 0); lock(4); flick(0, 32767); printf("nobody=%d", locked());
    flick(0, 0); gm_debug_gset("enemy=-1234"); flick(32767, 0); printf(" unlocked=%d errors=%d\n", locked(), gm_state.errors);
    return 0;
}
