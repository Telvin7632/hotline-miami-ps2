/*
 * debug_carry.c — налагоджувальний перехід на наступний поверх (--carry F:кімната) для hm_headless і hm_gssim
 * (R1.8.4, R1.8.6). Не частина рантайму: лише викликає код гри (подію колізії виходу) або повторює присвоєння
 * гілки відправлення ліфта (objElevator.gml). Опис — нижче й у tools/all_rooms.py.
 */
#include "debug_carry.h"
#include "rt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --carry F:кімната — перехід на наступний поверх кодом самої гри. Поверхи без власного гравця при прямому --goto не
 * мають ні гравця, ні його стану (R1.8.4). На кадрі F гравець стає на інстанс-вихід зі змінною nextroom = ціль
 * (objTransitioner, objTeleporter, …), вихід відкривається (solid = 0 — у грі так буває, коли ворогів не лишилось)
 * і виконується подія колізії виходу з гравцем. Далі все робить гра: objPlayer.persistent = 1, поштовх addx / addy,
 * затемнення objEffector, room_goto. Налагоджувальний інструмент, не частина рантайму. */
#define MAX_CARRY 8
static long s_carry_f[MAX_CARRY];
static char s_carry_room[MAX_CARRY][64];
static int s_carry_leave[MAX_CARRY];
static int s_ncarry;
int dc_room_by_name(const char *n) {   /* ім'я або #індекс (у грі є однойменні кімнати: room0, room1) */
    int j;
    if (n[0] == '#') return (atoi(n + 1) >= 0 && atoi(n + 1) < gm_room_count && gm_rooms[atoi(n + 1)].name) ? atoi(n + 1) : -1;
    for (j = 0; j < gm_room_count; j++) if (gm_rooms[j].name && !strcmp(gm_rooms[j].name, n)) return j;
    return -1;
}
int dc_obj_by_name(const char *n) {
    int j;
    for (j = 0; j < gm_object_count; j++) if (gm_objects[j].name && !strcmp(gm_objects[j].name, n)) return j;
    return -1;
}
/* керований гравець — ті об'єкти, які приймає код виходів (objTransitioner / objTeleporter: other.object_index)
 * і objPlayerHospital (читає ввід; у лікарні виходи — ліфти);
 * інші нащадки objPlayer (objHospitalTalk — сценарій розмов катсцени) — не гравець */
static GMInstance *controlled_player(void) {
    static const char *const names[] = { "objPlayerMouse", "objPlayerMouseHouse", "objPlayerBiker", "objPlayerBikerHouse",
                                         "objPlayerHospital" };   /* лікарня: ліфти приймають будь-який objPlayer */
    GMIter it;
    GMInstance *in;
    unsigned k;
    for (k = 0; k < sizeof names / sizeof names[0]; k++) {
        gm_iter_object(&it, dc_obj_by_name(names[k]));
        if ((in = gm_iter_next(&it)) != 0) return in;
    }
    return 0;
}
static int var_by_name(const char *n) {
    int v;
    for (v = GM_INST_BUILTIN_COUNT; v < GM_INST_VAR_COUNT; v++)
        if (gm_inst_var_names[v] && !strcmp(gm_inst_var_names[v], n)) return v;
    return -1;
}
static void set_var(GMInstance *in, const char *n, GMValue val) { int v = var_by_name(n); if (in && v >= 0) gm_iset(in, v, val); }
static GMValue get_var(GMInstance *in, const char *n) {   /* незадана — 0 без помилки рантайму */
    int v = var_by_name(n);
    if (!in || v < 0 || GM_IS_UNSET(in->vars[v - GM_INST_BUILTIN_COUNT])) return gm_num(0);
    return in->vars[v - GM_INST_BUILTIN_COUNT];
}
/* Ліфт (objElevator.gml / objHospitalElevator.gml, Step) поки гравець у кабіні щокадру присвоює objPlayer.addx=0,
 * objPlayer.addy=0, objPlayer.persistent=1, а після wait = 80 кадрів (Create) — відправлення: objPlayer.movex /
 * movey / move, objEffector.next=1, fade=1, nextroom. Рушає він лише на зачищеному рівні, тож інструмент виконує ці
 * самі присвоєння сам. Сюжетний код може тим часом замінити інстанс гравця (instance_create + instance_destroy).
 * Інструмент чекає LIFT_WAIT кадрів, а не 80, як ліфт: досить пересидіти таймери, що скидають objPlayer.persistent
 * (alarm[0] = 36 після прибуття — objPlayerMouse Room Start; 18 — у сюжетної копії objPlayerMouseHouse), а довше
 * стояти в кабіні серед живих ворогів не можна — у грі ліфт рушає лише на зачищеному поверсі (у rmPoliceHQFloor2
 * гравця застрелили на 92-му кадрі). */
#define LIFT_WAIT 40
static int s_lift_room = -1, s_lift_frames, s_lift_target, s_lift_exit_id;
static void lift_hold(void) {
    GMCtx c;
    GMIter it;
    GMInstance *pl, *eff, *ex;
    gm_real ob = (gm_real)dc_obj_by_name("objPlayer");
    if (s_lift_room < 0) return;
    if (gm_state.room != s_lift_room || ++s_lift_frames > LIFT_WAIT + 150) { s_lift_room = -1; return; }
    memset(&c, 0, sizeof c);
    gm_fset(&c, gm_num(ob), var_by_name("addx"), gm_num(0));
    gm_fset(&c, gm_num(ob), var_by_name("addy"), gm_num(0));
    gm_fset(&c, gm_num(ob), GMV_persistent, gm_num(1));
    if (s_lift_frames != LIFT_WAIT) return;
    ex = gm_instance_by_id(s_lift_exit_id);
    if (!ex) { s_lift_room = -1; return; }
    gm_iter_identity(&it, dc_obj_by_name("objEffector"));
    eff = gm_iter_next(&it);
    gm_iter_identity(&it, dc_obj_by_name("objPlayer"));
    pl = gm_iter_next(&it);
    gm_fset(&c, gm_num(ob), var_by_name("movex"), get_var(ex, "movex"));
    gm_fset(&c, gm_num(ob), var_by_name("movey"), get_var(ex, "movey"));
    if (get_var(ex, "movex").r != 0 || get_var(ex, "movey").r != 0)
        gm_fset(&c, gm_num(ob), var_by_name("move"), gm_num(1));
    if (eff && pl) {
        set_var(eff, "next", gm_num(1));
        set_var(eff, "fade", gm_num(1));
        set_var(eff, "nextroom", gm_num((gm_real)s_lift_target));
    }
}
/* --leave F:кімната — вийти так, як гравець: ворогів і решти, що тримає виходи зачиненими (objTransitioner, objTeleporter, objElevator Step),
 * немає, гравець стоїть у виході, а далі вирішує лише гра — ні подій, ні присвоєнь інструмента. --carry сам відправляє ліфт, тож зламаного
 * ліфта не помічає: так 1.0 вийшла з ліфтами, що не рушали (tools/gmlc/tests/test_exits.py). F:@car — кінець рівня: усе зачищено
 * (global.done = 1), гравець біля машини чи мотоцикла. */
#define LEAVE_WAIT 10     /* кадрів між зникненням ворогів і гравцем у виході: вихід встигає відчинитись */
#define LEAVE_CLEAR 400   /* стільки кадрів прибирати й тих, хто з'являється потім: боси приходять, коли ворогів не лишилось */
static int s_leave_from = -1, s_leave_room, s_leave_exit, s_leave_done;
static void leave_clear(void) {
    static const char *const gone[] = { "objEnemy", "objKnockedOut", "objBoss", "objFiles", "objMiscEnemy", "objBossgun", "objEHideM16", "objESubwayStatic" };
    static const char *const dead[] = { "objFatmanEating", "objFatmanTelephone", "objFatmanShit" };   /* ліфти готелю дивляться на спрайт */
    GMIter it;
    GMInstance *in;
    unsigned k;
    for (k = 0; k < sizeof gone / sizeof gone[0]; k++) {
        gm_iter_identity(&it, dc_obj_by_name(gone[k]));   /* з нащадками: objEnemyPatrol, objPolice, боси */
        while ((in = gm_iter_next(&it)) != 0) gm_instance_destroy(in);
    }
    for (k = 0; k < sizeof dead / sizeof dead[0]; k++) {
        gm_iter_object(&it, dc_obj_by_name(dead[k]));
        while ((in = gm_iter_next(&it)) != 0) gm_iset(in, GMV_sprite_index, gm_num(-1));
    }
}
static void leave_enter(void) {
    GMInstance *pl = controlled_player(), *ex = gm_instance_by_id(s_leave_exit);
    if (!pl || !ex) return;
    if (ex->object == dc_obj_by_name("objElevator") || ex->object == dc_obj_by_name("objHospitalElevator")) {   /* початок координат — середина кабіни */
        gm_iset(pl, GMV_x, gm_num(ex->x));
        gm_iset(pl, GMV_y, gm_num(ex->y));
    } else {
        gm_iset(pl, GMV_x, gm_num((gm_iget(ex, GMV_bbox_left).r + gm_iget(ex, GMV_bbox_right).r) / 2));
        gm_iset(pl, GMV_y, gm_num((gm_iget(ex, GMV_bbox_top).r + gm_iget(ex, GMV_bbox_bottom).r) / 2));
    }
}
static void leave_frame(void) {
    long n = gm_state.frame - s_leave_from;
    if (s_leave_from < 0) return;
    if (gm_state.room != s_leave_room || n > LEAVE_CLEAR) { s_leave_from = -1; return; }
    leave_clear();
    if (s_leave_done) {   /* щокадру, і без фургона з босом, що чекає зачищеного офісу (objBoss3Spawn) */
        GMIter it;
        GMInstance *in;
        int v;
        gm_iter_identity(&it, dc_obj_by_name("objBoss3Spawn"));
        while ((in = gm_iter_next(&it)) != 0) gm_instance_destroy(in);
        for (v = 0; v < GM_GLOBAL_VAR_COUNT; v++) if (gm_global_var_names[v] && !strcmp(gm_global_var_names[v], "done")) gm_gset(v, gm_num(1));
    }
    if (n == LEAVE_WAIT) leave_enter();
}
static void leave_start(GMInstance *ex) {
    printf("[pc] leave via %s\n", ex ? gm_objects[ex->object].name : "- (no player or exit)");
    if (!ex) return;
    s_leave_done = 0;
    s_leave_from = (int)gm_state.frame; s_leave_room = gm_state.room; s_leave_exit = ex->id;
}
static void leave_car(void) {
    static const char *const cars[] = { "objPlayerCarEnter", "objMCBike" };
    GMIter it;
    GMInstance *ex = 0;
    unsigned k;
    for (k = 0; k < 2 && !ex; k++) { gm_iter_identity(&it, dc_obj_by_name(cars[k])); ex = gm_iter_next(&it); }
    leave_start(controlled_player() ? ex : 0);
    s_leave_done = 1;
}
static void carry(int target, int alone) {
    GMIter it;
    GMInstance *pl = controlled_player(), *in, *exit_in = 0;
    int v, vnext = -1, ev;
    for (v = GM_INST_BUILTIN_COUNT; v < GM_INST_VAR_COUNT; v++)
        if (gm_inst_var_names[v] && !strcmp(gm_inst_var_names[v], "nextroom")) vnext = v;
    gm_iter_draw(&it);
    while (pl && vnext >= 0 && !exit_in && (in = gm_iter_next(&it)) != 0) {
        const GMValue *nv = &in->vars[vnext - GM_INST_BUILTIN_COUNT];
        if (in != pl && in->object != dc_obj_by_name("objEffector") && !GM_IS_UNSET(*nv) && !nv->s && target >= 0 &&
            (int)nv->r == target) exit_in = in;
    }
    printf("[pc] carry: %s via %s\n", target >= 0 ? gm_rooms[target].name : "?",
           exit_in ? gm_objects[exit_in->object].name : "- (no player or exit)");
    if (!exit_in) return;
    if (alone) { leave_start(exit_in); return; }
    gm_iset(pl, GMV_x, gm_num(exit_in->x));
    gm_iset(pl, GMV_y, gm_num(exit_in->y));
    /* виходи з подією колізії з гравцем (objTransitioner, objTeleporter): відкрити й виконати подію; ліфти
     * (objElevator, objHospitalElevator) події не мають — спрацьовують у своєму Step, коли гравець у кабіні */
    ev = exit_in->object == dc_obj_by_name("objTransitioner") || exit_in->object == dc_obj_by_name("objTeleporter");
    if (ev) {
        gm_iset(exit_in, GMV_solid, gm_num(0));
        gm_run_instance_event(GM_EV_COLLISION, dc_obj_by_name("objPlayer"), exit_in, pl);
    } else {
        s_lift_room = gm_state.room;   /* див. lift_hold */
        s_lift_frames = 0;
        s_lift_target = target;
        s_lift_exit_id = exit_in->id;
    }
}


/* --story — пройти гру від меню до титрів: на кожному поверсі — вихід на ще не бачений поверх, далі машина, а немає її — назад, звідки
 * прийшли. Розмови, екрани очок і заставки проходить --autoA. Кімната, де гра стоїть STORY_STUCK кадрів, — глухий кут: у журнал. */
#define STORY_WAIT 200     /* меню масок і прибуття — позаду */
#define STORY_STUCK 6000
static int s_story, s_story_car, s_story_room = -1, s_story_seen[1024], s_story_from[1024];
static int s_story_step;
static long s_story_since, s_story_try, s_story_dead;
/* сцени, де далі ведуть не двері, а місце: туди гравець стає сам */
static const struct { const char *room; short x, y; } s_place[] = {
    { "rmSequence12b", 225, 200 },        /* objAssassinSitUzi: ближче за 100 пікселів */
    { "rmSequence12c", 225, 280 }, { "rmSequence12c", 352, 200 }, { "rmSequence12c", 352, 56 },   /* objDreamPlayer: розмова, коридор, ліжко */
    { "rmHospitalEntrance", 24, 308 },    /* objDizzy: x < 32 */
    { "rmHideout", 324, 176 }, { "rmHideout", 344, 130 }, { "rmHideout", 624, 250 },   /* objJanitor: розмова; другий; драбина */
    { "rmMansionBalcony", 240, 222 },     /* objOldman: y < 224, далі сцена йде сама */
};
static GMInstance *story_exit(int back) {
    GMIter it;
    GMInstance *in;
    int next = var_by_name("nextroom"), eff = dc_obj_by_name("objEffector"), house = dc_obj_by_name("objEffectorHouse");
    gm_iter_draw(&it);
    while ((in = gm_iter_next(&it)) != 0) {
        int t = (int)get_var(in, "nextroom").r;
        if (next < 0 || GM_IS_UNSET(in->vars[next - GM_INST_BUILTIN_COUNT]) || in->object == eff || in->object == house || in->object == dc_obj_by_name("objEffectorHospital")) continue;
        if (t > 0 && t < gm_room_count && t != gm_state.room && (back == 2 || (back ? t == s_story_from[gm_state.room] : !s_story_seen[t]))) return in;
    }
    return 0;
}
static void story_frame(void) {
    int r = gm_state.room, k;
    long n;
    if (!s_story) return;
    if (r != s_story_room) {
        int car = s_story_car;
        if (car) for (k = 0; k < gm_room_count; k++) s_story_seen[k] = 0;   /* рівень скінчився */
        if (!s_story_seen[r]) s_story_from[r] = car ? -1 : s_story_room;
        s_story_seen[r] = 1;
        s_story_room = r; s_story_since = s_story_try = gm_state.frame; s_story_car = s_story_step = 0;
    }
    n = gm_state.frame - s_story_since;
    if (n == STORY_STUCK) printf("[pc] story: stuck in %s\n", gm_rooms[r].name);
    if (!controlled_player()) { s_story_dead = gm_state.frame; return; }
    /* вороги доти живі (ліфт на чистому поверсі одразу везе назад), тож гравець може й загинути; вийти за 36 кадрів після рестарту — рух,
     * якого в грі не буває: двері ще зачинені */
    if (gm_state.frame - s_story_try < STORY_WAIT || gm_state.frame - s_story_dead < 60) return;
    s_story_try = gm_state.frame + LEAVE_CLEAR;   /* не вийшло — ще раз */
    {
        GMInstance *ex = story_exit(0), *pl = controlled_player();
        GMIter it;
        int places, step_left;
        for (k = 0, places = 0; k < (int)(sizeof s_place / sizeof s_place[0]); k++) places += !strcmp(gm_rooms[r].name, s_place[k].room);
        step_left = s_story_step;
        for (k = 0; k < (int)(sizeof s_place / sizeof s_place[0]); k++) if (!strcmp(gm_rooms[r].name, s_place[k].room) && --step_left < 0) {
            s_story_step++;
            gm_iset(pl, GMV_x, gm_num(s_place[k].x));
            gm_iset(pl, GMV_y, gm_num(s_place[k].y));
            printf("[pc] story: place %d %d\n", s_place[k].x, s_place[k].y);
            return;
        }
        if (places) return;   /* усі місця пройдено: чекаємо на сцену */
        if (ex) {
            leave_start(ex);
            s_leave_done = strstr(gm_rooms[r].name, "Sequence") != 0;   /* удома: дзвінок уже прослухано — машина внизу їде на рівень (objPlayerCarEnter Room Start) */
            return;
        }
        for (k = 0; k < 2; k++) {
            gm_iter_identity(&it, dc_obj_by_name(k ? "objMCBike" : "objPlayerCarEnter"));
            if (gm_iter_next(&it)) { leave_car(); s_story_car = 1; return; }
        }
        if ((ex = story_exit(1)) != 0 || (ex = story_exit(2)) != 0) { leave_start(ex); s_leave_done = 1; }   /* останній поверх зачищено — рівень пройдено */
    }
}
void dc_story(void) { s_story = 1; }
int dc_story_hold(void) {   /* сцени без гравця й туторіал пропускаються утриманням × (D-73) */
    long n = gm_state.frame - s_story_since;
    return s_story && n % 1200 >= 900 && n % 1200 < 960;
}

static void parse(const char *spec, int alone) {
    const char *c = strchr(spec, ':');
    if (!c || s_ncarry >= MAX_CARRY) return;
    s_carry_leave[s_ncarry] = alone;
    s_carry_f[s_ncarry] = atol(spec);
    strncpy(s_carry_room[s_ncarry++], c + 1, 63);
}
void dc_parse(const char *spec) { parse(spec, 0); }
void dc_parse_leave(const char *spec) { parse(spec, 1); }
void dc_frame(void) {
    int c;
    for (c = 0; c < s_ncarry; c++) if (gm_state.frame == s_carry_f[c]) {
        if (s_carry_leave[c] && !strcmp(s_carry_room[c], "@car")) leave_car();
        else carry(dc_room_by_name(s_carry_room[c]), s_carry_leave[c]);
    }
    story_frame();
    leave_frame();
    lift_hold();
}
