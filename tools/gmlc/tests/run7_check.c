/* run7_check.c — обв'язка test_run7.py: семантика раннера GM 7.0 (GM_RUN7; docs/GM7_RUNNER.md, розділ 13) у справжньому коді гри.
 *   run7_check СЦЕНА ВЕРСІЯ     — ВЕРСІЯ: як у запису вводу (18 — колишня семантика, 1000 — жива гра)
 * Інструмент лише ставить об'єкти на місце; події, скрипти й рантайм — справжні. */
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
static int obj(const char *s) {
    int k = dc_obj_by_name(s);
    if (k < 0) { printf("no object %s\n", s); exit(3); }
    return k;
}
static int spr(const char *n) {
    int s;
    for (s = 0; s < gm_sprite_count; s++) if (gm_sprites[s].name && !strcmp(gm_sprites[s].name, n)) return s;
    printf("no sprite %s\n", n);
    exit(3);
}
static int var(const char *n) {
    int k;
    for (k = 0; k < GM_INST_VAR_COUNT; k++) if (gm_inst_var_names[k] && !strcmp(gm_inst_var_names[k], n)) return k;
    printf("no variable %s\n", n);
    exit(3);
}
static GMInstance *first(const char *o) {
    GMIter it;
    gm_iter_identity(&it, obj(o));
    return gm_iter_next(&it);
}
static int count(const char *o) {
    GMIter it;
    int n = 0;
    gm_iter_identity(&it, obj(o));
    while (gm_iter_next(&it)) n++;
    return n;
}
static void run(int n, unsigned buttons) {
    for (; n > 0; n--) { dc_frame(); gm_pad.buttons = buttons; gm_frame(); }
}
static GMInstance *make(const char *o, double x, double y) { return gm_instance_create((gm_real)x, (gm_real)y, obj(o)); }
static void destroy(GMInstance *in) {
    GMCtx c;
    memset(&c, 0, sizeof c);
    c.self = c.other = in;
    gmb_instance_destroy(&c, 0, 0);
}
static void kill_all(const char *o) {
    GMInstance *in;
    while ((in = first(o))) destroy(in);
}
static GMInstance *level(const char *room) {
    int k;
    gm_goto_room(dc_room_by_name(room));
    run(5, 0);
    for (k = 0; k < 40 && first("objMaskMenu"); k++) { run(2, GM_PAD_A); run(10, 0); }
    run(60, 0);
    if (!first("objPlayer")) { printf("no player in %s\n", gm_rooms[gm_state.room].name); exit(3); }
    return first("objPlayer");
}
static double call2(GMBuiltinFn fn, double a, double b) {
    GMValue v[2];
    GMCtx c;
    memset(&c, 0, sizeof c);
    v[0] = gm_num((gm_real)a);
    v[1] = gm_num((gm_real)b);
    return (double)fn(&c, 2, v).r;
}
static void put(const char *name, double v) { printf("%s=%ld\n", name, (long)(v < 0 ? v * 1e6 - 0.5 : v * 1e6 + 0.5)); }   /* мільйонні */

/* lengthdir_x / _y (0x5536a8, 0x553734), швидкість і кут (0x4ac618, 0x4acab4, 0x4aca48, 0x4ad780), point_direction (0x5535c0) */
static void numbers(void) {
    GMInstance *in = make("objWeapon", 50, 50);
    int k, bad = 0;
    for (k = 0; k < 16; k++) {   /* уздовж осей і діагоналей «цілий» катет — рівно цілий */
        double x = call2(gmb_lengthdir_x, 100, k * 90), y = call2(gmb_lengthdir_y, 100, k * 90);
        bad += x != (k % 4 == 0 ? 100 : k % 4 == 2 ? -100 : 0) || y != (k % 4 == 1 ? -100 : k % 4 == 3 ? 100 : 0);
    }
    printf("axis_bad=%d\n", bad);
    put("near", call2(gmb_lengthdir_x, 5.00005, 0));     /* ближче 0.0001 — ціле */
    put("far", call2(gmb_lengthdir_x, 5.0003, 0));       /* далі — як є */
    gm_set_hspeed(in, 3); gm_set_vspeed(in, (gm_real)4.00006);
    put("speed", (double)in->speed);
    gm_set_hvspeed(in, (gm_real)-0.0, 0);
    put("dir_minus0", (double)in->direction);
    gm_set_hvspeed(in, 0, 0); in->direction = 77; gm_set_hvspeed(in, 0, 0);   /* motion_add нуля: перерахунок — кут 0 */
    put("dir_zero", (double)in->direction);
    gm_set_speed(in, 2); in->hspeed = (gm_real)1.25; gm_set_speed(in, 2);     /* те саме значення — hspeed не чіпається */
    put("same_speed", (double)in->hspeed);
    gm_set_direction(in, 30); in->hspeed = (gm_real)1.25; gm_set_direction(in, 30);
    put("same_dir", (double)in->hspeed);
    printf("pdir=%d\n", gm_point_direction(7, 3, 7, 9) == 270 && gm_point_direction(7, 9, 7, 3) == 90 && gm_point_direction(7, 3, 7, 3) == 0);
}

/* списки за об'єктом: порядок with objWeapon для objWeapon (глибина 1) і нащадка objSpecificWeapon (0) */
static void order(const char *lo, const char *hi) {   /* lo — менша глибина, створюється першим */
    GMInstance *pl = level("rmTrainstationEntrance"), *a, *b, *c, *in;
    GMIter it;
    int n = 0, pa = 0, pb = 0;
    kill_all("objEnemy"); kill_all("objWeapon");
    run(3, 0);
    a = make(lo, pl->x + 300, pl->y); b = make(hi, pl->x + 340, pl->y);
    a->depth = 0; b->depth = 1;
    run(1, 0);                                  /* малювання сортує головний список */
    c = make(hi, pl->x + 380, pl->y);
    destroy(c);                                 /* хтось знищений — прибирання перебудовує списки за об'єктом */
    run(1, 0);
    gm_iter_identity(&it, obj("objWeapon"));
    while ((in = gm_iter_next(&it))) { n++; if (in == a) pa = n; if (in == b) pb = n; }
    printf("lo=%d\nhi=%d\n", pa, pb);
}
/* instance_deactivate_all(true) + instance_activate_all(): self лишився на місці, решта — після нього (0x4b061c) */
static void activate(void) {
    GMInstance *pl = level("rmTrainstationEntrance"), *in, *prev = 0;
    GMIter it;
    int n = 0, pos = 0, sorted = 1;
    gm_deactivate_all(pl);
    gm_iter_draw(&it);
    while (gm_iter_next(&it)) n++;
    printf("alone=%d\n", n);
    gm_activate_all();
    gm_iter_draw(&it);
    for (n = 0; (in = gm_iter_next(&it)) != 0; prev = in) { n++; if (in == pl) pos = n; if (prev && prev != pl && prev->depth < in->depth) sorted = 0; }
    printf("pos=%d\nall=%d\nrest_in_order=%d\n", pos, n == gm_instance_count_total(), sorted);
}
/* persistent-гравець у новій кімнаті: перед її власними інстансами тієї ж глибини чи після них (0x5401c6) */
static void persist(void) {
    GMInstance *pl = level("rmTrainstationEntrance"), *in;
    GMIter it;
    int before = 0, after = 0, seen = 0, last = gm_state.last_instance_id;
    pl->persistent = 1;
    gm_goto_room(dc_room_by_name("rmTrainstationDownstairs"));
    dc_frame(); gm_pad.buttons = 0; gm_frame();     /* наприкінці кадру — load_room */
    pl = first("objPlayer");
    gm_iter_draw(&it);
    while ((in = gm_iter_next(&it))) {
        if (in == pl) { seen = 1; continue; }
        if (in->depth != pl->depth || in->id > last) continue;   /* лише інстанси з даних кімнати */
        if (seen) after++; else before++;
    }
    printf("before=%d\nafter=%d\n", before, after);
}
/* колізія без точних масок — перетин bbox, навіть для повернутих (0x4ae83f) */
static void mask(void) {
    GMInstance *a = make("objWeapon", 100, 100), *b = make("objWeapon", 107, 107);
    int s = spr("sprWeaponMask");
    gm_iset(a, GMV_mask_index, gm_num((gm_real)s)); gm_iset(b, GMV_mask_index, gm_num((gm_real)s));
    gm_iset(a, GMV_image_angle, gm_num(45)); gm_iset(b, GMV_image_angle, gm_num(45));
    printf("precise=%d\ncorner=%d\n", gm_sprites[s].precise, gm_check_collision(a, b));
    gm_iset(b, GMV_x, gm_num(112));
    printf("apart=%d\n", gm_check_collision(a, b));
}
/* bbox (0x4ac250) на рівній половині: sprWave, y = 6.5, image_yscale = 0.06 — низ 5.5 → 6; повернутий — чотири кути за раннером */
static void bbox(void) {
    GMInstance *a = make("objWeapon", 200, 6.5);
    gm_iset(a, GMV_mask_index, gm_num((gm_real)spr("sprWave")));
    gm_iset(a, GMV_image_xscale, gm_num((gm_real)1.12));
    gm_iset(a, GMV_image_yscale, gm_num((gm_real)0.06));
    gm_iset(a, GMV_image_angle, gm_num(0));
    printf("left=%d\ntop=%d\nright=%d\nbottom=%d\n", (int)gm_iget(a, GMV_bbox_left).r, (int)gm_iget(a, GMV_bbox_top).r,
           (int)gm_iget(a, GMV_bbox_right).r, (int)gm_iget(a, GMV_bbox_bottom).r);
}
/* place_meeting після instance_destroy() у тій самій події (0x4ae7c4: позначка знищеного в обох) */
static void dead(void) {
    GMInstance *a = make("objWeapon", 100, 100), *b = make("objWeapon", 103, 100);
    GMCtx c;
    GMValue v[3];
    memset(&c, 0, sizeof c);
    c.self = c.other = a;
    v[0] = gm_num(100); v[1] = gm_num(100); v[2] = gm_num((gm_real)obj("objWeapon"));
    printf("alive=%d\n", (int)gmb_place_meeting(&c, 3, v).r);
    destroy(a);
    printf("self_dead=%d\n", (int)gmb_place_meeting(&c, 3, v).r);
    c.self = c.other = b;
    printf("target_dead=%d\n", (int)gmb_place_meeting(&c, 3, v).r);
}
/* куля в одному кадрі торкається стіни (індекс 64 / 38) і objEnemyPatrol (28): пари «власник → ціль» — спершу всі стіни кулі (8) */
static void bullet(const char *wall) {
    GMInstance *pl = level("rmTrainstationEntrance"), *b, *e, *w;
    double x, y = pl->y;
    int energie = var("energie");
    kill_all("objEnemy"); kill_all("objWeapon");
    for (x = pl->x + 60; ; x += 8) {   /* вільне місце: інших твердих поряд немає */
        GMInstance *t = make("objShell", x, y);
        int clear;
        gm_iset(t, GMV_image_xscale, gm_num(40)); gm_iset(t, GMV_image_yscale, gm_num(40));
        clear = !gm_collision_solid(t);
        destroy(t);
        if (clear) break;
        if (x > gm_state.width) { printf("no free place\n"); exit(3); }
    }
    w = make(wall, x, y - 16);
    e = make("objEnemyPatrol", x + 4, y);
    b = make("objBullet", x, y);
    gm_iset(e, energie, gm_num(50));
    gm_set_direction(b, 0); gm_set_speed(b, 1);
    printf("touch=%d\n", gm_check_collision(b, w) && gm_check_collision(b, e));
    run(1, 0);
    e = first("objEnemyPatrol");
    printf("hits=%d\nbullet=%d\n", e ? 50 - (int)gm_iget(e, energie).r : -1, count("objBullet"));
}

/* інстанс, створений у події Draw: objBossPhone після боса маєтку створює objEffectorHouse і ставить йому blackx = 0, а власний
 * Draw новачка додає 1 */
static void born(void) {
    GMInstance *pl = level("rmTrainstationEntrance"), *p, *e;
    make("objBossgun", pl->x, pl->y);
    p = make("objBossPhone", pl->x, pl->y);
    gm_iset(p, var("wait"), gm_num(0));
    run(1, 0);
    e = first("objEffectorHouse");
    printf("made=%d\nblackx=%d\n", count("objEffectorHouse"), e ? (int)gm_iget(e, var("blackx")).r : -1);
    run(1, 0);
    printf("next=%d\n", e ? (int)gm_iget(e, var("blackx")).r : -1);
}

/* ds_list_shuffle: скільки разів кроковано генератор (0x57663c) і чи всі елементи на місці; string_width("") (0x54ba0c) */
static void lists(void) {
    GMValue id = gmb_ds_list_create(0, 0, 0), v[2];
    unsigned seed = 12345, x = 12345;
    int k, n = 0, sum = 0;
    v[0] = id;
    for (k = 1; k <= 5; k++) { v[1] = gm_num((gm_real)(1 << k)); gmb_ds_list_add(0, 2, v); }
    gm_state.rand_seed = seed;
    gmb_ds_list_shuffle(0, 1, v);
    while (x != gm_state.rand_seed && n < 1000) { x = x * 0x08088405u + 1u; n++; }
    for (k = 0; k < 5; k++) { v[1] = gm_num((gm_real)k); sum += (int)gmb_ds_list_find_value(0, 2, v).r; }
    printf("steps=%d\nsum=%d\n", n, sum);
    v[0].r = 0; v[0].s = "";
    printf("empty_w=%d\nempty_h=%d\n", (int)gmb_string_width(0, 1, v).r, (int)gmb_string_height(0, 1, v).r);
}

/* контрольна точка без пам'яті (play24, 2026-12-29): рестарт не має повертати в кімнату старого знімка */
extern int gm_blob_fail;
static void save(void) {
    const char *f = "tempsave.sav";
    int a = dc_room_by_name("rmHouse1Upstairs"), b = dc_room_by_name("rmApartment1Upstairs"), e;   /* без objMaskMenu: той зберігає сам */
    unsigned long n;
    level("rmTrainstationEntrance");
    gm_goto_room(a); run(3, 0);
    gm_game_save(f);                       /* старий знімок — з a */
    gm_goto_room(b); run(3, 0);
    gm_blob_fail = 1;                      /* перша спроба не вдалась — друга, без старого знімка */
    gm_game_save(f);
    printf("used=%d\n", gm_blob_fail == 0);
    gm_goto_room(a); run(3, 0);
    gm_game_load(f); run(2, 0);
    printf("retry=%d\n", gm_state.room == b);
    gm_goto_room(a); run(3, 0);
    gm_game_save(f);
    gm_goto_room(b); run(3, 0);
    e = gm_state.errors;
    gm_blob_fail = 2;                      /* не вдалась і друга: старого немає, рестарт — та сама кімната */
    gm_game_save(f);
    printf("lost=%d gone=%d\n", gm_state.errors == e + 1, !gm_vfs_get(f, &n));
    gm_state.errors = e;
    gm_game_load(f); run(3, 0);
    printf("stay=%d\n", gm_state.room == b);
    gm_state.errors = 0;                   /* кімнати відкрито не з початку рівня: частини змінних немає */
}

int main(int argc, char **argv) {
    int k;
    if (argc < 3) return 2;
    gm_log_unimplemented = 0;
    gm_masks = load("build/game/masks.bin");
    gm_vfs_put("steamoff", "", 0);
    gm_vfs_put("xbox", "", 0);
    gm_pad.connected = 1;
    gm_pad_layout = GM_LAYOUT_PS;
    gm_rec_ver = atoi(argv[2]);
    gm_init();
    for (k = 0; k < 340; k++) run(1, k % 30 < 2 ? GM_PAD_A : 0);
    if (!strcmp(argv[1], "numbers")) numbers();
    else if (!strcmp(argv[1], "order") && argc > 4) order(argv[3], argv[4]);
    else if (!strcmp(argv[1], "activate")) activate();
    else if (!strcmp(argv[1], "persist")) persist();
    else if (!strcmp(argv[1], "mask")) mask();
    else if (!strcmp(argv[1], "lists")) lists();
    else if (!strcmp(argv[1], "bbox")) bbox();
    else if (!strcmp(argv[1], "dead")) dead();
    else if (!strcmp(argv[1], "born")) born();
    else if (!strcmp(argv[1], "save")) save();
    else if (!strcmp(argv[1], "bullet") && argc > 3) bullet(argv[3]);
    else return 2;
    printf("errors=%d\n", gm_state.errors);
    return 0;
}
