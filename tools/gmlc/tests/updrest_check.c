/* updrest_check.c — обв'язка test_updated_rest.py: решта змін логіки Updated (updated_rest.py, updrest.c) у справжньому коді гри.
 *   updrest_check СЦЕНА 1|0|N [АРГУМЕНТ]    — 1: правила Updated, 0: код exe (запис вводу до версії 15), N: запис версії N,
 *                                             -1: розкладка exe, жива гра
 * Інструмент лише ставить об'єкти на місце й кличе події та скрипти гри; рахує те, що зробив її код. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "debug_carry.h"
#include "gm_platform.h"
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
static int name_id(const char *const *names, int n, const char *s) {
    int k;
    for (k = 0; k < n; k++) if (names[k] && !strcmp(names[k], s)) return k;
    printf("no name %s\n", s);
    exit(3);
}
static int var(const char *s) { return name_id(gm_inst_var_names, GM_INST_VAR_COUNT, s); }
static double get(GMInstance *in, const char *v) { return in ? (double)gm_iget(in, var(v)).r : -1; }
static void set(GMInstance *in, const char *v, double x) { gm_iset(in, var(v), gm_num((gm_real)x)); }
static double global(const char *s) { return (double)gm_gget(name_id(gm_global_var_names, GM_GLOBAL_VAR_COUNT, s)).r; }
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
static GMInstance *make(const char *o, double x, double y, const char *sprite) {
    GMInstance *in = gm_instance_create((gm_real)x, (gm_real)y, obj(o));
    if (sprite) gm_iset(in, GMV_sprite_index, gm_num((gm_real)spr(sprite)));
    return in;
}
static void event(GMInstance *self, GMInstance *other, int type, int sub) {
    GMCtx c;
    memset(&c, 0, sizeof c);
    c.self = self; c.other = other ? other : self;
    gm_event_perform(&c, type, sub);
}
static double script(GMScriptFn fn, GMInstance *self, int argc, double a) {
    GMCtx c;
    GMValue v = gm_num((gm_real)a);
    memset(&c, 0, sizeof c);
    c.self = c.other = self;
    return (double)gm_call_script(fn, &c, argc, &v).r;
}
static void kill_all(const char *o) {
    GMInstance *in;
    GMCtx c;
    while ((in = first(o))) { memset(&c, 0, sizeof c); c.self = c.other = in; gmb_instance_destroy(&c, 0, 0); }
}
/* рівень з вибраною маскою; ворогів прибрано */
static GMInstance *level(const char *room, int mask) {
    char m[32];
    int k;
    gm_goto_room(dc_room_by_name(room));
    run(5, 0);
    for (k = 0; k < 40 && first("objMaskMenu"); k++) { run(2, GM_PAD_A); run(10, 0); }
    run(60, 0);
    snprintf(m, sizeof m, "maskindex=%d", mask);
    gm_debug_gset(m);
    if (!first("objPlayer")) { printf("no player in %s\n", gm_rooms[gm_state.room].name); exit(3); }
    return first("objPlayer");
}

/* двері б'ють того самого ворога тричі: тіло підводиться (AnimationEnd) і знову дістає; зброю дістає теж */
static void door(const char *name) {
    GMInstance *pl = level("rmTrainstationEntrance", 0), *d, *e, *b;
    int k, s0 = (int)global("kills"), t0;
    kill_all("objEnemy"); kill_all("objWeaponThrow"); kill_all("objKnockedOut");
    d = make(name, pl->x + 60, pl->y, 0);
    e = make("objEnemy", pl->x + 60, pl->y, "sprEWalkM16");
    for (k = 0; k < 3; k++) {
        t0 = count("objWeaponThrow");
        set(d, "swingspeed", 8); set(d, "swinger", 1); gm_iset(d, GMV_solid, gm_num(0));
        event(d, e, 4, 6);
        b = first("objKnockedOut");
        printf("hit%d=%d gun%d=%d body%d=%d\n", k, (int)global("kills") - s0, k, count("objWeaponThrow") - t0, k, b != 0);
        if (!b) return;
        event(b, 0, 7, 7);
        e = first("objEnemy");
        if (!e) { printf("not_up=1\n"); return; }
        gm_iset(e, GMV_sprite_index, gm_num((gm_real)spr("sprEWalkM16")));
    }
    kill_all("objEnemy");                                             /* інший ворог — свої очки */
    e = make("objEnemy", pl->x + 60, pl->y, "sprEWalkM16");
    set(d, "swingspeed", 8); set(d, "swinger", 1); gm_iset(d, GMV_solid, gm_num(0));
    event(d, e, 4, 6);
    printf("other=%d\n", (int)global("kills") - s0);
    b = first("objKnockedOut");
    if (b) { set(b, "type", obj("objEnemySit")); kill_all("objEnemy"); event(b, 0, 7, 7); }
    e = first("objEnemy");
    printf("sit_up=%d\n", e ? e->object == obj("objEnemySit") : -1);
}
/* кинута зброя (objWeaponThrow Step) у того самого ворога тричі; далі той самий ворог після дверей: прийом інший — очки ще раз */
static void thrown(void) {
    GMInstance *pl = level("rmTrainstationEntrance", 0), *w, *e, *b;
    int k, s0 = (int)global("kills");
    kill_all("objEnemy"); kill_all("objWeaponThrow"); kill_all("objKnockedOut");
    e = make("objEnemy", pl->x, pl->y, "sprEWalkM16");
    for (k = 0; k < 4; k++) {
        if (k < 3) {
            w = make("objWeaponThrow", pl->x, pl->y, 0);
            gm_iset(w, GMV_image_index, gm_num(4)); gm_iset(w, GMV_direction, gm_num(90)); gm_iset(w, GMV_speed, gm_num(8));
            event(w, 0, 3, 0);
        } else {
            w = make("objDoorV", pl->x, pl->y, 0);
            set(w, "swingspeed", 8); set(w, "swinger", 1); gm_iset(w, GMV_solid, gm_num(0));
            event(w, e, 4, 6);
        }
        b = first("objKnockedOut");
        printf("hit%d=%d body%d=%d\n", k, (int)global("kills") - s0, k, b != 0);
        if (!b) return;
        kill_all("objWeaponThrow");
        event(b, 0, 7, 7);
        if (!(e = first("objEnemy"))) { printf("not_up=1\n"); return; }
        gm_iset(e, GMV_sprite_index, gm_num((gm_real)spr("sprEWalkM16")));
        gm_iset(e, GMV_x, gm_num(pl->x)); gm_iset(e, GMV_y, gm_num(pl->y));
    }
}
/* двобій із Байкером: знімок підлоги є в збереженні й після смерті повертається рівно раз */
static void boss(void) {
    GMInstance *b;
    int k, was = 0;
    level("rmTrainstationEntrance", 0);
    gm_goto_room(dc_room_by_name("rmPhoneHomUpstairsBiker"));
    run(30, 0);
    make("objPlayerBikerHack", 320, 200, 0);
    b = make("objPlayerBoss", 320, 40, 0);                            /* як objCeoTable Step */
    if (gm_upd_rest) printf("keep=%d live=%d\n", get(b, "hm_keep") >= 0, (int)get(b, "hm_back"));
    run(30, 0);
    gm_game_load("\\tempsave.sav");
    for (k = 0; k < 60; k++) {
        run(1, 0);
        b = first("objPlayerBoss");
        if (gm_upd_rest && b && get(b, "hm_back") == 1) was++;
        if (gm_upd_rest && b && was && get(b, "hm_back") == 0) break;
    }
    printf("boss=%d waited=%d back=%d loaded=%d\n", b != 0, was, gm_upd_rest && b ? (int)get(b, "hm_back") : -1, (int)global("loaded"));
}
/* постріл, коли перед дулом стіна (відстань від гравця до її краю) */
static void shoot(int dist) {
    GMInstance *pl = level("rmTrainstationEntrance", 0), *w;
    int b0;
    kill_all("objEnemy");
    gm_iset(pl, GMV_sprite_index, gm_num((gm_real)spr("sprPWalkM16")));
    set(pl, "reload", 0); set(pl, "ammo", 24); set(pl, "dir", 0);
    if (dist) {
        w = make("objWallBrickV", 0, 0, 0);
        gm_iset(w, GMV_image_yscale, gm_num(4));
        gm_iset(w, GMV_x, gm_num(pl->x + (gm_real)dist)); gm_iset(w, GMV_y, gm_num(pl->y - 32));
    }
    b0 = count("objBullet");
    script(gms_scrPlayerShoot, pl, 0, 0);
    printf("bullets=%d ammo=%d\n", count("objBullet") - b0, (int)get(pl, "ammo"));
}
/* удар тесаком Байкера крізь тонку стіну */
static void cleaver(const char *who, int wall) {
    GMInstance *pl = level("rmTrainstationEntrance", 0), *e, *w;
    int n;
    kill_all("objEnemy"); kill_all("objBloodDrop");
    e = make(who, pl->x + 24, pl->y, 0);
    gm_iset(pl, GMV_sprite_index, gm_num((gm_real)spr("sprBoss2AttackCleaver"))); set(pl, "dir", 0);
    if (wall) {
        w = make("objWallBrickV", 0, 0, 0);
        gm_iset(w, GMV_image_yscale, gm_num(4));
        gm_iset(w, GMV_x, gm_num(pl->x + 12)); gm_iset(w, GMV_y, gm_num(pl->y - 32));
    }
    n = count("objBloodDrop");
    event(e, 0, 3, 0);
    printf("hit=%d\n", count("objBloodDrop") > n);
}
/* маска 10: патрони ворогів і зброї ×1.33 — раз на кімнату */
static void ammo10(void) {
    GMInstance *e = 0, *w, *eff;
    level("rmTrainstationEntrance", 10);
    kill_all("objEnemy"); kill_all("objWeapon");
    e = make("objEnemy", 100, 100, "sprEWalkM16"); set(e, "ammo", 24);
    w = make("objWeapon", 120, 100, 0); set(w, "ammo", 6);
    eff = first("objEffector");
    event(eff, 0, 7, 4);
    printf("enemy=%d weapon=%d\n", (int)get(e, "ammo"), (int)get(w, "ammo"));
    event(eff, 0, 7, 4);
    printf("enemy2=%d weapon2=%d\n", (int)get(e, "ammo"), (int)get(w, "ammo"));
}
static void weapon_ext(void) {
    static const char *const s[] = { "sprPKnifeKill", "sprPKillMachete", "sprPBatKill", "sprPNightStickKill", "sprEWalkM16", "sprEWalkShotgun" };
    GMInstance *pl = level("rmTrainstationEntrance", 0);
    int k, lo = 99, hi = -1;
    for (k = 0; k < 6; k++) printf("%s=%d\n", s[k], (int)script(gms_scrCurrentWeaponExt, pl, 1, spr(s[k])));
    for (k = 0; k < 200; k++) {
        int v = (int)script(gms_scrCurrentWeaponExt, pl, 1, spr("sprEnemySit"));
        if (v < lo) lo = v;
        if (v > hi) hi = v;
    }
    printf("sit_lo=%d sit_hi=%d walk=%d\n", lo, hi, (int)script(gms_scrIsWalking, pl, 1, spr("sprPHumanShieldScorpion")));
}
/* зброя за огорожею: беззбройний її не бере */
static void barrier(const char *name) {
    GMInstance *pl = level("rmTrainstationEntrance", 0), *e, *w, *b;
    int k;
    kill_all("objEnemy"); kill_all("objWeapon");
    e = make("objEnemyMelee", pl->x, pl->y, "sprEWalkUnarmed");
    w = make("objWeapon", pl->x + 24, pl->y, 0); gm_iset(w, GMV_image_index, gm_num(4));
    if (name) { b = make(name, 0, 0, 0); gm_iset(b, GMV_x, gm_num(pl->x + 12)); gm_iset(b, GMV_y, gm_num(pl->y - 8)); gm_iset(b, GMV_image_yscale, gm_num(4)); }
    set(e, "weaponfind", 0); set(e, "checkreload", 0);
    for (k = 0; k < 12; k++) script(gms_scrGoGetWeapon, e, 0, 0);
    printf("find=%d\n", (int)get(e, "weaponfind"));
}
/* скло перед живим щитом: б'ється лише під час пострілу */
static void shield(const char *sprite) {
    GMInstance *pl = level("rmTrainstationEntrance", 0), *s, *g;
    gm_real x = pl->x, y = pl->y;
    double i0;
    g = make("objGlassPanelH", x + 14, y, 0);
    s = make("objPlayerShieldMouse", x, y, sprite);
    set(s, "dir", 0);
    kill_all("objPlayerMouse");
    i0 = (double)gm_iget(g, GMV_sprite_index).r;
    event(s, 0, 3, 0);
    g = first("objGlassPanelH");
    printf("broken=%d\n", !g || (double)gm_iget(g, GMV_sprite_index).r != i0 || (double)gm_iget(g, GMV_image_index).r != 0);
}
/* смерть останнього боса: тіло, кінець рівня — після кулі */
/* скільки разів зіграно звук */
static int s_snd = -1, s_plays;
static void on_sound(int op, int id, int val, const char *file) {
    (void)val; (void)file;
    if (op == GM_AUDIO_PLAY && id == s_snd) s_plays++;
}
static int snd(const char *n) {
    return name_id(gm_sound_names, gm_sound_count, n);
}
/* самогубство останнього боса — від першого кадру анімації, як у грі (стан 6 → 7 ставить image_index=0) */
static void boss4(void) {
    GMInstance *b, *pl = level("rmTrainstationEntrance", 0), *e;
    GMIter it;
    int k, done = -1, bullet = -1, body = -1, n = 0, moved = 0;
    kill_all("objLevelComplete"); kill_all("objEnemy");
    b = make("objBoss4", pl->x + 24, pl->y, "sprBoss4Die");
    set(b, "state", 7); gm_iset(b, GMV_image_index, gm_num(0));
    s_snd = snd("sndMagnum"); gm_audio_hook = on_sound;
    for (k = 0; k < 400 && (done < 0 || body < 0); k++) {
        run(1, 0);
        if (bullet < 0 && count("objEBullet")) bullet = k;
        if (done < 0 && count("objLevelComplete")) { done = k; printf("bullets_at_done=%d\n", count("objEBullet")); }
        if (body < 0 && !first("objBoss4")) body = k;
    }
    printf("shot=%d done=%d body=%d complete=%d sounds=%d\n", bullet, done, body, count("objLevelComplete"), s_plays);
    for (k = 0; k < 90; k++) {                                        /* тіло лежить: кадр 19 не міняється */
        run(1, 0);
        gm_iter_identity(&it, obj("objEmpty"));
        for (n = 0; (e = gm_iter_next(&it));) if ((int)gm_iget(e, GMV_sprite_index).r == spr("sprBoss4Die")) { n++; if ((int)gm_iget(e, GMV_image_index).r != 19) moved++; }
    }
    printf("bodies=%d moved=%d\n", n, moved);
}
/* чорні прямокутники кадру: test_updated_rest.py збирає сцени з --wrap=plat_draw_color_tris */
static int s_black, s_right;
void __real_plat_draw_color_tris(const GMVert *v, int n);
void __wrap_plat_draw_color_tris(const GMVert *v, int n) {
    int k, w = 0;
    for (k = 0; k < n; k++) { if (v[k].color & 0xffffff) return; if ((int)v[k].x > w) w = (int)v[k].x; }
    if (n >= 6) { s_black++; if (w > s_right) s_right = w; }
}
/* дім (objEffectorHouse): напис після смерті та патрони в руках */
static void house(void) {
    GMInstance *pl = level("rmTrainstationEntrance", 0), *eff;
    int black;
    GMValue v;
    kill_all("objEnemy"); kill_all("objEffector");
    eff = make("objEffectorHouse", 0, 0, 0);
    gm_iset(pl, GMV_sprite_index, gm_num((gm_real)spr("sprPWalkUnarmed")));
    run(5, 0);
    s_black = 0; run(1, 0); black = s_black;
    kill_all("objPlayer"); make("objPlayerDead", 100, 100, 0);
    s_black = 0; run(1, 0);
    v = gm_iget(eff, var("ammostring"));
    printf("plates=%d showammo=%d ammoy=%d xbox=%d\n", s_black - black, (int)get(eff, "showammo"),
           GM_IS_UNSET(eff->vars[var("ammoy") - GM_INST_BUILTIN_COUNT]) ? -1 : (int)get(eff, "ammoy"), (int)global("xbox"));
    printf("start=%d\n", v.s && !strstr(v.s, "R TO"));
}
/* патрони живого щита; магазин із маскою 10 */
static void shield_ammo(const char *sprite) {
    GMInstance *eff, *pl;
    level("rmTrainstationEntrance", 0);
    kill_all("objPlayer");
    pl = make("objPlayerShieldMouse", 200, 200, sprite);
    set(pl, "ammo", 5);
    eff = first("objEffector");
    script(gms_scrScoreDrawStory, eff, 0, 0);
    printf("showammo=%d maxammo=%d\n", (int)get(eff, "showammo"), (int)get(eff, "showammo") ? (int)get(eff, "maxammo") : -1);
    gm_debug_gset("maskindex=10"); gm_debug_gset("maskon=1");
    script(gms_scrScoreDrawStory, eff, 0, 0);
    printf("max10=%d\n", (int)get(eff, "showammo") ? (int)get(eff, "maxammo") : -1);
}
/* підказки туторіалу: видно, доки не зроблено */
static void hints(void) {
    GMInstance *pl = level("rmTrainstationEntrance", 0), *eff = first("objEffector"), *w;
    kill_all("objEnemy"); kill_all("objWeapon"); kill_all("objKnockedOut"); kill_all("objHoboKnockedOut");
    gm_iset(pl, GMV_sprite_index, gm_num((gm_real)spr("sprPWalkUnarmed")));
    run(3, 0); printf("aim=%d\n", (int)get(eff, "finish"));
    run(3, GM_PAD_L2); run(3, 0); printf("aimed=%d\n", (int)get(eff, "finish"));
    w = make("objWeapon", pl->x + 4, pl->y, 0); gm_iset(w, GMV_image_index, gm_num(1)); set(w, "ammo", 6);
    run(2, 0); printf("take=%d\n", (int)get(eff, "finish"));
    script(gms_scrPlayerPickUp, pl, 0, 0);
    make("objWeapon", pl->x + 200, pl->y, 0);
    run(2, 0); printf("taken=%d\n", (int)get(eff, "finish"));
    make("objKnockedOut", pl->x + 200, pl->y, "sprEGetUp");
    script(gms_scrScoreDrawStory, eff, 0, 0); printf("ground=%d\n", (int)get(eff, "finish"));
}
/* куля під час добивання: self — об'єкт добивання, куля — на ньому */
static void kill_shot(const char *name, const char *sprite) {
    GMInstance *pl = level("rmTrainstationEntrance", 0), *k, *b;
    double x = pl->x, y = pl->y;
    int n, left = 0;
    kill_all("objEnemy"); kill_all("objWeaponThrow"); kill_all("objKnockedOut"); kill_all("objMaskDrop"); kill_all("objPlayer");
    k = make(name, x, y, sprite);
    for (n = 0; n < 12 && first(name); n++) {                         /* objEnemyBash: життя 1…4, далі — влучання в половині випадків */
        b = make("objEBullet", x, y, 0);
        gm_iset(b, GMV_direction, gm_num(0));
        event(k, b, 4, obj("objEBullet"));
        left = count("objEBullet");
        kill_all("objEBullet");
    }
    b = first("objKnockedOut");
    printf("alive=%d dead=%d body=%d police=%d weapon=%d mask=%d hits=%d bullet_left=%d back=%d mc=%d\n", first(name) != 0, count("objPlayerDead"),
           count("objKnockedOut"), b && (int)get(b, "type") == obj("objPolice"), count("objWeaponThrow"), count("objMaskDrop"), n, left,
           first("objPlayerDead") && (int)gm_iget(first("objPlayerDead"), GMV_sprite_index).r == spr("sprPBackMachinegun"),
           first("objPlayerDead") && (int)gm_iget(first("objPlayerDead"), GMV_sprite_index).r == spr("sprMCBackMachinegun"));
}
/* те саме справжнім польотом: зіткнення знаходить рушій */
static void kill_fly(const char *name, const char *sprite) {
    GMInstance *pl = level("rmTrainstationEntrance", 0), *b;
    double x = pl->x, y = pl->y;
    int n;
    kill_all("objEnemy"); kill_all("objPlayer");
    b = make(name, x, y, sprite);
    set(b, "maskon", 1); set(b, "maskindex", 0); set(b, "bag", 0);    /* як ставить той, хто його створює */
    b = make("objEBullet", x - 40, y, 0);
    gm_iset(b, GMV_direction, gm_num(0)); gm_iset(b, GMV_speed, gm_num(8));
    for (n = 0; n < 8 && !count("objPlayerDead"); n++) run(1, 0);
    printf("dead=%d\n", count("objPlayerDead"));
}
/* удар під час добивання: чиє тіло лишається */
static void kill_melee(const char *name, const char *sprite) {
    GMInstance *pl = level("rmTrainstationEntrance", 0), *e, *b;
    double x = pl->x, y = pl->y;
    kill_all("objEnemy"); kill_all("objKnockedOut"); kill_all("objPlayer");
    make(name, x, y, sprite);
    e = make("objEnemy", x + 10, y, "sprEAttackBat");
    gm_gset(name_id(gm_global_var_names, GM_GLOBAL_VAR_COUNT, "my_id"), gm_num((gm_real)e->id));
    script(gms_scrPlayerDieMelee, e, 0, 0);
    b = first("objKnockedOut");
    printf("dead=%d body=%d police=%d\n", count("objPlayerDead"), count("objKnockedOut"), b && (int)get(b, "type") == obj("objPolice"));
}
/* дрібні правки порту: палиця в поліції, двері й той, хто повзе, ніж Байкера, запаморочення після відновлення */
static void small(void) {
    GMInstance *pl, *d, *c, *k;
    pl = level("rmPoliceHQFloor1", 6);
    script(gms_scrGetMaskPowers, pl, 0, 0);
    printf("stick=%d ", (int)gm_iget(pl, GMV_sprite_index).r == spr("sprPWalkNightStick"));
    pl = level("rmTrainstationEntrance", 6);
    script(gms_scrGetMaskPowers, pl, 0, 0);
    printf("knife=%d ", (int)gm_iget(pl, GMV_sprite_index).r == spr("sprPWalkKnife"));
    kill_all("objEnemy");
    d = make("objDoorH", 40, 40, 0); gm_iset(d, GMV_solid, gm_num(1));
    c = make("objECrawl", pl->x + 200, pl->y, 0); gm_iset(c, GMV_image_index, gm_num(1));
    event(c, 0, 3, 0);
    printf("door=%d ", (int)gm_iget(d, GMV_solid).r);
    kill_all("objPlayer"); kill_all("objECrawl"); kill_all("objThrowingKnife");
    pl = make("objPlayerBiker", 200, 200, 0);
    set(pl, "dir", 0); set(pl, "ammo", 3); set(pl, "reload", 0);
    k = make("objWallHeavyV", 206, 200, 0); gm_iset(k, GMV_solid, gm_num(1));
    make("objWallHeavyV", 206, 184, 0);
    script(gms_scrXboxBikerKnife, pl, 0, 0);
    k = first("objThrowingKnife");
    printf("throws=%d knife_at=%d\n", k != 0, k ? (int)(k->x - pl->x) : -99);
}
/* удар у горло: ворог із кадром sprite перед гравцем; скільки зброї впало */
static void throat(const char *sprite) {
    GMInstance *pl = level("rmTrainstationEntrance", 0), *e;
    kill_all("objEnemy"); kill_all("objWeaponThrow");
    gm_iset(pl, GMV_sprite_index, gm_num((gm_real)spr("sprPWalkUnarmed")));
    set(pl, "dir", 0);
    e = make("objEnemy", pl->x + 12, pl->y, sprite);
    set(e, "ammo", 0);
    script(gms_scrThroatEnemy, pl, 0, 0);
    printf("throat=%d weapons=%d\n", count("objPAttackThroat"), count("objWeaponThrow"));
}
/* лікарня: крок objEffectorHospital після відновлення (loaded = 1 — зі збереження) */
static void hospital(void) {
    GMInstance *d, *h;
    level("rmTrainstationEntrance", 0);
    h = make("objEffectorHospital", 0, 0, 0);
    d = make("objDizzy", 0, 0, 0);
    set(d, "dizziness", 1);
    gm_debug_gset("loaded=0"); event(h, 0, 3, 0);
    printf("before=%d ", (int)(get(d, "dizziness") * 10));
    gm_debug_gset("loaded=1"); event(h, 0, 3, 0);
    printf("after=%d loaded=%d\n", (int)(get(d, "dizziness") * 10), (int)global("loaded"));
}
/* смуги діалогу: закрито на n-му кадрі після відкриття → скільки лишилось (×10); n = 0 — справжніми натисканнями × (дві репліки) */
static void bars(const char *name) {
    GMInstance *e, *c;
    int n, k, stuck = 0, last = -1, path = 0;
    level("rmTrainstationEntrance", 0);
    kill_all("objEnemy"); kill_all("objEffector");
    if (!strcmp(name, "objEffectorHospital")) make("objDizzy", 0, 0, 0);   /* лікарня: смуги ефектора малює objDizzy */
    else kill_all("objPlayer");
    for (n = 0; n <= 40; n++) {
        kill_all(name);
        e = make(name, 0, 0, 0);
        set(e, "blackx", 15); set(e, "phonex", 0); set(e, "sprite", spr("sprPhone"));
        c = make("objPhoneConversation", 0, 0, 0);
        set(c, "sprite", spr("sprMaskLetter")); set(c, "messages", 1);
        for (k = 0; k < 2; k++) {
            GMValue t = gm_str_lit(1);
            gm_iset2(c, var("line1"), gm_num(0), gm_num((gm_real)k), t); gm_iset2(c, var("line2"), gm_num(0), gm_num((gm_real)k), t);
        }
        if (n) { run(n, 0); kill_all("objPhoneConversation"); }
        else { run(2, 0); run(2, GM_PAD_A); run(2, 0); run(2, GM_PAD_A); run(2, 0); printf("open=%d ", count("objPhoneConversation")); }
        for (k = 0; k < 60; k++) { run(1, 0); if (n >= 17) path = path * 31 % 1000003 + (int)(get(e, "blackx") * 10) + (int)get(e, "phonex"); }
        k = (int)(get(e, "blackx") * 10);
        if (n == 0) printf("pressed=%d ", k);
        else if (k != 150) { stuck++; last = n; }
    }
    printf("stuck=%d last=%d path=%d\n", stuck, last, path);   /* path — увесь хід закриття для n = 17…40 */
}
/* нахил картинки (D-104): кут, з яким view доходить до платформи, коли view_angle[0] = 5 */
static int s_view_angle;
void __real_plat_set_view(int sx, int sy, int sw, int sh, gm_real angle, int px, int py, int pw, int ph);
void __wrap_plat_set_view(int sx, int sy, int sw, int sh, gm_real angle, int px, int py, int pw, int ph) {
    if (angle != 0) s_view_angle = (int)(angle * 10);
    __real_plat_set_view(sx, sy, sw, sh, angle, px, py, pw, ph);
}
static void tilt(const char *room) {
    level(room, 0);
    kill_all("objPlayer"); kill_all("objDizzy");
    gm_state.view_angle[0] = 5; s_view_angle = 0;
    gm_draw_frame();
    printf("angle=%d state=%d\n", s_view_angle, (int)(gm_state.view_angle[0] * 10));
    gm_state.errors = 0;   /* стрибок у лікарню повз меню: немає global.enemy */
}
/* фінальна розмова (D-103): choice — п'ять цифр, 0 — верхнє запитання, 1 — нижнє; ahead — стік угору, з яким підійшли, ще не відпущено.
 * nK — скільки реплік показано у відповідь на K-те запитання, first — вибране запитання через секунду після початку */
static void stick(int n, int y) { gm_pad.ly = (short)y; run(n, 0); gm_pad.ly = 0; }
static void finale(const char *choice, int ahead) {
    GMInstance *d;
    int q, n;
    level("rmTrainstationEntrance", 0);
    kill_all("objEnemy"); kill_all("objPlayer"); kill_all("objEffector");
    make("objEffectorHouse", 0, 0, 0);
    make("objPlayerBiker", 100, 100, 0);
    stick(2, ahead ? 32767 : 0);
    d = make("objFinalDialogue", 0, 0, 0);
    stick(30, ahead ? 32767 : 0); run(30, 0);
    printf("first=%d ", (int)get(d, "select"));
    for (q = 0; q < 5; q++) {
        for (n = 0; n < 2 && (int)get(d, "select") != choice[q] - '0'; n++) { stick(2, -32767); run(4, 0); }
        run(30, 0); run(2, GM_PAD_A); run(60, 0);
        for (n = 0; n < 9 && first("objFinalDialogue") && get(d, "question") == 0 && get(d, "stop") == 0; n++) { run(2, GM_PAD_A); run(60, 0); }
        printf("n%d=%d ", q, n);
    }
}
/* каналізація: гравець з'являється біля люка */
static void sewer(void) {
    GMInstance *s, *pl;
    level("rmTrainstationEntrance", 0);
    s = make("objSecretSewer", 552, 532, 0);                          /* місце люка в rmHouse2Downstairs */
    kill_all("objPlayer");
    event(s, 0, 7, 4);
    pl = first("objPlayerMouse");
    printf("x=%d y=%d\n", pl ? (int)pl->x : -1, pl ? (int)pl->y : -1);
    kill_all("objPlayer");
    make("objPlayerDead", 100, 100, 0);
    event(s, 0, 7, 4);
    printf("with_dead=%d\n", count("objPlayerMouse"));
    kill_all("objPlayerDead"); kill_all("objPlayer"); kill_all("objWeaponThrow");
    pl = make("objPlayerMouse", 590, 528, "sprPWalkUnarmed");
    make("objPlayerClimbDown", 600, 528, 0);
    printf("thrown_empty=%d\n", count("objWeaponThrow"));
    kill_all("objWeaponThrow");
    gm_iset(pl, GMV_sprite_index, gm_num((gm_real)spr("sprPAttackCrowbar")));
    make("objPlayerClimbDown", 600, 528, 0);
    printf("thrown_crowbar=%d\n", count("objWeaponThrow"));
}
/* START, коли гравець сідає на мотоцикл: гра на паузу не стає */
static void bike(void) {
    GMInstance *b, *eff;
    level("rmTrainstationEntrance", 0);
    eff = first("objEffector");
    b = make("objMCBike", 100, 100, "sprMCGetOnBike");
    kill_all("objPlayer");
    set(eff, "fade", 0);
    script(gms_scrXboxEffectorStart, eff, 0, 0);
    printf("on_bike=%d\n", (int)get(eff, "fade"));
    gm_iset(b, GMV_sprite_index, gm_num((gm_real)spr("sprMCBike")));
    set(eff, "fade", 0);
    script(gms_scrXboxEffectorStart, eff, 0, 0);
    printf("no_bike=%d\n", (int)get(eff, "fade"));
}

/* --- порядкова звірка 2026-12-30 (hm_upd(22)) --- */
/* погоня, коли між ворогом і гравцем меблі: скільки разів за 60 кадрів шлях прокладено наново; і ворог, до якого шляху немає */
static void chase(const char *who) {
    GMInstance *pl = level("rmTrainstationEntrance", 0), *e, *t;
    double p, was = 0;
    int k, again = 0, seen = 0;
    kill_all("objEnemy");
    e = make(who, pl->x + 220, pl->y, !strcmp(who, "objDogPatrol") ? 0 : "sprEWalkBat");      /* гравець — (320, 472), кімната 640×512: вільно лише вбік */
    t = make("objTable", pl->x + 60, pl->y - 16, 0);
    gm_iset(t, GMV_solid, gm_num(1));
    run(1, 0);
    set(e, "alert", 2); set(e, "alertwait", -1); set(e, "checkreload", 0);
    for (k = 0; k < 60 && first(who) && first("objPlayer"); k++) {
        run(1, 0);
        p = (double)gm_iget(e, GMV_path_position).r;
        if (get(e, "check") == 2) seen = 1;
        if (p < was) again++;
        was = p;
    }
    printf("seen=%d again=%d alert=%d ", seen, again, (int)get(e, "alert"));
    kill_all(who);
    e = make(who, pl->x + 220, pl->y, !strcmp(who, "objDogPatrol") ? 0 : "sprEWalkBat");
    set(e, "alert", 2); set(e, "alertwait", -1); set(e, "checkreload", 5);
    gm_iset(e, GMV_x, gm_num(-400)); gm_iset(e, GMV_y, gm_num(-400));            /* поза сіткою: шляху немає */
    script(!strcmp(who, "objDogPatrol") ? gms_scrDogStep : gms_scrEMeleeStep, e, 0, 0);
    printf("no_way=%d\n", (int)get(e, "alert"));
}
/* двері й лікар; пасажир метро й куля чи кинута зброя; безхатько й кинута зброя */
static void touch(void) {
    static const char *const doors[4] = {"objDoorH", "objDoorH2", "objDoorV", "objDoorV2"};
    GMInstance *pl = level("rmTrainstationEntrance", 0), *d, *b;
    int k;
    kill_all("objEnemy"); kill_all("objBloodDrop");
    for (k = 0; k < 4; k++) {
        d = make(doors[k], pl->x + 300, pl->y + 300, 0);
        gm_iset(d, GMV_solid, gm_num(0)); set(d, "swingspeed", 0); set(d, "swinger", 0);
        b = make("objDoctorPatrol", pl->x + 304, pl->y + 304, 0);
        event(d, b, 4, obj("objDoctorPatrol"));
        printf("door%d=%d ", k, (int)get(d, "swingspeed"));
        kill_all(doors[k]); kill_all("objDoctorPatrol");
    }
    for (k = 0; k < 2; k++) {
        make("objESubwayStatic", pl->x + 200, pl->y, 0);
        b = make(k ? "objWeaponThrow" : "objBullet", pl->x + 200, pl->y, 0);
        gm_iset(b, GMV_speed, gm_num(k ? 4 : 0));                                  /* нерухома зброя вже не кинута: стає objWeapon */
        run(3, 0);
        printf("passenger%d=%d ", k, count("objESubwayStatic"));
        kill_all("objESubwayStatic"); kill_all("objWeaponThrow"); kill_all("objBullet");
    }
    d = make("objHobo", pl->x + 200, pl->y, "sprHoboWalkBat");
    set(d, "state", -1);
    b = make("objWeaponThrow", pl->x + 200, pl->y, 0);
    event(d, b, 4, obj("objWeaponThrow"));
    printf("hobo=%d down=%d bat=%d\n", count("objHobo"), count("objHoboKnockedOut"), count("objWeaponThrow") - 1);
}
/* решта: по числу на кожну правку */
static void misc22(void) {
    GMInstance *pl = level("rmTrainstationEntrance", 20), *e, *w;
    double x;
    kill_all("objEnemy");
    gm_debug_gset("maskon=0"); x = pl->x; set(pl, "maskon", 0); set(pl, "myxspeed", 0);
    gm_pad.lx = 32000; run(6, 0); gm_pad.lx = 0;
    printf("mask20=%d ", pl->x > x ? 1 : pl->x < x ? -1 : 0);
    gm_debug_gset("maskon=1"); run(30, 0); x = pl->x;
    gm_pad.lx = 32000; run(6, 0); gm_pad.lx = 0;
    printf("mask20on=%d ", pl->x > x ? 1 : pl->x < x ? -1 : 0);
    gm_debug_gset("maskindex=0");
    e = make("objElevator", -600, -600, 0); set(e, "valid", 0); event(e, 0, 3, 0);
    printf("lift=%d ", (int)gm_iget(e, GMV_mask_index).r == spr("sprElevatorMask"));
    kill_all("objElevator");
    e = make("objEmployee", pl->x, pl->y - 900, 0); set(e, "alert", 1); set(e, "checkreload", 0);
    w = make("objWallHeavyH", pl->x - 16, pl->y - 450, 0); gm_iset(w, GMV_image_xscale, gm_num(3)); gm_iset(w, GMV_solid, gm_num(1));
    event(e, 0, 3, 0);
    printf("calm=%d ", (int)get(e, "alert"));
    kill_all("objEmployee");
    s_snd = snd("sndDoubleBarrel"); gm_audio_hook = on_sound; s_plays = 0;
    e = make("objEnemy", pl->x + 60, pl->y, "sprEWalkDoubleBarrel"); set(e, "reload", 0); set(e, "ammo", 2); set(e, "angle", 0);
    script(gms_scrEnemyShoot, e, 0, 0);
    printf("barrel=%d ", s_plays);
    kill_all("objEnemy"); kill_all("objEBullet");
    gm_iset(pl, GMV_sprite_index, gm_num((gm_real)spr("sprPAttackBat")));
    e = make("objPVomit", pl->x, pl->y, 0); gm_debug_gset("maskon=1"); gm_iset(e, GMV_image_index, gm_num(3)); event(e, 0, 3, 0);
    printf("vomit=%d ", (int)global("maskon"));
    kill_all("objPVomit");
    e = make("objBikerKillJonatan", pl->x + 150, pl->y, 0); gm_iset(e, GMV_image_angle, gm_num(180)); gm_iset(e, GMV_image_index, gm_num(14)); set(e, "bled", 1);
    event(e, 0, 3, 0);
    w = first("objPlayerBikerHouse");
    printf("biker_at=%d ", w ? (int)(w->x - pl->x - 150 + 0.5) : -99);
    kill_all("objPlayer"); kill_all("objPlayerBikerHouse");
    e = make("objEnemy", 300, 300, "sprEWalkM16"); gm_iset(e, GMV_speed, gm_num(1)); set(e, "alert", 1);
    event(e, 0, 3, 0);
    printf("after_death=%d calm_too=%d ", (int)gm_iget(e, GMV_speed).r, (int)get(e, "alert"));
    e = make("objElevator", -600, -600, 0); event(e, 0, 3, 0);   /* гравця немає (0x4f80eb); з гравцем — «lift» вище й test_exits.py */
    printf("lift_alone=%d\n", (int)gm_iget(e, GMV_mask_index).r == spr("sprElevatorMask"));
}

/* бонусний рівень: куди везе машина і який це номер рівня; екран очок і збереження — test_exposed.py */
static void bonus(const char *room) {
    char m[64];
    int k, id = dc_room_by_name(room);
    GMInstance *pl = level(room, 0), *eff = first("objEffector");
    set(eff, "restart", 0);
    snprintf(m, sizeof m, "sequence=%d", id); gm_debug_gset(m);
    k = (int)script(gms_scrCarNextRoom, pl, 1, id);
    printf("next=%d restart=%d level=%d\n", k == dc_room_by_name("rmScore") ? 1 : k == dc_room_by_name("rmMenu") ? 0 : -1, (int)get(eff, "restart"), (int)script(gms_scrGetCurrentLevel, pl, 0, 0));
}

int main(int argc, char **argv) {
    const char *a = argc > 3 ? argv[3] : 0;
    int k;
    if (argc < 3) return 2;
    gm_log_unimplemented = 0;
    gm_masks = load("build/game/masks.bin");
    gm_vfs_put("steamoff", "", 0);
    gm_vfs_put("xbox", "", 0);
    gm_pad.connected = 1;
    gm_pad_layout = GM_LAYOUT_PS;
    gm_upd_rest = atoi(argv[2]) > 0;
    if (atoi(argv[2]) >= 0 && atoi(argv[2]) != 1) gm_rec_ver = atoi(argv[2]) ? atoi(argv[2]) : 14;   /* 16 — запис до правок останнього боса й плашок */
    gm_init();
    for (k = 0; k < 340; k++) run(1, k % 30 < 2 ? GM_PAD_A : 0);
    if (atoi(argv[2]) < 0) gm_pad_layout = GM_LAYOUT_EXE;
    if (!strcmp(argv[1], "door")) door(a);
    else if (!strcmp(argv[1], "thrown")) thrown();
    else if (!strcmp(argv[1], "boss")) boss();
    else if (!strcmp(argv[1], "shoot")) shoot(atoi(a));
    else if (!strcmp(argv[1], "cleaver")) cleaver(a, 0);
    else if (!strcmp(argv[1], "cleaver_wall")) cleaver(a, 1);
    else if (!strcmp(argv[1], "ammo10")) ammo10();
    else if (!strcmp(argv[1], "weapon")) weapon_ext();
    else if (!strcmp(argv[1], "barrier")) barrier(a);
    else if (!strcmp(argv[1], "shield")) shield(a);
    else if (!strcmp(argv[1], "boss4")) boss4();
    else if (!strcmp(argv[1], "house")) house();
    else if (!strcmp(argv[1], "shield_ammo")) shield_ammo(a);
    else if (!strcmp(argv[1], "hints")) hints();
    else if (!strcmp(argv[1], "kill_shot")) kill_shot(a, argc > 4 ? argv[4] : 0);
    else if (!strcmp(argv[1], "kill_fly")) kill_fly(a, argc > 4 ? argv[4] : 0);
    else if (!strcmp(argv[1], "kill_melee")) kill_melee(a, argc > 4 ? argv[4] : 0);
    else if (!strcmp(argv[1], "small")) small();
    else if (!strcmp(argv[1], "bars")) bars(a);
    else if (!strcmp(argv[1], "tilt")) tilt(a);
    else if (!strcmp(argv[1], "finale")) finale(a, argc > 4);
    else if (!strcmp(argv[1], "throat")) throat(a);
    else if (!strcmp(argv[1], "hospital")) hospital();
    else if (!strcmp(argv[1], "sewer")) sewer();
    else if (!strcmp(argv[1], "bike")) bike();
    else if (!strcmp(argv[1], "chase")) chase(a);
    else if (!strcmp(argv[1], "touch")) touch();
    else if (!strcmp(argv[1], "misc22")) misc22();
    else if (!strcmp(argv[1], "bonus")) bonus(a);
    else return 2;
    printf("errors=%d\n", gm_state.errors);
    return 0;
}
