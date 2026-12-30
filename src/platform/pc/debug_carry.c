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
static void carry(int target) {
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


void dc_parse(const char *spec) {
    const char *c = strchr(spec, ':');
    if (!c || s_ncarry >= MAX_CARRY) return;
    s_carry_f[s_ncarry] = atol(spec);
    strncpy(s_carry_room[s_ncarry++], c + 1, 63);
}
void dc_frame(void) {
    int c;
    for (c = 0; c < s_ncarry; c++) if (gm_state.frame == s_carry_f[c]) carry(dc_room_by_name(s_carry_room[c]));
    lift_hold();
}
