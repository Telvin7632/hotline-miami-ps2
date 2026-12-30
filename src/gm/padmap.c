/*
 * padmap.c — контекст для розкладки геймпада (padmap_core.c): який об'єкт і чи бойовий скрипт
 * зараз читає геймпад. gm_call_script повідомляє вхід / вихід зі скрипта; external.c бере
 * gm_padmap_virtual() замість gm_pad.
 *
 * Прив'язка — за іменами з даних гри (gm_script_names, gm_objects[].name), не за індексами:
 *   бойові скрипти (× у них — лише A exe, а LT / RT — підняти / атака) — ті, що викликає гравець
 *   у бою й що читають LT і RT окремими порогами: scrXboxPlayerMouse, scrXboxPlayerShieldMouse,
 *   scrXboxBikerMouse. Усі інші читання тригерів у коді гри — взаємодія (`gettrigger_r()>100 or
 *   gettrigger_l()>100`, лише LT — сюжетні предмети, лише RT — добивання об підлогу, головоломка).
 *   Об'єкти гри, що читають Start / Back exe: objEffector* (Back — пауза, Start — перезапуск після
 *   смерті), objPhoneConversation (Start|A — далі); objPause (Start — вибір, Back — вихід).
 *   Решта (objTitle, objLevelSelect, objMaskMenu, …) — меню.
 *
 * Розмова в розкладці PS (D-71): поза боєм × — і взаємодія (обидва тригери), і A exe. В exe це різні кнопки
 * (покласти валізу / зняти слухавку — тригер, далі в розмові — A), тож розмова, яку відкрило натискання ×,
 * у нас бачила той самий утримуваний × як «далі» і закривалась за кадр (rmAlley: бомж — одна репліка, одразу
 * «STAGE CLEAR»; запис автора 2026-11-20). Тому для кожного нового objPhoneConversation A від × діє лише після
 * того, як × відпущено (нове натискання), — як в exe, де кнопка відкриття й кнопка «далі» різні. З версії запису 20 — як у порту:
 * × розмова бачить, але починається з presstart = 1 (updated_rest.py), тож він не гортає, а рахується як утримання (пропуск).
 *
 * Добивання в розкладці PS (D-71): в exe його починає A (scrKillShield створює objEnemyBash, objPBluntKill, …), а удари
 * завдає RT (scrXboxBashKill та ін.: `gettrigger_r()>100`, засувка pressrtrig = 0 у новому об'єкті). У нас обидва — ×, і
 * те саме утримуване натискання рахувалось першим ударом: з маскою Тоні (objEnemyBash: energie=0) ворог гинув у мить
 * початку добивання (автор, 2026-12-19). Тому ×, яке вже прочитав бойовий скрипт, для інстансів, створених після цього
 * натискання, тригерами не стає, доки × не відпущено. Об'єкти, що вже були (телефон, валіза), бачать його одразу.
 */
#include <string.h>
#include "rt.h"
#include "hm_tail.h"
#include "gm_tables.h"

int gm_pad_layout = GM_LAYOUT_EXE;   /* платформа перевизначає: PS2 — GM_LAYOUT_PS (рішення автора) */

static const char *const s_combat_names[] = { "scrXboxPlayerMouse", "scrXboxPlayerShieldMouse", "scrXboxBikerMouse" };
static const char *const s_game_objs[] = { "objEffector", "objEffectorHospital", "objEffectorHouse", "objEffectorInstant",
                                           "objPhoneConversation" };
#define NCOMBAT (int)(sizeof s_combat_names / sizeof s_combat_names[0])
#define NGAME (int)(sizeof s_game_objs / sizeof s_game_objs[0])
static GMScriptFn s_combat_fn[NCOMBAT];
static int s_game_obj[NGAME], s_pause_obj = -1;
static int s_obj = -1, s_combat, s_self_id = -1;
/* поточне утримування ×: останній кадр, коли його бачили; останній id інстанса на мить натискання; чи читав бойовий скрипт */
static long s_x_frame = -2;
static int s_x_id, s_x_combat;
int gm_x_rules = 1;   /* 0 — відтворення запису вводу до версії 4 (input_record.c): × — як тоді */
static int s_conv_obj = -1, s_conv_id = -1, s_conv_wait;   /* розмова, для якої × ще не відпущено */
static GMPad s_virtual;

static int object_by_name(const char *n) {
    int k;
    for (k = 0; k < gm_object_count; k++) if (gm_objects[k].name && !strcmp(gm_objects[k].name, n)) return k;
    return -1;
}

void gm_padmap_reset_latch(void);
void gm_padmap_init(void) {
    int k, j;
    for (j = 0; j < NCOMBAT; j++) {
        s_combat_fn[j] = 0;
        for (k = 0; k < gm_script_count; k++)
            if (gm_script_names[k] && !strcmp(gm_script_names[k], s_combat_names[j])) { s_combat_fn[j] = gm_script_table[k]; break; }
    }
    for (j = 0; j < NGAME; j++) s_game_obj[j] = object_by_name(s_game_objs[j]);
    s_pause_obj = object_by_name("objPause");
    s_conv_obj = object_by_name("objPhoneConversation");
    s_obj = -1; s_combat = 0; s_self_id = -1;
    gm_padmap_reset_latch();
}

/* game_restart / game_load: id інстансів нумеруються заново (last_instance_id), і нова розмова може дістати id
 * попередньої — тоді × з попереднього екрана не блокувався б (аудит 2026-12-16, P1.2). Засувка — шар розкладки PS. */
void gm_padmap_reset_latch(void) { s_conv_id = -1; s_conv_wait = 0; s_x_frame = -2; }

void gm_padmap_enter(GMScriptFn fn, GMInstance *self, int *saved) {
    int j;
    saved[0] = s_obj; saved[1] = s_combat; saved[2] = s_self_id;
    s_obj = self ? self->object : -1;
    s_self_id = self ? self->id : -1;
    for (j = 0; j < NCOMBAT; j++) if (fn && fn == s_combat_fn[j]) { s_combat++; break; }
}
void gm_padmap_leave(GMScriptFn fn, const int *saved) {
    (void)fn;
    s_obj = saved[0]; s_combat = saved[1]; s_self_id = saved[2];
}

const GMPad *gm_padmap_virtual(void) {
    int ctx = GM_PADCTX_MENU, j;
    if (s_obj >= 0) {
        if (s_obj == s_pause_obj) ctx = GM_PADCTX_PAUSE;
        else for (j = 0; j < NGAME; j++) if (s_obj == s_game_obj[j]) { ctx = GM_PADCTX_GAME; break; }
    }
    gm_padmap_compute(&gm_pad, gm_pad_layout, ctx, s_combat > 0, &s_virtual);
    if (gm_pad_layout == GM_LAYOUT_PS && gm_x_rules) {   // DEVIATION(D-71): засувка × — дві кнопки exe на одній
        if (!(gm_pad.buttons & GM_PAD_A)) s_x_frame = -2;
        else {
            if (gm_state.frame < s_x_frame || gm_state.frame > s_x_frame + 1) {   /* нове натискання */
                s_x_id = gm_state.last_instance_id;
                s_x_combat = 0;
            }
            s_x_frame = gm_state.frame;
            if (s_combat > 0) s_x_combat = 1;
            else if (s_x_combat && s_self_id > s_x_id) {   /* лишаються тільки справжні L1 / R1 */
                s_virtual.lt = (gm_pad.buttons & GM_PAD_LB) ? 255 : 0;
                s_virtual.rt = (gm_pad.buttons & GM_PAD_RB) ? 255 : 0;
            }
        }
    }
    if (gm_pad_layout == GM_LAYOUT_PS && s_obj >= 0 && s_obj == s_conv_obj && gm_rec_ver < 20) {
        int held = (gm_pad.buttons & GM_PAD_A) != 0;   /* фізичний × */
        if (s_self_id != s_conv_id) { s_conv_id = s_self_id; s_conv_wait = held; }
        else if (!held) s_conv_wait = 0;
        if (s_conv_wait) s_virtual.buttons &= ~GM_PAD_A;
    }
    return &s_virtual;
}

/* Фізичний лівий стік (без хрестовини, яку розкладка PS подає як стік) — для накладки руху Updated
 * (tools/gmlc/updated.py, MOVE_SCRIPT): у порту аналоговий блок scrXboxPlayerMove читає вісь пристрою, на яку
 * хрестовина не впливає (хрестовина — окремі checkbutton(getid 1–4) з розгоном 0.5; docs/UPDATED_PORT.md). */
GMValue gmb_hm_stick_x(GMCtx *ctx, int argc, const GMValue *argv) { (void)ctx; (void)argc; (void)argv; return gm_num((gm_real)gm_pad.lx); }
GMValue gmb_hm_stick_y(GMCtx *ctx, int argc, const GMValue *argv) { (void)ctx; (void)argc; (void)argv; return gm_num((gm_real)gm_pad.ly); }
/* Рух від нахилу стіка (накладка Updated, MOVE_SCRIPT): розкладка PS (= global.hm_updated, gm_set_updated_mode) і
 * gm_analog_move. Функцією, щоб накладка не змінювала нумерацію глобальних змінних (хеші стану записів .rec).
 * gm_analog_move = 0 — записи вводу версії 1 (до аналогового руху; input_record.c) відтворюються з тим рухом,
 * з яким їх записано. */
int gm_analog_move = 1;
GMValue gmb_hm_analog_move(GMCtx *ctx, int argc, const GMValue *argv) {
    (void)ctx; (void)argc; (void)argv;
    return gm_num(gm_pad_layout == GM_LAYOUT_PS && gm_analog_move ? (gm_real)1 : (gm_real)0);
}
// DEVIATION(D-71): вікно відкривається і на ×
/* Вікно в rmHotelSuite на × (накладка updated.py, WINDOW): у розкладці PS взаємодія — ×, а в exe це вікно відкриває RT усередині
 * бойового скрипта, де × — лише A. */
GMValue gmb_hm_x_window(GMCtx *ctx, int argc, const GMValue *argv) {
    (void)ctx; (void)argc; (void)argv;
    return gm_num(gm_pad_layout == GM_LAYOUT_PS && gm_x_rules ? (gm_real)1 : (gm_real)0);
}
/* Огляд і захоплена ціль, як в Updated (накладка updated.py, AIM_*; D-87): дальність камери, перемикання цілі правим стіком, 12 видів
 * цілей, стрілка на краю екрана. 0 — запис вводу до версії 8 (input_record.c): відтворюється з камерою й цілями exe. */
int gm_upd_aim HM_BSS_TAIL = 1;
int gm_upd_rest HM_BSS_TAIL = 1;
int gm_ach_menu HM_BSS_TAIL = 1;
int gm_rec_ver HM_BSS_TAIL = GM_REC_LIVE;
int gm_upd_clear HM_BSS_TAIL = 1;
/* DEVIATION(D-87): L2 затиснуто — правий стік не перемикає захопленої цілі (updated.py: _LOCK_SWITCH); 0 — запис до версії 12 */
int gm_upd_lockhold HM_BSS_TAIL = 1;
HM_TAIL GMValue gmb_hm_lock_hold(GMCtx *ctx, int argc, const GMValue *argv) {
    (void)ctx; (void)argc; (void)argv;
    return gm_num(gm_pad_layout == GM_LAYOUT_PS && gm_upd_lockhold && (gm_pad.buttons & GM_PAD_L2) ? (gm_real)1 : (gm_real)0);
}
/* DEVIATION(D-73): скільки з n тих, хто повзе, рахувати живими для «STAGE CLEAR» (updated.py: CLEAR_EVENTS): в Updated — 0 */
/* решта Updated (D-97 … D-99): розкладка PS і не запис вводу до версії 15 */
HM_TAIL GMValue gmb_hm_upd_rest(GMCtx *ctx, int argc, const GMValue *argv) {
    (void)ctx; (void)argc; (void)argv;
    return gm_num(gm_pad_layout == GM_LAYOUT_PS && gm_upd_rest ? (gm_real)1 : (gm_real)0);
}
/* зміни після версії 15 — за номером: hm_rec(n) — не запис вводу до версії n (обидві розкладки), hm_upd(n) — те саме і розкладка PS */
HM_TAIL GMValue gmb_hm_rec(GMCtx *ctx, int argc, const GMValue *argv) {
    (void)ctx; (void)argc;
    return gm_num(gm_rec_ver >= (int)argv[0].r ? (gm_real)1 : (gm_real)0);
}
HM_TAIL GMValue gmb_hm_upd(GMCtx *ctx, int argc, const GMValue *argv) {
    (void)ctx; (void)argc;
    return gm_num(gm_pad_layout == GM_LAYOUT_PS && gm_rec_ver >= (int)argv[0].r ? (gm_real)1 : (gm_real)0);
}
HM_TAIL GMValue gmb_hm_crawl_alive(GMCtx *ctx, int argc, const GMValue *argv) {
    (void)ctx; (void)argc;
    return gm_pad_layout == GM_LAYOUT_PS && gm_upd_clear ? gm_num((gm_real)0) : argv[0];
}
HM_TAIL GMValue gmb_hm_upd_aim(GMCtx *ctx, int argc, const GMValue *argv) {
    (void)ctx; (void)argc; (void)argv;
    return gm_num(gm_pad_layout == GM_LAYOUT_PS && gm_upd_aim ? (gm_real)1 : (gm_real)0);
}
