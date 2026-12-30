/*
 * runtime.c — ядро рантайму GM7: інстанси, змінні, події, цикл кадру, кімнати, колізії, рух, RNG.
 *
 * Семантика — за раннером GM 7.0 (адреси — docs/GM7_RUNNER.md); де розбіжностей із GM8 немає — посилання на OpenGMK
 * (gm8emulator). Відхилення позначено DEVIATION(D-xx), ще не звірені з раннером місця — [?R3].
 */
#include "rt.h"
#include "hm_tail.h"
#include "gm_typed.h"
/* R1.9.2: закріплені рішення про вбудовування. runtime.c компілюється без межі бюджету (--param
 * inline-unit-growth=1000, Makefile.ps2): інакше GCC вбудовує за пріоритетом до вичерпання бюджету, і будь-яка зміна
 * розміру файлу перетасовувала рішення в гарячих функціях (+0.1…0.65 мс на консолі, R1.9.6 п.5, R1.9.2). Виклики, які
 * з бюджетом (4ba1549 / 68a65f9) лишались позавбудовними, а без межі вбудувались би, йдуть через оголошення без тіла з
 * тією самою асемблерною назвою (*_call): компілятор не бачить тіла — той самий jal на ту саму функцію, що й раніше.
 * Позавбудовні копії static inline з rt.h тут зберігає used. Перевірка — асемблер усіх функцій runtime.c = HEAD. */
/* Для static-функцій — обгортка noinline з тією самою асемблерною назвою, що позавбудовна копія з межею бюджету: та сама
 * функція в тій самій секції (.text.ім'я — місце в hot_funcs.txt), і GCC бачить її тіло (IPA-RA у викликачах той
 * самий). Сама static-функція тоді повністю вбудовується й окремо не з'являється — інакше збіг назв в асемблері. */
/* Лише для PS2 (GCC 15 з тими самими прапорцями): хостовий GCC вбудовує інакше, і збіг назв там — помилка асемблера.
 * На PC обгортки — звичайні функції, а оголошення без тіла — ті самі функції під своїми назвами. */
#ifdef _EE
#define GM_PIN(name) __asm__(name)
#else
#define GM_PIN(name)
#endif
static int __attribute__((noinline, noclone)) round_int_call(gm_real r) GM_PIN("gm_round_int");
static int round_int_call(gm_real r) { return gm_round_int(r); }
static void __attribute__((noinline, noclone)) bbox_dirty_call(GMInstance *in) GM_PIN("gm_bbox_dirty");
static void bbox_dirty_call(GMInstance *in) { gm_bbox_dirty(in); }
/* Для зовнішніх (їх викликають інші файли — тіло лишається під своєю назвою) — оголошення без тіла з тією самою
 * асемблерною назвою: той самий jal на ту саму функцію */
#ifdef _EE
GMInstance *iter_next_call(GMIter *it) __asm__("gm_iter_next");
void run_event_call(int type, int sub, GMInstance *inst, GMInstance *other) __asm__("gm_run_instance_event");
int check_collision_call(GMInstance *a, GMInstance *b) __asm__("gm_check_collision");
#else
#define iter_next_call gm_iter_next
#define run_event_call gm_run_instance_event
#define check_collision_call gm_check_collision
#endif
#include "alloc_log.h"
#include "blobz.h"
#include "gm_tables.h"
#include "gm_platform.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <stdint.h>
#include <string.h>
#include <zlib.h>

#ifdef GM_REAL_DOUBLE
#define RF(x) x
#define R_SIN sin
#define R_COS cos
#define R_ATAN2 atan2
#define R_SQRT sqrt
#define R_FLOOR floor
#define R_FMOD fmod
#define R_FABS fabs
#else
#define RF(x) x##f
#define R_SIN sinf
#define R_COS cosf
#define R_ATAN2 atan2f
#define R_SQRT sqrtf
#define R_FLOOR floorf
#define R_FMOD fmodf
#define R_FABS fabsf
#endif

#define USER_VARS (GM_INST_VAR_COUNT - GM_INST_BUILTIN_COUNT)
#define PI_R ((gm_real)RF(3.14159265358979323846))

const char GM_UNSET_MARK[] = "<unset>";
GMState gm_state;
int gm_log_unimplemented = 1;

/* ====================================================================== */
/* Математика                                                              */
/* ====================================================================== */
gm_real gm_round(gm_real r) {   /* банківське округлення (ieee_round в OpenGMK) */
    /* Швидкий шлях (R1.9.1, профіль objSolid Draw у метро на консолі: floorf 8.2 % + gm_round 4.7 % — INT() / COL()
     * кожної вбудованої функції; floorf на EE програмна). Для |r| < 2^30: floor = (int) з поправкою для від'ємного
     * нецілого — те саме значення, що R_FLOOR (цілі такого розміру у float / double точні); r = ±0 — стара формула
     * повертає f = r (зі знаком нуля); парність при d = 0.5 — з цілого, а не fmod (те саме для цілого f). Решта (NaN,
     * нескінченності, великі) — колишнім шляхом. Вирази d = r − f, f + 1 — ті самі. */
    if (r > (gm_real)-1073741824 && r < (gm_real)1073741824) {
        int i;
        gm_real f, d;
        if (r == 0) return r;
        i = (int)r;
        i -= (r < (gm_real)i);
        f = (gm_real)i;
        d = r - f;
        if (d > (gm_real)RF(0.5)) return f + 1;
        if (d < (gm_real)RF(0.5)) return f;
        return (i & 1) == 0 ? f : f + 1;
    }
    {
    gm_real f = R_FLOOR(r), d = r - f;
    if (d > (gm_real)RF(0.5)) return f + 1;
    if (d < (gm_real)RF(0.5)) return f;
    return (R_FMOD(f, (gm_real)2) == 0) ? f : f + 1;
    }
}
gm_real gm_deg2rad(gm_real d) { return d * PI_R / (gm_real)180; }
/* DEVIATION(D-45): кут для lengthdir_x / lengthdir_y — спершу fmod(d, 360) (точний в IEEE, знак зберігається), далі радіани.
 * Оригінал (GM 7.0) рахує cos / sin у double без зведення — там великий кут точний. У float cosf(d·π/180) від
 * великого d втрачає точність ще на переході в радіани (вимір: dir = h·7 / h·9 до ≈ 1.8 млн град. — похибка до
 * 3·10⁻³ проти double; зі зведенням — до 4·10⁻⁷) і йде повільною гілкою newlib (__kernel_rem_pio2f: objDanceFloor,
 * rmHouse3Basement — ≈ 6 % EE). Рішення автора 2026-11-30: зводити (ближче до оригіналу). */
gm_real gm_deg2rad_dir(gm_real d) { return gm_deg2rad(R_FMOD(d, (gm_real)360)); }
/* R1.9.6 п.5: sin кута lengthdir_y з пам'яттю двох останніх аргументів: objScore на кадр кличе lengthdir 20 разів лише
 * з двома кутами (dir·4 і dir·4 − 180), а fmodf + cosf / sinf на EE — програмні. Ключ — біти аргументу: ті самі біти →
 * той самий результат тих самих виразів (−0 і +0 — різні ключі, NaN з тими самими бітами дає той самий NaN).
 * --opt-off 2 — без пам'яті. */
typedef struct { gm_real key, val; int ok; } DirMemo;
static DirMemo s_dsin[2] __attribute__((aligned(64)));   /* в одному рядку D-кешу EE; решта .bss — на колишніх місцях */
static int s_dsin_n;
gm_real gm_dir_sin(gm_real d) {
    gm_real v;
    if (!(gm_rt_opt_off & 2u)) {
        if (s_dsin[0].ok && !memcmp(&s_dsin[0].key, &d, sizeof d)) return s_dsin[0].val;
        if (s_dsin[1].ok && !memcmp(&s_dsin[1].key, &d, sizeof d)) return s_dsin[1].val;
    }
    v = R_SIN(gm_deg2rad_dir(d));
    s_dsin[s_dsin_n].key = d; s_dsin[s_dsin_n].val = v; s_dsin[s_dsin_n].ok = 1;
    s_dsin_n ^= 1;
    return v;
}
/* R1.9.2 (2026-12-21): cos — таблиця на 256 кутів (gm_typed.h: GMDirCos; перевірка — просто в gmn_lengthdir_x). Танцпол
 * диско: ≈ 990 lengthdir_x на кадр, різних кутів ≈ 145 (плитки з тим самим y та x + y); пам'ять двох останніх рахувала
 * cos ≈ 800 разів на кадр, таблиця — ≈ 175 (запис disco2 на ПК). Порожній рядок має ключ 0, а кут 0 шукають лише в
 * рядку 0, тож досить, щоб там одразу лежало cos(0) = 1. */
#ifdef GM_REAL_DOUBLE
gm_real gm_dir_cos(gm_real d) { return R_COS(gm_deg2rad_dir(d)); }
#else
GMDirCos gm_dcos[GM_DCOS_N] __attribute__((aligned(64))) HM_BSS_TAIL = {{0, 1}};
gm_real gm_dir_cos(gm_real d) {
    GMDirCos *e;
    union { gm_real f; unsigned u; } b;
    gm_real v;
    b.f = d;
    e = &gm_dcos[GM_DCOS_SLOT(b.u)];
    if (e->key == b.u) return e->val;
    v = R_COS(gm_deg2rad_dir(d));
    if (!(gm_rt_opt_off & 2u)) { e->key = b.u; e->val = v; }
    return v;
}
#endif
static gm_real rem360(gm_real a) {
    gm_real r = R_FMOD(a, (gm_real)360);
    return r < 0 ? r + 360 : r;
}
gm_real gm_point_direction(gm_real x1, gm_real y1, gm_real x2, gm_real y2) {
    if (x1 == x2 && GM_RUN7) return (gm_real)(y2 > y1 ? 270 : y2 < y1 ? 90 : 0);   /* раннер 0x5535f1: без atan2 */
    return rem360(R_ATAN2(y1 - y2, x2 - x1) * (gm_real)180 / PI_R);
}

/* ====================================================================== */
/* Випадкові числа: LCG GM8 (gml/rand.rs)                                  */
/* ====================================================================== */
static void rand_cycle(void) { gm_state.rand_seed = gm_state.rand_seed * 0x08088405u + 1u; }
gm_real gm_random(gm_real bound) {
    rand_cycle();
#ifdef GM_REAL_DOUBLE
    return (gm_real)gm_state.rand_seed * (gm_real)(1.0 / 4294967296.0) * bound;
#else
    /* DEVIATION(D-45): float має 24 біти мантиси — беремо старші 24 біти seed */
    return (gm_real)(gm_state.rand_seed >> 8) * (gm_real)RF(5.9604644775390625e-8) * bound;
#endif
}
int gm_irandom(int bound) {
    unsigned long long ls, lb;
    rand_cycle();
    ls = gm_state.rand_seed;
    lb = (unsigned long long)(unsigned int)(bound + 1);
    return (int)((ls * lb) >> 32);
}

/* ====================================================================== */
/* Діагностика                                                             */
/* ====================================================================== */
static int s_cur_owner, s_cur_type, s_cur_sub;
/* Друк — окремою функцією: те саме розщеплення, що GCC робив сам (gm_runtime_error.part.0) з межею бюджету; без
 * межі він вбудовував би й друк у кожен виклик (закріплення рішень, див. початок файлу) */
/* асемблерна назва — як у розщепленні GCC: та сама секція для холодного списку (cold_runtime.txt) */
static void __attribute__((noinline)) runtime_error_print(const char *msg) GM_PIN("gm_runtime_error.part.0");
static void runtime_error_print(const char *msg) {
    fprintf(stderr, "[gm] ERROR (frame %ld, room %s, %s ev %d/%d): %s\n", gm_state.frame,
            gm_state.room >= 0 ? gm_rooms[gm_state.room].name : "-",
            (s_cur_owner >= 0 && s_cur_owner < gm_object_count) ? gm_objects[s_cur_owner].name : "-",
            s_cur_type, s_cur_sub, msg);
}
void gm_runtime_error(const char *msg) {
    gm_state.errors++;
    if (__builtin_expect(gm_state.errors <= 200, 1)) runtime_error_print(msg);   /* розклад блоків — як у розщепленні GCC */
}
void gm_unimplemented(const char *name, int *seen) {
    if (!*seen && gm_log_unimplemented) fprintf(stderr, "[gm] unimplemented builtin: %s\n", name);
    (*seen)++;
}

/* ====================================================================== */
/* Scratch-арена для with (скидається на початку кадру)                    */
/* ====================================================================== */
#define SCRATCH_PTRS (1 << 16)
static GMInstance *s_scratch[SCRATCH_PTRS];
static int s_scratch_top;

/* ====================================================================== */
/* Список інстансів (instancelist.rs)                                      */
/* ====================================================================== */
/* Раннер GM 7.0 має ОДИН головний список ([кімната + 0x6c]): новий інстанс — у кінець, а кожне малювання сортує список на місці
 * за глибиною (0x4b0534) — це s_draw. Списки за об'єктом (події, колізії, with, пошук) доповнюються при створенні, а перебудовуються
 * з головного лише тоді, коли прибирання після End Step когось звільнило (0x4b05c0) або хтось (де)активований (0x4b061c). Тож
 * між об'єктом і нащадками різних глибин порядок — за глибиною, а не за створенням. s_list — порядок списків за об'єктом
 * (seq зростає): cleanup_reorder, order_set. Записи вводу до версії 19 — порядок вставки (OpenGMK, GM8). */
static GMInstance **s_list;   /* порядок списків за об'єктом */
static GMInstance **s_draw;   /* порядок малювання = головний список раннера */
static int s_count, s_cap;

/* Списки інстансів за об'єктом (порядок вставки, як у s_list): ітерація `with obj`, instance_exists тощо
 * без перегляду всіх інстансів кімнати. Семантика та сама: ті самі інстанси в тому самому порядку, кількість
 * фіксується на старті ітерації. */
static GMInstance ***s_obj;
static int *s_obj_n, *s_obj_cap;

/* Тверді інстанси (solid = 1), без порядку: gm_collision_solid переглядає лише їх. Усі користувачі
 * (place_free, move_contact_*) беруть булевий результат, тож порядок перегляду не важливий. Раніше —
 * перегляд усіх інстансів кімнати на кожен place_free; scrLook (промінь видимості ворога, place_free кожні 4 px)
 * давав у туторіалі пік +7 мс. Інстанс у списку, поки його не звільнено (active/inactive перевіряються). */
static GMInstance **s_solid;
extern unsigned gm_rt_opt_off;
static int s_nsolid, s_solid_cap;
GMSolidBox *gm_sbox;            /* паралельно s_solid (rt.h) */
/* Перемикання solid (R1.9.2, rmHouse4Right: scrMoveSolidOff / scrMoveSolidOn у Step кожного ворога — ≈ 60 викликів на кадр,
 * кожен перемикає solid усіх скляних панелей). Інстанс, що хоч раз став твердим, лишається у списку до звільнення
 * (solid_unlist), а solid дублюється в копії (gm_sbox[k].on): перемикання — запис прапорця, індекс k стабільний, тож
 * сітка твердих (нижче) від перемикань не залежить. gm_collision_solid пропускає записи з on = 0. */
/* Сітка твердих (place_free: rmHouse4Right — 93 виклики на кадр × 139 твердих = 12 900 перевірок bbox на кадр).
 * Комірки GRID_CELL × GRID_CELL (координати поза кімнатою притиснуті до крайніх комірок — притискання монотонне, тож
 * перетин bbox не губиться) зберігають k записів з дійсною копією bbox (gr = 1). Запис, чия копія застаріла
 * (gm_bbox_dirty → gm_solid_loosen), новий, неактивний на момент побудови чи надто великий — у вільному списку
 * (s_loose, gr = 0), який переглядається повністю. Інваріант при дійсній сітці: gr = 1 ⇒ ok = 1 і запис лежить у
 * комірках своєї копії; кожен запис з gr = 0 — у s_loose рівно раз. Сітка перебудовується, коли змінилась
 * нумерація (solid_unlist), розміри кімнати або вільний список виріс на GRID_LOOSE_MAX від побудови. */
#define GRID_SHIFT 6
#define GRID_SPAN_MAX 32
#define GRID_LOOSE_MAX 48
static int s_grid_ok, s_grid_w, s_grid_h, s_grid_rw, s_grid_rh;
static int *s_gstart, *s_gitem, s_gcells_cap, s_gitem_cap;
static int *s_loose, s_nloose, s_nloose_max;   /* s_nloose_max — межа до перебудови (після побудови + GRID_LOOSE_MAX) */
static unsigned *s_gstamp, s_qstamp;
void gm_solid_loosen(int k) {
    gm_sbox[k].gr = 0;
    if (!s_grid_ok) return;
    if (s_nloose >= s_nloose_max) { s_grid_ok = 0; return; }
    s_loose[s_nloose++] = k;
}
static void solid_unlist(GMInstance *in) {
    GMInstance *last;
    if (in->solid_idx < 0) return;
    last = s_solid[--s_nsolid];
    s_solid[in->solid_idx] = last;
    gm_sbox[in->solid_idx] = gm_sbox[s_nsolid];
    last->solid_idx = in->solid_idx;
    in->solid_idx = -1;
    s_grid_ok = 0;   /* нумерація змінилась */
}
/* Додавання в список твердих — окремою функцією: те саме розщеплення, що GCC робив сам (set_solid.part.0) з межею
 * бюджету (закріплення рішень, див. початок файлу) */
static void __attribute__((noinline)) set_solid_add(GMInstance *in) GM_PIN("set_solid.part.0");
static void set_solid_add(GMInstance *in) {
    if (s_nsolid == s_solid_cap) {
        s_solid_cap = s_solid_cap ? s_solid_cap * 2 : 256;
        s_solid = (GMInstance **)gm_xrealloc(s_solid, sizeof(GMInstance *) * (size_t)s_solid_cap, "solid list");
        gm_sbox = (GMSolidBox *)gm_xrealloc(gm_sbox, sizeof(GMSolidBox) * (size_t)s_solid_cap, "solid boxes");
        s_loose = (int *)gm_xrealloc(s_loose, sizeof(int) * (size_t)s_solid_cap, "solid loose list");
        s_gstamp = (unsigned *)gm_xrealloc(s_gstamp, sizeof(unsigned) * (size_t)s_solid_cap, "solid grid stamps");
        s_grid_ok = 0;
    }
    in->solid_idx = s_nsolid;
    gm_sbox[s_nsolid].ok = 0;
    gm_sbox[s_nsolid].on = 1;
    gm_sbox[s_nsolid].gr = 0;
    s_gstamp[s_nsolid] = 0;
    s_solid[s_nsolid++] = in;
    if (s_grid_ok) {
        if (s_nloose >= s_nloose_max) s_grid_ok = 0;
        else s_loose[s_nloose++] = in->solid_idx;
    }
}
static void set_solid(GMInstance *in, int on) {
    on = on ? 1 : 0;
    in->solid = on;
    if (in->solid_idx >= 0) gm_sbox[in->solid_idx].on = (unsigned char)on;
    else if (on) set_solid_add(in);
}
static unsigned s_seq;
static short **s_desc;          /* об'єкт → [кількість, об'єкт, нащадки…] (ліниво) */
/* Кеш gm_iter_identity: непорожні в кімнаті списки серед об'єкта й нащадків. Дійсний, доки жоден список
 * не став порожнім чи непорожнім (s_nonempty_epoch). Раніше — перебір усіх нащадків на кожен виклик
 * (objSolid — 51 нащадок; place_meeting у циклах scrCollisionLineExt). */
typedef struct { unsigned epoch; short nd, full; short dobj[GM_ITER_MAXD]; } IdCache;
static IdCache **s_idc;
static unsigned s_nonempty_epoch = 1;
/* Епоха складу інстансів для кешу with (gm_with_begin): змінюється з будь-якою зміною списків за об'єктом (додавання,
 * ущільнення), seq (лише при додаванні) чи прапорців active / inactive — від цього й лише від цього залежить
 * результат gm_iter_identity. */
static unsigned s_with_epoch = 1;

static void obj_list_push(GMInstance *inst) {
    int o = inst->object;
    if (o < 0 || o >= gm_object_count) return;
    if (!s_obj) {
        s_obj = (GMInstance ***)gm_xcalloc((size_t)gm_object_count, sizeof(*s_obj), "object lists");
        s_obj_n = (int *)gm_xcalloc((size_t)gm_object_count, sizeof(int), "object list sizes");
        s_obj_cap = (int *)gm_xcalloc((size_t)gm_object_count, sizeof(int), "object list caps");
    }
    if (s_obj_n[o] == s_obj_cap[o]) {
        s_obj_cap[o] = s_obj_cap[o] ? s_obj_cap[o] * 2 : 8;
        s_obj[o] = (GMInstance **)gm_xrealloc(s_obj[o], sizeof(**s_obj) * (size_t)s_obj_cap[o], "object list");
    }
    if (s_obj_n[o] == 0) s_nonempty_epoch++;   /* список став непорожнім: кеш gm_iter_identity застарів */
    s_with_epoch++;
    s_obj[o][s_obj_n[o]++] = inst;
}
static const short *descendants(int object) {
    int k, n = 0;
    short *d;
    if (!s_desc) s_desc = (short **)gm_xcalloc((size_t)gm_object_count, sizeof(*s_desc), "descendants");
    if (s_desc[object]) return s_desc[object];
    for (k = 0; k < gm_object_count; k++) n += gm_object_is_a(k, object);
    d = (short *)gm_xrealloc(0, sizeof(short) * (size_t)(n + 1), "descendant list");
    d[0] = (short)n;
    for (k = 0, n = 1; k < gm_object_count; k++) if (gm_object_is_a(k, object)) d[n++] = (short)k;
    s_desc[object] = d;
    return d;
}

/* id → позиція в s_list (R1.9.1, бій автора на нижньому поверсі метро: у кадрі вбивства Step гравця — 11 мс, з них
 * 66 % — gm_instance_by_id лінійним переглядом ≈ 300 інстансів з промахом кешу на кожен, на кожне my_id.поле після
 * instance_create). Таблиця з відкритою адресацією; значення — позиція + 1 (0 — порожньо). Доповнюється в list_push;
 * після ущільнення s_list (cleanup_deleted) — недійсна, перебудовується при наступному пошуку. Якщо в s_list два
 * інстанси з однаковим id (s_idmap_dup) — колишній лінійний перегляд. Інакше результат той самий: єдиний інстанс з
 * цим id, якщо він active && !inactive, — інакше 0 (лінійний перегляд далі нічого б не знайшов). */
static int *s_idmap;
static unsigned s_idmap_cap;
static int s_idmap_ok, s_idmap_dup;
static void idmap_insert(int pos) {
    int id = s_list[pos]->id;
    unsigned h = ((unsigned)id * 2654435761u) & (s_idmap_cap - 1);
    while (s_idmap[h]) {
        if (s_list[s_idmap[h] - 1]->id == id) { s_idmap_dup = 1; return; }
        h = (h + 1) & (s_idmap_cap - 1);
    }
    s_idmap[h] = pos + 1;
}
static void idmap_rebuild(void) {
    unsigned cap = 64;
    int k;
    while (cap < (unsigned)s_count * 2u + 16u) cap <<= 1;
    if (cap != s_idmap_cap) {
        free(s_idmap);
        s_idmap = (int *)calloc(cap, sizeof(int));
        s_idmap_cap = s_idmap ? cap : 0;
        if (!s_idmap) { gm_alloc_fail("instance id map", (unsigned long)(cap * sizeof(int))); s_idmap_ok = 0; return; }
    } else memset(s_idmap, 0, sizeof(int) * cap);
    s_idmap_dup = 0;
    for (k = 0; k < s_count; k++) idmap_insert(k);
    s_idmap_ok = 1;
}

static void list_push(GMInstance *inst) {
    inst->seq = ++s_seq;
    obj_list_push(inst);
    if (s_count == s_cap) {
        s_cap = s_cap ? s_cap * 2 : 512;
        s_list = (GMInstance **)gm_xrealloc(s_list, sizeof(*s_list) * (size_t)s_cap, "instance list");
        s_draw = (GMInstance **)gm_xrealloc(s_draw, sizeof(*s_draw) * (size_t)s_cap, "draw list");
    }
    s_list[s_count] = inst;
    s_draw[s_count] = inst;
    s_count++;
    if (s_idmap_ok) {
        if ((unsigned)s_count * 2u + 16u > s_idmap_cap) s_idmap_ok = 0;   /* перебудова з більшою таблицею */
        else idmap_insert(s_count - 1);
    }
}

static int object_is_a_walk(int object, int ancestor) {
    int guard = 0;
    while (object >= 0 && object < gm_object_count && guard++ < 64) {
        if (object == ancestor) return 1;
        object = gm_objects[object].parent;
    }
    return 0;
}
/* O(1): для кожного запитаного предка — таблиця «об'єкт → нащадок?», побудована тим самим підйомом
 * ланцюжком батьків (раніше — підйом на кожен виклик: 15 % часу логіки туторіалу). */
int gm_object_is_a(int object, int ancestor) {
    static unsigned char **tab;
    if (object < 0 || object >= gm_object_count) return 0;
    if (ancestor < 0 || ancestor >= gm_object_count) return object_is_a_walk(object, ancestor);
    if (!tab && !(tab = (unsigned char **)calloc((size_t)gm_object_count, sizeof(*tab)))) {
        gm_alloc_fail("object_is_a table", (unsigned long)gm_object_count * sizeof(*tab));
        return object_is_a_walk(object, ancestor);
    }
    if (!tab[ancestor]) {
        int k;
        unsigned char *t = (unsigned char *)malloc((size_t)gm_object_count);
        if (!t) { gm_alloc_fail("object_is_a row", (unsigned long)gm_object_count); return object_is_a_walk(object, ancestor); }
        for (k = 0; k < gm_object_count; k++) t[k] = (unsigned char)object_is_a_walk(k, ancestor);
        tab[ancestor] = t;
    }
    return tab[ancestor][object];
}

void gm_iter_draw(GMIter *it) { it->pos = 0; it->count = s_count; it->kind = 0; it->object = -1; it->nd = 0; }
void gm_iter_object(GMIter *it, int object) {
    it->pos = 0; it->kind = 1; it->object = object; it->nd = 0;
    it->count = (s_obj && object >= 0 && object < gm_object_count) ? s_obj_n[object] : 0;
}
void gm_iter_identity(GMIter *it, int object) {
    IdCache *c;
    int k;
    it->pos = 0; it->count = s_count; it->object = object; it->nd = 0;
    if (object < 0 || object >= gm_object_count || !s_obj) { it->kind = 1; it->count = 0; return; }
    if (!s_idc) s_idc = (IdCache **)gm_xcalloc((size_t)gm_object_count, sizeof(*s_idc), "id cache");
    c = s_idc[object];
    if (!c) c = s_idc[object] = (IdCache *)gm_xcalloc(1, sizeof(IdCache), "id cache entry");
    if (c->epoch != s_nonempty_epoch) {
        const short *d = descendants(object);
        /* межа — за кількістю непорожніх у кімнаті списків (objFurniture має 283 нащадки, але в кімнаті їх небагато) */
        c->nd = 0; c->full = 0;
        for (k = 1; k <= d[0]; k++)
            if (s_obj_n[d[k]] > 0) {
                if (c->nd == GM_ITER_MAXD) { c->full = 1; c->nd = 0; break; }   /* запасний шлях: повний перегляд */
                c->dobj[c->nd++] = d[k];
            }
        c->epoch = s_nonempty_epoch;
    }
    if (c->full) { it->kind = 2; return; }
    it->kind = 3;
    for (k = 0; k < c->nd; k++) {
        it->dobj[k] = c->dobj[k]; it->dpos[k] = 0; it->dcnt[k] = s_obj_n[c->dobj[k]];
    }
    it->nd = c->nd;
}
GMInstance *gm_iter_next(GMIter *it) {
    if (it->kind == 1) {
        int o = it->object;
        while (it->pos < it->count && it->pos < s_obj_n[o]) {
            GMInstance *in = s_obj[o][it->pos++];
            if (in->active && !in->inactive) return in;
        }
        return 0;
    }
    if (it->kind == 3) {
        for (;;) {
            int k, best = -1;
            unsigned bs = 0;
            GMInstance *in;
            for (k = 0; k < it->nd; k++) {
                int o = it->dobj[k];
                if (it->dpos[k] < it->dcnt[k] && it->dpos[k] < s_obj_n[o]) {
                    unsigned sq = s_obj[o][it->dpos[k]]->seq;
                    if (best < 0 || sq < bs) { best = k; bs = sq; }
                }
            }
            if (best < 0) return 0;
            in = s_obj[it->dobj[best]][it->dpos[best]++];
            if (in->active && !in->inactive) return in;
        }
    }
    while (it->pos < it->count && it->pos < s_count) {
        GMInstance *in = (it->kind == 0) ? s_draw[it->pos] : s_list[it->pos];
        it->pos++;
        if (!in->active || in->inactive) continue;
        if (it->kind == 1 && in->object != it->object) continue;
        if (it->kind == 2 && !gm_object_is_a(in->object, it->object)) continue;
        return in;
    }
    return 0;
}

/* instance_deactivate_* / instance_activate_* (OpenGMK: InstanceState::Inactive) */
static int s_reorder HM_BSS_TAIL;       /* перше прибирання в кімнаті перебудовує списки, навіть коли серед своїх знищених немає */
static int s_inact_n HM_BSS_TAIL;       /* номер деактивації: порядок списку неактивних раннера ([кімната + 0x74]) */
/* seq, списки за об'єктом і номери id — за s_list */
static HM_TAIL void order_set(void) {
    int k;
    for (k = 0; s_obj && k < gm_object_count; k++) s_obj_n[k] = 0;
    for (k = 0; k < s_count; k++) {
        GMInstance *in = s_list[k];
        in->seq = (unsigned)k + 1u;
        s_obj[in->object][s_obj_n[in->object]++] = in;
    }
    s_seq = (unsigned)s_count;
    s_idmap_ok = 0;
    s_with_epoch++;
}
static HM_TAIL void order_from_draw(void) {
    memcpy(s_list, s_draw, sizeof(*s_list) * (size_t)s_count);
    order_set();
}
/* Раннер 0x4b061c: деактивовані йдуть з головного списку (тут — лише позначка), активовані — в його кінець у порядку
 * деактивації; списки за об'єктом перебудовуються. object = GM_ALL — усі. */
static HM_TAIL void deactivate7(int object, GMInstance *except) {
    int k, any = 0;
    for (k = 0; k < s_count; k++) {
        GMInstance *in = s_draw[k];
        if (!in->active || in->inactive || in == except || (object != GM_ALL && !gm_object_is_a(in->object, object))) continue;
        in->inactive = ++s_inact_n;
        any = 1;
    }
    if (any) order_from_draw();
}
static HM_TAIL void activate7(int object, GMInstance *except) {
    int k, m = 0, n = 0, j;
    GMInstance **t = s_list;   /* тимчасове місце: order_from_draw однаково перепише s_list. Не malloc: у rmEurogamer тайли підлоги займають усю
                                * RAM, і навіть 896 байтів посеред кадру не було де взяти — гра спинялась (2026-12-29) */
    for (k = 0; k < s_count; k++) {
        GMInstance *in = s_draw[k];
        if (in->inactive && in->active && in != except && (object == GM_ALL || gm_object_is_a(in->object, object))) {
            for (j = n++; j > 0 && t[j - 1]->inactive > in->inactive; j--) t[j] = t[j - 1];   /* здебільшого вже по порядку */
            t[j] = in;
        } else s_draw[m++] = in;
    }
    for (k = 0; k < n; k++) { t[k]->inactive = 0; s_draw[m++] = t[k]; }
    if (n) order_from_draw();
}
void gm_deactivate_all(GMInstance *except) {
    int k;
    if (GM_RUN7) { deactivate7(GM_ALL, except); return; }
    s_with_epoch++;
    for (k = 0; k < s_count; k++) if (s_list[k]->active && s_list[k] != except) s_list[k]->inactive = 1;
}
void gm_activate_all(void) {
    int k;
    if (GM_RUN7) { activate7(GM_ALL, 0); return; }
    s_with_epoch++;
    for (k = 0; k < s_count; k++) s_list[k]->inactive = 0;
}
void gm_deactivate_object(int object, GMInstance *except, int on) {
    int k;
    if (GM_RUN7) {
        if (on) deactivate7(object, except);
        else activate7(object, except);
        return;
    }
    for (k = 0; k < s_count; k++) {
        GMInstance *in = s_list[k];
        if (in->active && in != except && (object == GM_ALL || gm_object_is_a(in->object, object))) { in->inactive = on; s_with_epoch++; }
    }
}

GMInstance *gm_instance_by_id(int id) {
    int k;
    if (!s_idmap_ok) idmap_rebuild();
    if (s_idmap_ok && !s_idmap_dup) {
        unsigned h = ((unsigned)id * 2654435761u) & (s_idmap_cap - 1);
        while (s_idmap[h]) {
            GMInstance *in = s_list[s_idmap[h] - 1];
            if (in->id == id) return (in->active && !in->inactive) ? in : 0;
            h = (h + 1) & (s_idmap_cap - 1);
        }
        return 0;
    }
    for (k = 0; k < s_count; k++)
        if (s_list[k]->active && !s_list[k]->inactive && s_list[k]->id == id) return s_list[k];
    return 0;
}
int gm_instance_count_total(void) {
    int k, n = 0;
    for (k = 0; k < s_count; k++) n += s_list[k]->active && !s_list[k]->inactive;
    return n;
}
GMInstance *gm_instance_nth(int n) {
    int k;
    for (k = 0; k < s_count; k++)
        if (s_draw[k]->active && !s_draw[k]->inactive && n-- == 0) return s_draw[k];
    return 0;
}

static void arr_tab_free(void *tab);

/* Пам'ять інстанса — рядок кешу EE (64 байти, див. rt.h). У Windows (mingw, hm_sdl.exe) memalign немає:
 * __mingw_aligned_malloc і парний __mingw_aligned_free. */
#ifdef _WIN32
static GMInstance *inst_alloc_mem(void) { return (GMInstance *)__mingw_aligned_malloc(sizeof(GMInstance), 64); }
static void inst_free_mem(GMInstance *in) { __mingw_aligned_free(in); }
#else
static GMInstance *inst_alloc_mem(void) { return (GMInstance *)memalign(64, sizeof(GMInstance)); }
static void inst_free_mem(GMInstance *in) { free(in); }
#endif

static void instance_free(GMInstance *in) {
    in->solid = 0;
    solid_unlist(in);   /* зі списку твердих */
    while (in->arrays) {
        GMArrCell *c = in->arrays;
        in->arrays = *(GMArrCell **)c;
        free(c);
    }
    arr_tab_free(in->arrtab);
    free(in->vars);
    inst_free_mem(in);
}

/* Чи вимикався якийсь інстанс (active = 0) після останнього прибирання (R1.9.6, бій Overdose: прохід усіх списків
 * за об'єктом щокадру ≈ 0.8 % кадру, хоча здебільшого ніхто не знищений). Кожне вимкнення збільшує й s_with_epoch,
 * тож без нього списки й кеші ті самі — прохід нічого не змінив би. --opt-off 67108864 — прибирання щокадру. */
static int s_dead_pending = 1;

/* Раннер 0x4b05c0: хтось знищений — списки за об'єктом перебудовуються з головного (s_draw). Один прохід замість трьох у
 * cleanup_deleted: seq, object і active — в одному рядку кешу. */
static HM_TAIL void cleanup_reorder(void) {
    int k, m = 0, was = 0, now = 0;
    if ((!s_dead_pending && !s_reorder) || !s_obj) return;   /* s_obj = 0 — ще не було жодного інстанса */
    s_dead_pending = s_reorder = 0;
    for (k = 0; k < gm_object_count; k++) { was += s_obj_n[k] > 0; s_obj_n[k] = 0; }
    for (k = 0; k < s_count; k++) {
        GMInstance *in = s_draw[k];
        int o = in->object;
        if (!in->active) { instance_free(in); continue; }
        s_draw[m] = s_list[m] = in;
        in->seq = (unsigned)++m;
        if (s_obj_n[o] == 0) now++;
        s_obj[o][s_obj_n[o]++] = in;
    }
    if (now != was) s_nonempty_epoch++;   /* списки тут лише коротшають: змінилась кількість — якийсь спорожнів */
    s_seq = (unsigned)m;
    s_count = m;
    s_idmap_ok = 0;
    s_with_epoch++;
}

static void cleanup_deleted(int keep_persistent_only) {
    int k, n = 0, m = 0;
    if (!keep_persistent_only && !s_dead_pending && !(gm_rt_opt_off & 67108864u)) return;
    s_dead_pending = 0;
    s_with_epoch++;
    if (s_obj) {   /* списки за об'єктом — те саме правило, до звільнення інстансів */
        int o;
        for (o = 0; o < gm_object_count; o++) {
            int w = 0;
            for (k = 0; k < s_obj_n[o]; k++) {
                GMInstance *in = s_obj[o][k];
                if (in->active && (!keep_persistent_only || in->persistent)) s_obj[o][w++] = in;
            }
            if (w == 0 && s_obj_n[o] > 0) s_nonempty_epoch++;
            s_obj_n[o] = w;
        }
    }
    for (k = 0; k < s_count; k++) {
        GMInstance *in = s_list[k];
        int keep = in->active && (!keep_persistent_only || in->persistent);
        if (keep) s_list[n++] = in;
    }
    for (k = 0; k < s_count; k++) {
        GMInstance *in = s_draw[k];
        int keep = in->active && (!keep_persistent_only || in->persistent);
        if (keep) s_draw[m++] = in;
        else instance_free(in);
    }
    if (n != s_count) s_idmap_ok = 0;   /* позиції в s_list змінились */
    s_count = n;
}

/* Стабільне сортування порядку малювання за depth (більша глибина — раніше) */
static void draw_sort(void) {
    int i, j;
    for (i = 1; i < s_count; i++) {
        GMInstance *v = s_draw[i];
        j = i - 1;
        while (j >= 0 && s_draw[j]->depth < v->depth) {
            s_draw[j + 1] = s_draw[j];
            j--;
        }
        s_draw[j + 1] = v;
    }
}

void *gm_xrealloc(void *p, size_t n, const char *what) {
    void *q = realloc(p, n ? n : 1);
    if (!q) { gm_alloc_fail(what, (unsigned long)n); fprintf(stderr, "[gm] out of memory: %s (%lu B)\n", what, (unsigned long)n); fflush(stderr); abort(); }
    return q;
}
void * __attribute__((noinline)) gm_xcalloc(size_t n, size_t sz, const char *what) {   /* закріплення рішень (див. початок файлу) */
    void *q = calloc(n ? n : 1, sz ? sz : 1);
    if (!q) { gm_alloc_fail(what, (unsigned long)n * (unsigned long)sz); fprintf(stderr, "[gm] out of memory: %s (%lu x %lu B)\n", what, (unsigned long)n, (unsigned long)sz); fflush(stderr); abort(); }
    return q;
}

static GMInstance *instance_new(int id, gm_real x, gm_real y, int object) {
    const GMObjectDef *o = &gm_objects[object];
    GMInstance *in = (GMInstance *)inst_alloc_mem();   /* рядок кешу EE (див. rt.h) */
    int k;
    if (!in) { gm_alloc_fail("instance", (unsigned long)sizeof *in); fprintf(stderr, "[gm] out of memory: instance of object %d\n", object); fflush(stderr); abort(); }
    memset(in, 0, sizeof *in);
    in->id = id;
    in->object = object;
    in->active = 1;
    s_with_epoch++;
    in->x = in->xprevious = in->xstart = x;
    in->y = in->yprevious = in->ystart = y;
    in->gravity_direction = 270;
    in->sprite_index = o->sprite;
    in->mask_index = o->mask;
    in->image_speed = 1;
    in->image_xscale = in->image_yscale = 1;
    in->image_alpha = 1;
    in->image_blend = 0xFFFFFF;
    in->depth = (gm_real)o->depth;
    in->visible = o->visible;
    in->solid_idx = -1;
    set_solid(in, o->solid);
    in->persistent = o->persistent;
    for (k = 0; k < GM_ALARMS; k++) in->alarm[k] = -1;
    in->path_index = -1;
    in->path_scale = 1;
    in->timeline_index = -1;
    in->timeline_speed = 1;
    gm_bbox_dirty(in);
    in->vars = (GMValue *)gm_xrealloc(0, sizeof(GMValue) * (USER_VARS > 0 ? USER_VARS : 1), "instance variables");
    for (k = 0; k < USER_VARS; k++) {
        in->vars[k].r = 0;
        in->vars[k].s = GM_UNSET_MARK;
    }
    list_push(in);
    return in;
}

GMInstance *gm_instance_create(gm_real x, gm_real y, int object) {
    GMInstance *in;
    if (object < 0 || object >= gm_object_count || !gm_objects[object].name) {
        gm_runtime_error("instance_create: object does not exist");
        return 0;
    }
    in = instance_new(++gm_state.last_instance_id, x, y, object);
    if (gm_inst_log_hook) gm_inst_log_hook(1, in);
    gm_run_instance_event(GM_EV_CREATE, 0, in, in);
    return in;
}

void (*gm_inst_log_hook)(int created, const GMInstance *in);

void gm_instance_destroy(GMInstance *inst) {
    if (!inst || !inst->active) return;
    if (gm_inst_log_hook) gm_inst_log_hook(0, inst);
    gm_run_instance_event(GM_EV_DESTROY, 0, inst, inst);
    inst->active = 0;
    s_dead_pending = 1;
    s_with_epoch++;
}

/* ====================================================================== */
/* Змінні інстанса (вбудовані + гри)                                      */
/* ====================================================================== */
struct GMArrCell {
    GMArrCell *next;            /* список усіх комірок (володіння, звільнення) — перше поле */
    GMArrCell *hnext;           /* ланцюжок кошика хеш-таблиці */
    int var, i, j;
    GMValue v;
};
/* Комірки масивів: зв'язаний список + хеш-таблиця кошиків, коли комірок більше ARR_HASH_FROM (раніше — лише
 * список: кожен доступ лінійний; у рушія освітлення ~600 комірок — 28 % часу логіки туторіалу). Семантика та сама. */
#define ARR_HASH_FROM 16
typedef struct { unsigned cap; GMArrCell **b; } ArrTab;
static unsigned arr_hash(int var, int i, int j) {
    return ((unsigned)var * 73856093u) ^ ((unsigned)i * 19349663u) ^ ((unsigned)j * 83492791u);
}
static void arr_tab_free(void *tab) {
    ArrTab *t = (ArrTab *)tab;
    if (!t) return;
    free(t->b);
    free(t);
}
static int arr_tab_build(GMArrCell *head, void **tabp, unsigned cap) {
    ArrTab *t = (ArrTab *)malloc(sizeof(ArrTab));
    GMArrCell *c;
    if (!t) { gm_alloc_fail("array hash", (unsigned long)sizeof(ArrTab)); return 0; }
    t->cap = cap;
    t->b = (GMArrCell **)calloc(cap, sizeof(GMArrCell *));
    if (!t->b) { gm_alloc_fail("array hash buckets", (unsigned long)(cap * sizeof(GMArrCell *))); free(t); return 0; }
    for (c = head; c; c = c->next) {
        unsigned h = arr_hash(c->var, c->i, c->j) & (cap - 1);
        c->hnext = t->b[h];
        t->b[h] = c;
    }
    arr_tab_free(*tabp);
    *tabp = t;
    return 1;
}
static GMValue *arr_cell(GMArrCell **head, void **tabp, unsigned *np, int var, int i, int j, int create) {
    GMArrCell *c;
    ArrTab *t = (ArrTab *)*tabp;
    if (t) {
        for (c = t->b[arr_hash(var, i, j) & (t->cap - 1)]; c; c = c->hnext)
            if (c->var == var && c->i == i && c->j == j) return &c->v;
    } else {
        for (c = *head; c; c = c->next)
            if (c->var == var && c->i == i && c->j == j) return &c->v;
    }
    if (!create) return 0;
    c = (GMArrCell *)gm_xrealloc(0, sizeof(GMArrCell), "array cell");
    c->var = var;
    c->i = i;
    c->j = j;
    c->v = GM_UNDEF;
    c->next = *head;
    *head = c;
    c->hnext = 0;
    (*np)++;
    if (t) {
        if (*np > t->cap - t->cap / 4) arr_tab_build(*head, tabp, t->cap * 2);   /* перебудова зі вставленою */
        else {
            unsigned h = arr_hash(var, i, j) & (t->cap - 1);
            c->hnext = t->b[h];
            t->b[h] = c;
        }
    } else if (*np > ARR_HASH_FROM) {
        arr_tab_build(*head, tabp, 64);
    }
    return &c->v;
}

static void unknown_var(const char *what, int var) {
    char buf[160];
    snprintf(buf, sizeof buf, "unknown variable %s %s", what,
             (var >= 0 && var < GM_INST_VAR_COUNT) ? gm_inst_var_names[var] : "?");
    gm_runtime_error(buf);
}
static void __attribute__((noinline, noclone)) unknown_var_call(const char *what, int var) GM_PIN("unknown_var");
static void unknown_var_call(const char *what, int var) { unknown_var(what, var); }   /* закріплення рішень */

static const GMSpriteDef *spr(int s) { return (s >= 0 && s < gm_sprite_count && gm_sprites[s].name) ? &gm_sprites[s] : 0; }

GMValue gm_iget(GMInstance *in, int var) {
    const GMSpriteDef *sp;
    if (var >= GM_INST_BUILTIN_COUNT) {
        GMValue v = in->vars[var - GM_INST_BUILTIN_COUNT];
        if (GM_IS_UNSET(v)) {
            unknown_var("", var);
            return GM_UNDEF;
        }
        return v;
    }
    switch (var) {
    case GMV_x: return gm_num(in->x);
    case GMV_y: return gm_num(in->y);
    case GMV_xprevious: return gm_num(in->xprevious);
    case GMV_yprevious: return gm_num(in->yprevious);
    case GMV_xstart: return gm_num(in->xstart);
    case GMV_ystart: return gm_num(in->ystart);
    case GMV_hspeed: return gm_num(in->hspeed);
    case GMV_vspeed: return gm_num(in->vspeed);
    case GMV_direction: return gm_num(in->direction);
    case GMV_speed: return gm_num(in->speed);
    case GMV_friction: return gm_num(in->friction);
    case GMV_gravity: return gm_num(in->gravity);
    case GMV_gravity_direction: return gm_num(in->gravity_direction);
    case GMV_object_index: return gm_num((gm_real)in->object);
    case GMV_id: return gm_num((gm_real)in->id);
    case GMV_solid: return gm_num((gm_real)in->solid);
    case GMV_persistent: return gm_num((gm_real)in->persistent);
    case GMV_mask_index: return gm_num((gm_real)in->mask_index);
    case GMV_visible: return gm_num((gm_real)in->visible);
    case GMV_sprite_index: return gm_num((gm_real)in->sprite_index);
    case GMV_image_index: return gm_num(in->image_index);
    case GMV_image_speed: return gm_num(in->image_speed);
    case GMV_depth: return gm_num(in->depth);
    case GMV_image_xscale: return gm_num(in->image_xscale);
    case GMV_image_yscale: return gm_num(in->image_yscale);
    case GMV_image_angle: return gm_num(in->image_angle);
    case GMV_image_alpha: return gm_num(in->image_alpha);
    case GMV_image_blend: return gm_num((gm_real)in->image_blend);
    case GMV_image_number: sp = spr(in->sprite_index); return gm_num((gm_real)(sp ? sp->frames : 0));
    case GMV_sprite_width: sp = spr(in->sprite_index); return gm_num(sp ? (gm_real)sp->width * in->image_xscale : 0);
    case GMV_sprite_height: sp = spr(in->sprite_index); return gm_num(sp ? (gm_real)sp->height * in->image_yscale : 0);
    /* OpenGMK gml/runtime.rs SpriteXoffset / SpriteYoffset: origin спрайта без множення на масштаб */
    case GMV_sprite_xoffset: sp = spr(in->sprite_index); return gm_num(sp ? (gm_real)sp->xorig : 0);
    case GMV_sprite_yoffset: sp = spr(in->sprite_index); return gm_num(sp ? (gm_real)sp->yorig : 0);
    case GMV_bbox_left: gm_update_bbox(in); return gm_num((gm_real)in->bbox_left);
    case GMV_bbox_right: gm_update_bbox(in); return gm_num((gm_real)in->bbox_right);
    case GMV_bbox_top: gm_update_bbox(in); return gm_num((gm_real)in->bbox_top);
    case GMV_bbox_bottom: gm_update_bbox(in); return gm_num((gm_real)in->bbox_bottom);
    case GMV_alarm: return gm_num(in->alarm[0]);
    case GMV_path_index: return gm_num(in->path_index);
    case GMV_path_position: return gm_num(in->path_position);
    case GMV_path_positionprevious: return gm_num(in->path_positionprevious);
    case GMV_path_speed: return gm_num(in->path_speed);
    case GMV_path_scale: return gm_num(in->path_scale);
    case GMV_path_orientation: return gm_num(in->path_orientation);
    case GMV_path_endaction: return gm_num(in->path_endaction);
    case GMV_timeline_index: return gm_num(in->timeline_index);
    case GMV_timeline_position: return gm_num(in->timeline_position);
    case GMV_timeline_speed: return gm_num(in->timeline_speed);
    default: break;
    }
    unknown_var_call("builtin", var);
    return GM_UNDEF;
}

static int num_arg(GMValue v, const char *what) {
    if (v.s) gm_runtime_error(what);
    return round_int_call(v.r);
}

/* Типізоване читання змінної гри (gm_typed.h): gm_iget без пакування GMValue — typeinfer.py довів, що там не рядок */
gm_real gmn_iget_var(GMInstance *in, int var) {
    const GMValue *v = &in->vars[var - GM_INST_BUILTIN_COUNT];
    if (GM_IS_UNSET(*v)) {
        unknown_var_call("", var);
        return 0;
    }
    return gmn_num(*v);
}
void gm_iset(GMInstance *in, int var, GMValue v) {
    if (var >= GM_INST_BUILTIN_COUNT) {
        in->vars[var - GM_INST_BUILTIN_COUNT] = v;
        return;
    }
    if (v.s) {
        gm_runtime_error("string assigned to builtin variable");
        return;
    }
    switch (var) {
    case GMV_x: in->x = v.r; bbox_dirty_call(in); return;
    case GMV_y: in->y = v.r; bbox_dirty_call(in); return;
    case GMV_xprevious: in->xprevious = v.r; return;
    case GMV_yprevious: in->yprevious = v.r; return;
    case GMV_xstart: in->xstart = v.r; return;
    case GMV_ystart: in->ystart = v.r; return;
    case GMV_hspeed: gm_set_hspeed(in, v.r); return;
    case GMV_vspeed: gm_set_vspeed(in, v.r); return;
    case GMV_direction: gm_set_direction(in, v.r); return;
    case GMV_speed: gm_set_speed(in, v.r); return;
    case GMV_friction: in->friction = v.r; return;
    case GMV_gravity: in->gravity = v.r; return;
    case GMV_gravity_direction: in->gravity_direction = v.r; return;
    case GMV_solid: set_solid(in, gm_truthy(v)); return;
    case GMV_persistent: in->persistent = gm_truthy(v); return;
    case GMV_mask_index: in->mask_index = num_arg(v, "mask_index"); bbox_dirty_call(in); return;
    case GMV_visible: in->visible = gm_truthy(v); return;
    case GMV_sprite_index: {
        /* OpenGMK instance.rs set_sprite_index: якщо кадрів нового спрайта (0 для неіснуючого) не більше за
         * floor(image_index) — image_index скидається в 0 (перевіряється й тоді, коли спрайт не змінився) */
        int si = num_arg(v, "sprite_index");
        const GMSpriteDef *sd = spr(si);
        if (si != in->sprite_index) { in->sprite_index = si; bbox_dirty_call(in); }
        if ((gm_real)(sd ? sd->frames : 0) <= R_FLOOR(in->image_index)) in->image_index = 0;
        return;
    }
    case GMV_image_index: in->image_index = v.r; return;
    case GMV_image_speed: in->image_speed = v.r; return;
    case GMV_depth: in->depth = v.r; return;
    case GMV_image_xscale: in->image_xscale = v.r; bbox_dirty_call(in); return;
    case GMV_image_yscale: in->image_yscale = v.r; bbox_dirty_call(in); return;
    case GMV_image_angle: in->image_angle = v.r; bbox_dirty_call(in); return;
    case GMV_image_alpha: in->image_alpha = v.r; return;
    case GMV_image_blend: in->image_blend = num_arg(v, "image_blend"); return;
    case GMV_alarm: in->alarm[0] = gm_round(v.r); return;   /* як alarm[0], див. gm_iset2 */
    case GMV_path_position:   /* обмеження 0…1 при записі (раннер 0x4acb90, OpenGMK) */
        in->path_position = v.r < 0 ? (gm_real)0 : v.r > 1 ? (gm_real)1 : v.r; return;
    case GMV_path_speed: in->path_speed = v.r; return;
    case GMV_path_scale: in->path_scale = v.r; return;
    case GMV_path_orientation: in->path_orientation = v.r; return;
    case GMV_path_endaction: in->path_endaction = v.r; return;
    case GMV_timeline_index: in->timeline_index = v.r; return;
    case GMV_timeline_position: in->timeline_position = v.r; return;
    case GMV_timeline_speed: in->timeline_speed = v.r; return;
    default: break;
    }
    unknown_var_call("read-only/unsupported builtin", var);
}

GMValue gm_iget2(GMInstance *in, int var, GMValue i, GMValue j) {
    int ii = gm_round_int(i.r), jj = gm_round_int(j.r);
    GMValue *c;
    if (var == GMV_alarm) {
        if (ii == 0 && jj >= 0 && jj < GM_ALARMS) return gm_num(in->alarm[jj]);
        return GM_UNDEF;
    }
    if (var < GM_INST_BUILTIN_COUNT) {
        if (ii == 0 && jj == 0) return gm_iget(in, var);
        unknown_var("array of builtin", var);
        return GM_UNDEF;
    }
    if (ii == 0 && jj == 0) {   /* a ≡ a[0,0] у GML: гілка gm_iget для змінної користувача (закріплення рішень) */
        GMValue v = in->vars[var - GM_INST_BUILTIN_COUNT];
        if (GM_IS_UNSET(v)) {
            unknown_var_call("", var);
            return GM_UNDEF;
        }
        return v;
    }
    c = arr_cell(&in->arrays, &in->arrtab, &in->arrn, var, ii, jj, 0);
    if (!c) {
        /* раннер: «Unknown variable … or array index out of bounds» (GM7_RUNNER.md, 13.5) */
        unknown_var_call("array index", var);
        return GM_UNDEF;
    }
    return *c;
}

void gm_iset2(GMInstance *in, int var, GMValue i, GMValue j, GMValue v) {
    int ii = gm_round_int(i.r), jj = gm_round_int(j.r);
    if (var == GMV_alarm) {
        /* alarm[n] — ціле: сетер раннера (0x5284c4) робить Round — банківське округлення, а не floor: alarm[0]=60+random(60)
         * з дробом ≥ 0.5 спрацьовує на кадр пізніше, ніж при відкиданні дробу. Індекс поза 0..11 у раннері — alarm[0];
         * у грі індекси лише 0..2. */
        if (ii == 0 && jj >= 0 && jj < GM_ALARMS && !v.s) in->alarm[jj] = gm_round(v.r);
        return;
    }
    if (var < GM_INST_BUILTIN_COUNT || (ii == 0 && jj == 0)) {
        if (ii == 0 && jj == 0) gm_iset(in, var, v);
        return;
    }
    *arr_cell(&in->arrays, &in->arrtab, &in->arrn, var, ii, jj, 1) = v;
}

/* ====================================================================== */
/* Глобальні змінні                                                        */
/* ====================================================================== */
static GMValue s_globals[GM_GLOBAL_VAR_COUNT];
static GMArrCell *s_garrays;
static void *s_garrtab;
static unsigned s_garrn;
static int s_globals_init;

static void globals_init(void) {
    int k;
    for (k = 0; k < GM_GLOBAL_VAR_COUNT; k++) {
        s_globals[k].r = 0;
        s_globals[k].s = GM_UNSET_MARK;
    }
    s_globals_init = 1;
}

static void unknown_global(int var) {
    char buf[160];
    snprintf(buf, sizeof buf, "unknown global variable %s",
             (var >= 0 && var < GM_GLOBAL_VAR_COUNT) ? gm_global_var_names[var] : "?");
    gm_runtime_error(buf);
}

static GMValue builtin_global_get(int var, int idx) {
    GMViewDef *v = &gm_state.views[(idx >= 0 && idx < 8) ? idx : 0];
    switch (var) {
    case GMG_room: return gm_num((gm_real)gm_state.room);
    case GMG_room_width: return gm_num((gm_real)gm_state.width);
    case GMG_room_height: return gm_num((gm_real)gm_state.height);
    case GMG_room_speed: return gm_num((gm_real)gm_state.speed);
    case GMG_room_persistent: return gm_num((gm_real)gm_state.persistent);
    case GMG_room_first: return gm_num((gm_real)gm_room_order[0]);
    case GMG_room_last: return gm_num((gm_real)gm_room_order[gm_room_order_count - 1]);
    case GMG_view_enabled: return gm_num((gm_real)gm_state.views_enabled);
    case GMG_view_current: return gm_num((gm_real)gm_draw_view_current());
    case GMG_view_visible: return gm_num((gm_real)v->visible);
    case GMG_view_xview: return gm_num((gm_real)v->xview);
    case GMG_view_yview: return gm_num((gm_real)v->yview);
    case GMG_view_wview: return gm_num((gm_real)v->wview);
    case GMG_view_hview: return gm_num((gm_real)v->hview);
    case GMG_view_xport: return gm_num((gm_real)v->xport);
    case GMG_view_yport: return gm_num((gm_real)v->yport);
    case GMG_view_wport: return gm_num((gm_real)v->wport);
    case GMG_view_hport: return gm_num((gm_real)v->hport);
    case GMG_view_angle: return gm_num(gm_state.view_angle[(idx >= 0 && idx < 8) ? idx : 0]);
    case GMG_view_hborder: return gm_num((gm_real)v->hborder);
    case GMG_view_vborder: return gm_num((gm_real)v->vborder);
    case GMG_view_hspeed: return gm_num((gm_real)v->hspeed);
    case GMG_view_vspeed: return gm_num((gm_real)v->vspeed);
    case GMG_view_object: return gm_num((gm_real)v->follow);
    case GMG_background_color: return gm_num((gm_real)gm_state.background_color);
    case GMG_background_showcolor: return gm_num((gm_real)gm_state.background_showcolor);
    case GMG_instance_count: return gm_num((gm_real)gm_instance_count_total());
    case GMG_instance_id: {
        GMInstance *in = gm_instance_nth(idx);
        return gm_num((gm_real)(in ? in->id : GM_NOONE));
    }
    case GMG_working_directory:
    case GMG_program_directory:
    case GMG_temp_directory: {   /* віртуальна ФС (vfs.c): шляхи "\\name" */
        GMValue sv;
        sv.r = 0;
        sv.s = "";
        return sv;
    }
    case GMG_fps: return gm_num((gm_real)gm_state.speed);
    case GMG_current_time: {   /* frame·1000 / speed без переповнення 32-бітного long (EE, Windows) за ~9.9 год гри */
        long sp = gm_state.speed ? gm_state.speed : 60;
        return gm_num((gm_real)((gm_state.frame / sp) * 1000 + (gm_state.frame % sp) * 1000 / sp));
    }
    default: break;
    }
    if (var >= 0 && var < GM_GLOBAL_BUILTIN_COUNT) {
        /* решта вбудованих глобальних — збережене значення (score, lives, ...) */
        GMValue g = s_globals[var];
        return GM_IS_UNSET(g) ? GM_UNDEF : g;
    }
    return GM_UNDEF;
}

static int builtin_global_set(int var, int idx, GMValue val) {
    GMViewDef *v = &gm_state.views[(idx >= 0 && idx < 8) ? idx : 0];
    int n = gm_round_int(val.r);
    switch (var) {
    case GMG_room: gm_goto_room(n); return 1;
    case GMG_room_persistent: gm_state.persistent = gm_truthy(val); return 1;
    case GMG_room_speed: gm_state.speed = n; return 1;
    case GMG_view_enabled: gm_state.views_enabled = gm_truthy(val); return 1;
    case GMG_view_visible: v->visible = gm_truthy(val); return 1;
    /* позиції view у GM8 — цілі (OpenGMK view.rs: source_x: i32) [?R3: округлення чи відсікання] */
    case GMG_view_xview: v->xview = gm_round_int(val.r); return 1;
    case GMG_view_yview: v->yview = gm_round_int(val.r); return 1;
    case GMG_view_wview: v->wview = n; return 1;
    case GMG_view_hview: v->hview = n; return 1;
    case GMG_view_xport: v->xport = n; return 1;
    case GMG_view_yport: v->yport = n; return 1;
    case GMG_view_wport: v->wport = n; return 1;
    case GMG_view_hport: v->hport = n; return 1;
    case GMG_view_angle: gm_state.view_angle[(idx >= 0 && idx < 8) ? idx : 0] = val.r; return 1;
    case GMG_view_object: v->follow = n; return 1;
    case GMG_background_color: gm_state.background_color = n; return 1;
    case GMG_background_showcolor: gm_state.background_showcolor = gm_truthy(val); return 1;
    default: break;
    }
    return 0;
}

int gm_global_is_set(int var) {
    if (!s_globals_init) globals_init();
    if (var < GM_GLOBAL_BUILTIN_COUNT) return 1;
    return var < GM_GLOBAL_VAR_COUNT && !GM_IS_UNSET(s_globals[var]);
}

GMValue gm_gget(int var) {
    if (!s_globals_init) globals_init();
    if (var < GM_GLOBAL_BUILTIN_COUNT) return builtin_global_get(var, 0);
    if (GM_IS_UNSET(s_globals[var])) {
        unknown_global(var);
        return GM_UNDEF;
    }
    return s_globals[var];
}
static void __attribute__((noinline, noclone)) globals_init_call(void) { globals_init(); }
static void __attribute__((noinline, noclone)) unknown_global_call(int var) { unknown_global(var); }
gm_real gmn_gget(int var) {   /* gm_typed.h: лише змінні гри */
    if (!s_globals_init) globals_init_call();
    if (GM_IS_UNSET(s_globals[var])) {
        unknown_global_call(var);
        return 0;
    }
    return gmn_num(s_globals[var]);
}
void gm_gset(int var, GMValue v) {
    if (!s_globals_init) globals_init();
    if (var < GM_GLOBAL_BUILTIN_COUNT && builtin_global_set(var, 0, v)) return;
    s_globals[var] = v;
}
GMValue gm_gget2(int var, GMValue i, GMValue j) {
    int ii = gm_round_int(i.r), jj = gm_round_int(j.r);
    GMValue *c;
    if (var < GM_GLOBAL_BUILTIN_COUNT) return builtin_global_get(var, jj);
    if (ii == 0 && jj == 0) return gm_gget(var);   /* a ≡ a[0,0] */
    c = arr_cell(&s_garrays, &s_garrtab, &s_garrn, var, ii, jj, 0);
    if (!c) {
        unknown_global(var);
        return GM_UNDEF;
    }
    return *c;
}
void gm_gset2(int var, GMValue i, GMValue j, GMValue v) {
    int ii = gm_round_int(i.r), jj = gm_round_int(j.r);
    if (var < GM_GLOBAL_BUILTIN_COUNT && builtin_global_set(var, jj, v)) return;
    if (ii == 0 && jj == 0) { gm_gset(var, v); return; }
    *arr_cell(&s_garrays, &s_garrtab, &s_garrn, var, ii, jj, 1) = v;
}

/* ====================================================================== */
/* obj.var                                                                 */
/* ====================================================================== */
static int global_id_for_inst_var(int var) {
    int k;
    for (k = 0; k < GM_GLOBAL_VAR_COUNT; k++)
        if (strcmp(gm_global_var_names[k], gm_inst_var_names[var]) == 0) return k;
    return -1;
}

static GMInstance *field_target_one(GMCtx *ctx, int o) {
    GMIter it;
    if (o == GM_SELF) return ctx->self;
    if (o == GM_OTHER) return ctx->other;
    if (o >= 100000) return gm_instance_by_id(o);
    if (o == GM_ALL) gm_iter_draw(&it);
    else if (o >= 0) gm_iter_identity(&it, o);
    else return 0;
    return iter_next_call(&it);
}

GMValue gm_fget(GMCtx *ctx, GMValue obj, int var) { return gm_fget2(ctx, obj, var, GM_UNDEF, GM_UNDEF); }
void gm_fset(GMCtx *ctx, GMValue obj, int var, GMValue v) { gm_fset2(ctx, obj, var, GM_UNDEF, GM_UNDEF, v); }

GMValue gm_fget2(GMCtx *ctx, GMValue obj, int var, GMValue i, GMValue j) {
    int o = gm_round_int(obj.r);
    GMInstance *in;
    if (o == GM_GLOBAL) {
        int g = global_id_for_inst_var(var);
        if (g < 0) { unknown_var("global.", var); return GM_UNDEF; }
        return gm_gget2(g, i, j);
    }
    in = field_target_one(ctx, o);
    if (!in) {
        unknown_var_call("of non-existing object/instance:", var);
        return GM_UNDEF;
    }
    return gm_iget2(in, var, i, j);
}

void gm_fset2(GMCtx *ctx, GMValue obj, int var, GMValue i, GMValue j, GMValue v) {
    int o = gm_round_int(obj.r);
    GMIter it;
    GMInstance *in;
    if (o == GM_GLOBAL) {
        int g = global_id_for_inst_var(var);
        if (g >= 0) gm_gset2(g, i, j, v);
        return;
    }
    if (o == GM_SELF || o == GM_OTHER || o >= 100000) {
        in = field_target_one(ctx, o);
        if (in) gm_iset2(in, var, i, j, v);
        else unknown_var_call("assignment to non-existing instance:", var);
        return;
    }
    /* об'єкт або all — присвоюється ВСІМ інстансам (GM) */
    if (o == GM_ALL) gm_iter_draw(&it);
    else if (o >= 0) gm_iter_identity(&it, o);
    else return;
    while ((in = gm_iter_next(&it)) != 0) gm_iset2(in, var, i, j, v);
}

/* ====================================================================== */
/* Аргументи, виклики, with                                                */
/* ====================================================================== */
GMValue gm_arg(GMCtx *ctx, int n) { return (n >= 0 && n < ctx->argc) ? ctx->argv[n] : GM_UNDEF; }
void gm_arg_set(GMCtx *ctx, int n, GMValue v) { if (n >= 0 && n < ctx->argc) ((GMValue *)ctx->argv)[n] = v; }
GMValue gm_argi(GMCtx *ctx, GMValue n) { return gm_arg(ctx, gm_round_int(n.r)); }
void gm_argi_set(GMCtx *ctx, GMValue n, GMValue v) { gm_arg_set(ctx, gm_round_int(n.r), v); }

static unsigned s_prof_child;                               /* профіль (визначення — нижче) */
static void prof_add_script(GMScriptFn fn, unsigned cyc);
GMValue gm_call_script(GMScriptFn fn, GMCtx *ctx, int argc, const GMValue *argv) {
    GMValue copy[16];
    GMCtx c = *ctx;
    int k;
    for (k = 0; k < 16; k++) copy[k] = (k < argc) ? argv[k] : GM_UNDEF;
    c.argc = 16;   /* раннер (0x52cf9c): argument0..15 доступні завжди, непередані = 0; після виклику — колишні */
    c.argv = copy;
    {
        int saved[3];
        GMValue r;
        unsigned t0 = 0, ps = 0;
        gm_padmap_enter(fn, c.self, saved);   /* контекст розкладки геймпада (padmap.c) */
        if (gm_prof_clock) { ps = s_prof_child; s_prof_child = 0; t0 = gm_prof_clock(); }
        r = fn(&c);
        if (gm_prof_clock) {   /* профіль: ексклюзивні такти скрипта (вкладені скрипти й події — окремо) */
            unsigned el = gm_prof_clock() - t0;
            prof_add_script(fn, el - s_prof_child);
            s_prof_child = ps + el;
        }
        gm_padmap_leave(fn, saved);
        return r;
    }
}

/* Кеш результату gm_iter_identity для with <об'єкт> (R1.9.2, rmHouse4Right: scrLook на кожен промінь — кілька with
 * objFurniture / objDoorV / objWallSoft*; злиття списків нащадків за seq читає seq у структурі інстанса на кожному
 * кроці). Дійсний, поки s_with_epoch не змінився; знімок на початку with — як і раніше (копія в s_scratch). */
typedef struct { unsigned epoch; int n, cap; GMInstance **list; } WithCache;
static WithCache *s_wc;
static WithCache *with_cache(int object) {
    if (!s_wc && !(s_wc = (WithCache *)calloc((size_t)gm_object_count, sizeof(WithCache)))) {
        gm_alloc_fail("with cache", (unsigned long)gm_object_count * sizeof(WithCache));
        return 0;
    }
    return &s_wc[object];
}
void gm_with_begin(GMWith *w, GMCtx *ctx, GMValue target) {
    int t = gm_round_int(target.r);
    int overflow = 0;
    GMIter it;
    GMInstance *in;
    w->list = &s_scratch[s_scratch_top];
    w->count = 0;
    w->pos = 0;
    w->base = *ctx;
    if (t == GM_SELF) {
        if (ctx->self) {
            if (s_scratch_top < SCRATCH_PTRS) w->list[w->count++] = ctx->self;
            else overflow = 1;
        }
    } else if (t == GM_OTHER) {
        if (ctx->other) {
            if (s_scratch_top < SCRATCH_PTRS) w->list[w->count++] = ctx->other;
            else overflow = 1;
        }
    } else if (t >= 100000) {
        in = gm_instance_by_id(t);
        if (in) {
            if (s_scratch_top < SCRATCH_PTRS) w->list[w->count++] = in;
            else overflow = 1;
        }
    } else if (t == GM_ALL || t >= 0) {
        WithCache *c = (t >= 0 && t < gm_object_count && s_obj && !(gm_rt_opt_off & 256u)) ? with_cache(t) : 0;
        if (c && c->epoch == s_with_epoch && s_scratch_top + c->n <= SCRATCH_PTRS) {
            if (c->n) memcpy(w->list, c->list, sizeof(GMInstance *) * (size_t)c->n);
            w->count = c->n;
#ifdef GM_SOLID_CHECK
            {   /* самоперевірка: свіжий обхід — той самий список */
                int i = 0;
                gm_iter_identity(&it, t);
                while ((in = gm_iter_next(&it)) != 0) {
                    if (i >= c->n || c->list[i] != in) break;
                    i++;
                }
                if (in || i != c->n) {
                    fprintf(stderr, "[gm] SOLID_CHECK: with cache differs obj=%d frame=%ld\n", t, (long)gm_state.frame);
                    abort();
                }
            }
#endif
        } else {
            if (t == GM_ALL) gm_iter_draw(&it);
            else gm_iter_identity(&it, t);
            while ((in = iter_next_call(&it)) != 0) {
                if (s_scratch_top + w->count < SCRATCH_PTRS) w->list[w->count++] = in;
                else { overflow = 1; break; }
            }
            if (c && !overflow) {
                if (w->count > c->cap) {
                    GMInstance **nl = (GMInstance **)realloc(c->list, sizeof(GMInstance *) * (size_t)w->count);
                    if (nl) { c->list = nl; c->cap = w->count; }
                    else gm_alloc_fail("with cache list", (unsigned long)w->count * sizeof(GMInstance *));
                }
                if (w->count <= c->cap) {
                    if (w->count) memcpy(c->list, w->list, sizeof(GMInstance *) * (size_t)w->count);
                    c->n = w->count;
                    c->epoch = s_with_epoch;
                }
            }
        }
    }
    s_scratch_top += w->count;
    if (overflow) gm_runtime_error("with: scratch overflow");
}

int gm_with_next(GMWith *w, GMCtx *out) {
    while (w->pos < w->count) {
        GMInstance *in = w->list[w->pos++];
        if (!in->active) continue;
        *out = w->base;
        out->other = w->base.self;
        out->self = in;
        return 1;
    }
    if (w->list && w->list + w->count == &s_scratch[s_scratch_top])
        s_scratch_top = (int)(w->list - s_scratch);
    return 0;
}

/* with <ціль> solid = <стала> (транспілятор: codegen_c.py with_set_solid). Ті самі інстанси й та сама перевірка active,
 * що в gm_with_begin / gm_with_next, і той самий запис, що gm_iset(GMV_solid); без копії контексту на кожен інстанс.
 * Кешований список (with_cache) читається напряму: set_solid не змінює складу інстансів (s_with_epoch).
 * --opt-off 4096 — через gm_with_begin / gm_with_next / gm_iset, як колишній згенерований код. */
void gm_with_set_solid(GMCtx *ctx, GMValue target, GMValue v) {
    GMWith w;
    GMCtx c;
    int t, on, i;
    if (gm_rt_opt_off & 4096u) {
        gm_with_begin(&w, ctx, target);
        while (gm_with_next(&w, &c)) gm_iset(c.self, GMV_solid, v);
        return;
    }
    on = gm_truthy(v);
    t = gm_round_int(target.r);
    if (t >= 0 && t < gm_object_count && s_obj && !(gm_rt_opt_off & 256u)) {   /* 256 — кеш with вимкнено, як gm_with_begin */
        WithCache *wc = with_cache(t);
        if (wc && wc->epoch == s_with_epoch) {
            for (i = 0; i < wc->n; i++) {
                GMInstance *in = wc->list[i];
                if (in->active) set_solid(in, on);
            }
            return;
        }
    }
    gm_with_begin(&w, ctx, target);
    while (w.pos < w.count) {   /* gm_with_next без копії контексту */
        GMInstance *in = w.list[w.pos++];
        if (in->active) set_solid(in, on);
    }
    gm_with_next(&w, &c);   /* звільнити s_scratch (pos = count) */
}

GMValue gm_str_lit(int id) {
    GMValue v;
    v.r = 0;
    v.s = (gm_pad_layout == GM_LAYOUT_PS && gm_strings_ps[id]) ? gm_strings_ps[id] : gm_strings[id];   /* D-73 */
    return v;
}

/* ====================================================================== */
/* Події (events.rs)                                                       */
/* ====================================================================== */
typedef struct { int type, sub; GMScriptFn fn; } EvEntry;
static EvEntry **s_obj_ev;
static int *s_obj_ev_n;

typedef struct { int sub; int *objs; int n, cap; } Holder;
typedef struct { Holder *h; int n, cap; } HolderList;
static HolderList s_holders[GM_EV_TYPES];

static int *s_children_buf;

static GMScriptFn own_event(int obj, int type, int sub) {
    int k;
    if (obj < 0 || obj >= gm_object_count) return 0;
    for (k = 0; k < s_obj_ev_n[obj]; k++)
        if (s_obj_ev[obj][k].type == type && s_obj_ev[obj][k].sub == sub) return s_obj_ev[obj][k].fn;
    return 0;
}

/* Пошук події з наслідуванням; для колізій — також батьки цілі (events.rs run_instance_event) */
static inline GMScriptFn find_event_body(int object, int type, int sub, int *owner) {
    int o = object, guard = 0;
    for (;;) {
        while (o >= 0 && o < gm_object_count && guard++ < 256) {
            GMScriptFn fn = own_event(o, type, sub);
            if (fn) {
                if (owner) *owner = o;
                return fn;
            }
            o = gm_objects[o].parent;
        }
        if (type == GM_EV_COLLISION && sub >= 0 && sub < gm_object_count && gm_objects[sub].parent >= 0) {
            sub = gm_objects[sub].parent;
            o = object;
            continue;
        }
        return 0;
    }
}
/* Закріплення рішень (див. початок файлу): HEAD вбудовував пошук лише в gm_has_draw_event, побудову кешу Draw і
 * run_bound_events, решта — виклик. Обгортка noinline, noclone — та сама назва й тіло, IPA-RA викликачів зберігається. */
static GMScriptFn __attribute__((noinline, noclone, used)) find_event(int object, int type, int sub, int *owner) {
    return find_event_body(object, type, sub, owner);
}

static Holder *holder_get(int type, int sub, int create) {
    HolderList *l = &s_holders[type];
    int k;
    for (k = 0; k < l->n; k++)
        if (l->h[k].sub == sub) return &l->h[k];
    if (!create) return 0;
    if (l->n == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 16;
        l->h = (Holder *)gm_xrealloc(l->h, sizeof(Holder) * (size_t)l->cap, "event holders");
    }
    memset(&l->h[l->n], 0, sizeof(Holder));
    l->h[l->n].sub = sub;
    return &l->h[l->n++];
}
static int holder_has(Holder *h, int o) {
    int k;
    for (k = 0; k < h->n; k++)
        if (h->objs[k] == o) return 1;
    return 0;
}
static void holder_add(Holder *h, int o) {
    if (holder_has(h, o)) return;
    if (h->n == h->cap) {
        h->cap = h->cap ? h->cap * 2 : 8;
        h->objs = (int *)gm_xrealloc(h->objs, sizeof(int) * (size_t)h->cap, "event holder objects");
    }
    h->objs[h->n++] = o;
}
/* Нащадки об'єкта (включно з ним самим), у порядку індексів */
static int children_of(int obj, int *out) {
    int k, n = 0;
    for (k = 0; k < gm_object_count; k++)
        if (gm_objects[k].name && gm_object_is_a(k, obj)) out[n++] = k;
    return n;
}
static int cmp_int(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
static int cmp_holder(const void *a, const void *b) { return ((const Holder *)a)->sub - ((const Holder *)b)->sub; }

/* Кеш події Draw на об'єкт (R1.9.6, бій Overdose на консолі: find_event з gm_has_draw_event і
 * gm_run_instance_event для кожного видимого інстансу щокадру — лінійний пошук власних подій і ланцюжок батьків).
 * Те саме, що find_event(o, GM_EV_DRAW, 0); --opt-off 16777216 — пошук як раніше (A/B тим самим ELF). */
static GMScriptFn *s_draw_fn;
static int *s_draw_owner;
static void build_events(void) {
    int k, t, i, j, nch;
    int *ch2;
    s_obj_ev = (EvEntry **)gm_xcalloc((size_t)gm_object_count, sizeof(EvEntry *), "object events");
    s_obj_ev_n = (int *)gm_xcalloc((size_t)gm_object_count, sizeof(int), "object event counts");
    for (k = 0; k < gm_event_count; k++) {
        const GMEventEntry *e = &gm_event_table[k];
        int o = e->object;
        s_obj_ev[o] = (EvEntry *)gm_xrealloc(s_obj_ev[o], sizeof(EvEntry) * (size_t)(s_obj_ev_n[o] + 1), "object event list");
        s_obj_ev[o][s_obj_ev_n[o]].type = e->type;
        s_obj_ev[o][s_obj_ev_n[o]].sub = e->number;
        s_obj_ev[o][s_obj_ev_n[o]].fn = e->fn;
        s_obj_ev_n[o]++;
    }
    s_children_buf = (int *)gm_xrealloc(0, sizeof(int) * (size_t)gm_object_count, "children buffer");
    ch2 = (int *)gm_xrealloc(0, sizeof(int) * (size_t)gm_object_count, "children buffer 2");
    /* fill_event_holders: власники події + їхні нащадки */
    for (k = 0; k < gm_object_count; k++) {
        if (!gm_objects[k].name) continue;
        nch = children_of(k, s_children_buf);
        for (i = 0; i < s_obj_ev_n[k]; i++) {
            Holder *h = holder_get(s_obj_ev[k][i].type, s_obj_ev[k][i].sub, 1);
            for (j = 0; j < nch; j++) holder_add(h, s_children_buf[j]);
        }
    }
    /* колізії: дзеркалення на цілі та їхніх нащадків (game.rs fill_event_holders) */
    for (i = 0; i < s_holders[GM_EV_COLLISION].n; i++) {
        int key = s_holders[GM_EV_COLLISION].h[i].sub;
        int m;
        if (key < 0 || key >= gm_object_count || !gm_objects[key].name) continue;
        nch = children_of(key, ch2);
        for (m = 0; m < s_holders[GM_EV_COLLISION].h[i].n; m++) {
            int collider = s_holders[GM_EV_COLLISION].h[i].objs[m];
            Holder *hc = holder_get(GM_EV_COLLISION, collider, 1);
            for (j = 0; j < nch; j++) holder_add(hc, ch2[j]);
            for (j = 0; j < nch; j++) holder_add(holder_get(GM_EV_COLLISION, ch2[j], 1), collider);
        }
    }
    {
        HolderList *l = &s_holders[GM_EV_COLLISION];
        int w = 0;
        for (i = 0; i < l->n; i++) {
            Holder *h = &l->h[i];
            int n2 = 0;
            for (j = 0; j < h->n; j++)
                if (h->objs[j] >= h->sub) h->objs[n2++] = h->objs[j];
            h->n = n2;
            if (n2) l->h[w++] = *h;
            else free(h->objs);
        }
        l->n = w;
    }
    for (t = 0; t < GM_EV_TYPES; t++) {
        HolderList *l = &s_holders[t];
        if (l->n) qsort(l->h, (size_t)l->n, sizeof(Holder), cmp_holder);   /* qsort(NULL, 0) — невизначена поведінка */
        for (i = 0; i < l->n; i++) qsort(l->h[i].objs, (size_t)l->h[i].n, sizeof(int), cmp_int);
    }
    free(ch2);
    /* подія Draw (sub 0) кожного об'єкта з урахуванням батьків — таблиця подій стала після build_events */
    s_draw_fn = (GMScriptFn *)gm_xcalloc((size_t)gm_object_count, sizeof(GMScriptFn), "draw events");
    s_draw_owner = (int *)gm_xcalloc((size_t)gm_object_count, sizeof(int), "draw event owners");
    for (k = 0; k < gm_object_count; k++) {
        int ow = -1;
        s_draw_fn[k] = find_event_body(k, GM_EV_DRAW, 0, &ow);
        s_draw_owner[k] = ow;
    }
}

/* Поточна подія (для event_inherited і діагностики) — оголошена вище */

/* ---- профіль подій (gm_prof_clock != 0): хеш (власник, тип, підтип) → ексклюзивні такти ---- */
unsigned (*gm_prof_clock)(void);
void (*gm_ev_focus_hook)(int on);
int gm_ev_focus_owner = -1, gm_ev_focus_type = -1;
void (*gm_poll_hook)(void);
#define PROF_N 1024
typedef struct { int key; unsigned cyc, n; GMScriptFn fn; } ProfEnt;   /* fn — для скриптів (тип 15) */
static ProfEnt s_prof[PROF_N];
static unsigned s_prof_child;               /* такти вкладених подій поточного рівня */
enum { PH_BEGIN, PH_ALARM, PH_INPUT, PH_STEP, PH_MOVE, PH_COLL, PH_END, PH_DRAW, PH_ANIM, PH_ROOM, PH_N };
static const char *const s_ph_names[PH_N] = { "begin", "alarm", "input", "step", "move", "coll", "end", "draw", "anim", "room" };
static unsigned s_ph[PH_N], s_ph_ev[PH_N];  /* фаза: усього / з них у подіях */
static unsigned s_ev_total;                 /* такти подій верхнього рівня (для s_ph_ev) */

static void prof_add(int key, unsigned cyc) {
    unsigned h = ((unsigned)key * 2654435761u) >> 22, i;
    for (i = 0; i < PROF_N; i++, h = (h + 1) & (PROF_N - 1)) {
        if (s_prof[h].n == 0 || s_prof[h].key == key) {
            s_prof[h].key = key; s_prof[h].cyc += cyc; s_prof[h].n++;
            return;
        }
    }
}
static void prof_add_script(GMScriptFn fn, unsigned cyc) {
    unsigned h = ((unsigned)(uintptr_t)fn * 2654435761u) >> 22, i;
    for (i = 0; i < PROF_N; i++, h = (h + 1) & (PROF_N - 1)) {
        if (s_prof[h].n == 0 || s_prof[h].fn == fn) {
            s_prof[h].key = 15 << 12; s_prof[h].fn = fn; s_prof[h].cyc += cyc; s_prof[h].n++;
            return;
        }
    }
}
static const char *script_name(GMScriptFn fn) {
    int k;
    for (k = 0; k < gm_script_count; k++) if (gm_script_table[k] == fn) return gm_script_names[k];
    return "?";
}

static int prof_cmp(const void *a, const void *b) {
    unsigned x = ((const ProfEnt *)a)->cyc, y = ((const ProfEnt *)b)->cyc;
    return x < y ? 1 : x > y ? -1 : 0;
}

void gm_prof_report(long frame, unsigned frames, unsigned (*cyc_to_us)(unsigned), int top) {
    static ProfEnt sorted[PROF_N];
    int i, m = 0;
    if (!gm_prof_clock || !frames) return;
    if (top > 0) {   /* top = 0 — лише скинути накопичене */
        printf("[prof] f=%ld us/frame:", frame);
        for (i = 0; i < PH_N; i++) printf(" %s=%u/%u", s_ph_names[i], cyc_to_us(s_ph[i] / frames), cyc_to_us(s_ph_ev[i] / frames));
        printf(" (phase/events)\n");
    }
    for (i = 0; i < PROF_N; i++) if (s_prof[i].n) sorted[m++] = s_prof[i];
    qsort(sorted, (size_t)m, sizeof sorted[0], prof_cmp);
    for (i = 0; i < m && i < top; i++) {
        int owner = sorted[i].key >> 16, type = (sorted[i].key >> 12) & 15, sub = sorted[i].key & 0xfff;
        if (sorted[i].fn) printf("[prof]  %5u us %6u calls  script %s\n", cyc_to_us(sorted[i].cyc / frames), sorted[i].n, script_name(sorted[i].fn));
        else printf("[prof]  %5u us %6u calls  %s ev %d/%d\n", cyc_to_us(sorted[i].cyc / frames), sorted[i].n,
               (owner >= 0 && owner < gm_object_count && gm_objects[owner].name) ? gm_objects[owner].name : "-", type, sub);
    }
    memset(s_prof, 0, sizeof s_prof);
    memset(s_ph, 0, sizeof s_ph);
    memset(s_ph_ev, 0, sizeof s_ph_ev);
}

static void call_event(GMScriptFn fn, int owner, int type, int sub, GMInstance *inst, GMInstance *other) {
    GMCtx ctx;
    int po = s_cur_owner, pt = s_cur_type, ps = s_cur_sub;
    unsigned t0 = 0, saved = 0;
    ctx.self = inst;
    ctx.other = other;
    ctx.argc = 0;
    ctx.argv = 0;
    s_cur_owner = owner;
    s_cur_type = type;
    s_cur_sub = sub;
    if (gm_poll_hook) gm_poll_hook();
    if (gm_prof_clock) { saved = s_prof_child; s_prof_child = 0; t0 = gm_prof_clock(); }
    if (gm_ev_focus_hook && owner == gm_ev_focus_owner && type == gm_ev_focus_type) {
        gm_ev_focus_hook(1);
        fn(&ctx);
        gm_ev_focus_hook(0);
    } else fn(&ctx);
    if (gm_prof_clock) {
        unsigned el = gm_prof_clock() - t0;
        prof_add((owner << 16) | (type << 12) | (sub & 0xfff), el - s_prof_child);
        s_prof_child = saved + el;
        if (po < 0 && s_cur_owner == owner) s_ev_total += el;   /* верхній рівень (не з іншої події) */
    }
    s_cur_owner = po;
    s_cur_type = pt;
    s_cur_sub = ps;
}

void gm_run_instance_event(int type, int sub, GMInstance *inst, GMInstance *other) {
    int owner = -1;
    GMScriptFn fn;
    if (gm_state.pending_room != -1 || !inst) return;   /* як у GM8: не під час зміни кімнати */
    if (type == GM_EV_DRAW && sub == 0 && s_draw_fn && !(gm_rt_opt_off & 16777216u) &&
        inst->object >= 0 && inst->object < gm_object_count) {
        fn = s_draw_fn[inst->object];
        owner = s_draw_owner[inst->object];
    } else fn = find_event(inst->object, type, sub, &owner);
    if (fn) call_event(fn, owner, type, sub, inst, other);
}

/* Закріплення рішень (див. початок файлу): HEAD вбудовував тіло gm_run_instance_event в animate і run_mouse_events, але
 * find_event і call_event там кликав позавбудовно; без межі бюджету GCC вбудовував і їх. Копія тіла з викликами через
 * оголошення без тіла (та сама асемблерна назва). Саму gm_run_instance_event не чіпаємо: переписування її в тіло +
 * обгортку змінювало gm_run_object_event. */
#ifdef _EE
void call_event_call(GMScriptFn fn, int owner, int type, int sub, GMInstance *inst, GMInstance *other)
    __asm__("call_event");
#else
#define call_event_call call_event
#endif
static inline __attribute__((always_inline)) void run_instance_event_pin(int type, int sub, GMInstance *inst,
                                                                         GMInstance *other, int body) {
    int owner = -1;
    GMScriptFn fn;
    if (gm_state.pending_room != -1 || !inst) return;
    if (type == GM_EV_DRAW && sub == 0 && s_draw_fn && !(gm_rt_opt_off & 16777216u) &&
        inst->object >= 0 && inst->object < gm_object_count) {
        fn = s_draw_fn[inst->object];
        owner = s_draw_owner[inst->object];
    } else fn = body ? find_event_body(inst->object, type, sub, &owner) : find_event(inst->object, type, sub, &owner);
    if (fn) call_event_call(fn, owner, type, sub, inst, other);
}

/* Закріплення рішень (див. початок файлу): з межею бюджету GCC вбудовував це тіло лише в run_mouse_events, а без межі
 * робив клон .constprop і вбудовував інакше — тому тіло always_inline, gm_run_object_event — без клонів, а
 * run_mouse_events кличе тіло напряму. */
static inline __attribute__((always_inline)) void run_object_event_body(int type, int sub, int pin_next) {
    Holder *h = holder_get(type, sub, 0);
    int k;
    if (!h) return;
    for (k = 0; k < h->n; k++) {
        GMIter it;
        GMInstance *in;
        gm_iter_object(&it, h->objs[k]);
        while ((in = pin_next ? iter_next_call(&it) : gm_iter_next(&it)) != 0) {
            if (pin_next) run_instance_event_pin(type, sub, in, in, 0);
            else gm_run_instance_event(type, sub, in, in);
        }
    }
}
void __attribute__((noclone)) gm_run_object_event(int type, int sub) { run_object_event_body(type, sub, 0); }

void gm_event_perform(GMCtx *ctx, int type, int sub) {
    int owner = -1;
    GMScriptFn fn = find_event(ctx->self->object, type, sub, &owner);
    if (fn) call_event(fn, owner, type, sub, ctx->self, ctx->other);
}

void gm_event_inherited(GMCtx *ctx) {
    int owner = -1;
    GMScriptFn fn;
    if (s_cur_owner < 0) return;
    fn = find_event(gm_objects[s_cur_owner].parent, s_cur_type, s_cur_sub, &owner);
    if (fn) call_event(fn, owner, s_cur_type, s_cur_sub, ctx->self, ctx->other);
}

/* ====================================================================== */
/* Рух (instance.rs, movement.rs)                                          */
/* ====================================================================== */
static void update_hvspeed(GMInstance *i) {
    gm_real r = gm_deg2rad(i->direction);
    gm_real h = R_COS(r) * i->speed, v = -R_SIN(r) * i->speed;
    gm_real rh = gm_round(h), rv = gm_round(v);
    i->hspeed = (R_FABS(rh - h) < (gm_real)RF(0.0001)) ? rh : h;   /* «fudge-factor» GM8 */
    i->vspeed = (R_FABS(rv - v) < (gm_real)RF(0.0001)) ? rv : v;
}
/* Раннер 0x4ac618: hspeed = 0 — кут рівно 270 / 90 / 0; «fudge» — і для кута (потім за модулем 360), і для speed (OpenGMK —
 * лише для кута) */
static HM_TAIL void update_speed_direction7(GMInstance *i) {
    gm_real h = i->hspeed, v = i->vspeed;
    gm_real d = h == 0 ? (gm_real)(v > 0 ? 270 : v < 0 ? 90 : 0) : gmn_fudge(rem360(R_ATAN2(-v, h) * (gm_real)180 / PI_R));
    i->direction = d >= 360 ? d - 360 : d;
    i->speed = gmn_fudge(R_SQRT(h * h + v * v));
}
static void update_speed_direction(GMInstance *i) {
    gm_real d;
    if (GM_RUN7) { update_speed_direction7(i); return; }
    d = rem360(R_ATAN2(-i->vspeed, i->hspeed) * (gm_real)180 / PI_R);
    i->direction = (R_FABS(d - gm_round(d)) < (gm_real)RF(0.0001)) ? gm_round(d) : d;
    i->speed = R_SQRT(i->hspeed * i->hspeed + i->vspeed * i->vspeed);
}
/* сетери раннера (0x4acab4, 0x4aca48): те саме значення — нічого */
void gm_set_speed(GMInstance *i, gm_real s) { if (i->speed == s && GM_RUN7) return; i->speed = s; update_hvspeed(i); }
void gm_set_direction(GMInstance *i, gm_real d) { if (i->direction == d && GM_RUN7) return; i->direction = rem360(d); update_hvspeed(i); }
void gm_set_hspeed(GMInstance *i, gm_real h) { if (i->hspeed != h) { i->hspeed = h; update_speed_direction(i); } }
void gm_set_vspeed(GMInstance *i, gm_real v) { if (i->vspeed != v) { i->vspeed = v; update_speed_direction(i); } }
void gm_set_hvspeed(GMInstance *i, gm_real h, gm_real v) {
    if (i->hspeed != h || i->vspeed != v || GM_RUN7) { i->hspeed = h; i->vspeed = v; update_speed_direction(i); }   /* 0x4ad780: завжди */
}

static void process_speed(GMInstance *in) {
    if (in->friction != 0) {
        gm_real s = in->speed;
        if (s >= 0) {
            if (in->friction > s) gm_set_speed(in, 0);
            else if (s != 0) gm_set_speed(in, s - in->friction);
        } else {
            if (in->friction > -s) gm_set_speed(in, 0);
            else if (s != 0) gm_set_speed(in, s + in->friction);
        }
    }
    if (in->gravity != 0) {
        gm_real g = gm_deg2rad(in->gravity_direction);
        gm_set_hvspeed(in, in->hspeed + R_COS(g) * in->gravity, in->vspeed - R_SIN(g) * in->gravity);
    }
}
static void apply_speeds(GMInstance *in) {
    if (in->hspeed != 0 || in->vspeed != 0) {
        in->x += in->hspeed;
        in->y += in->vspeed;
        gm_bbox_dirty(in);
    }
}

/* ====================================================================== */
/* Колізії (game.rs check_collision, instance.rs update_bbox, sprite.rs)   */
/* ====================================================================== */
static const GMSpriteDef *mask_sprite(GMInstance *in) {
    return spr(in->mask_index >= 0 ? in->mask_index : in->sprite_index);
}

static void rot(gm_real *x, gm_real *y, gm_real cx, gm_real cy, gm_real s, gm_real c) {
    gm_real dx = *x - cx, dy = *y - cy;
    *x = dx * c - dy * s + cx;
    *y = dx * s + dy * c + cy;
}

/* Останній обчислений bbox (R1.9.2, rmHouse4Right: крок променя scrLook — п'ять place_meeting у scrSeeThroughCollision
 * і place_free в одній точці; кожен переносить інстанс у точку й назад, і bbox у тій самій точці рахувався шість разів).
 * Результат gm_update_bbox — функція лише від маски (статичне визначення спрайта; динамічні сюди не доходять — spr() = 0),
 * x, y, image_xscale, image_yscale, image_angle: за тих самих входів — той самий результат. --opt-off 1024 — без нього. */
extern unsigned gm_rt_opt_off;
static struct { const GMSpriteDef *sp; gm_real x, y, xs, ys, ang; int l, r, t, b; } s_bbm;
static inline void bbox_trig(GMInstance *in) {
    gm_real a;
    if (!in->bb_trig_ok || in->bb_angle != in->image_angle) {   /* кеш: та сама функція на тому самому аргументі */
        a = -gm_deg2rad(in->image_angle);
        in->bb_sin = R_SIN(a);
        in->bb_cos = R_COS(a);
        in->bb_angle = in->image_angle;
        in->bb_trig_ok = 1;
    }
}
/* Записи вводу до версії 19: bbox за формулою OpenGMK (GM8) — чотири повернуті кути */
static HM_TAIL void bbox_opengmk(GMInstance *in, const GMSpriteDef *sp) {
    gm_real tlx, tly, brx, bry, trx, try_, blx, bly, s, c, t;
    tlx = (in->x - (gm_real)sp->xorig * in->image_xscale) + (gm_real)sp->bbox_left * in->image_xscale;
    tly = (in->y - (gm_real)sp->yorig * in->image_yscale) + (gm_real)sp->bbox_top * in->image_yscale;
    brx = tlx + (gm_real)(sp->bbox_right + 1 - sp->bbox_left) * in->image_xscale - 1;
    bry = tly + (gm_real)(sp->bbox_bottom + 1 - sp->bbox_top) * in->image_yscale - 1;
    if (in->image_xscale <= 0) { t = tlx; tlx = brx; brx = t; }
    if (in->image_yscale <= 0) { t = tly; tly = bry; bry = t; }
    trx = brx; try_ = tly; blx = tlx; bly = bry;
    bbox_trig(in);
    s = in->bb_sin;
    c = in->bb_cos;
    rot(&tlx, &tly, in->x, in->y, s, c);
    rot(&trx, &try_, in->x, in->y, s, c);
    rot(&blx, &bly, in->x, in->y, s, c);
    rot(&brx, &bry, in->x, in->y, s, c);
#define MIN4(a, b, c_, d) ((a) < (b) ? ((a) < (c_) ? ((a) < (d) ? (a) : (d)) : ((c_) < (d) ? (c_) : (d))) : ((b) < (c_) ? ((b) < (d) ? (b) : (d)) : ((c_) < (d) ? (c_) : (d))))
#define MAX4(a, b, c_, d) ((a) > (b) ? ((a) > (c_) ? ((a) > (d) ? (a) : (d)) : ((c_) > (d) ? (c_) : (d))) : ((b) > (c_) ? ((b) > (d) ? (b) : (d)) : ((c_) > (d) ? (c_) : (d))))
    in->bbox_left = round_int_call(MIN4(tlx, trx, blx, brx));
    in->bbox_right = round_int_call(MAX4(tlx, trx, blx, brx));
    in->bbox_top = gm_round_int(MIN4(tly, try_, bly, bry));
    in->bbox_bottom = gm_round_int(MAX4(tly, try_, bly, bry));
}
/* Поділ «короткий вхід — решта» — явний: колись його робив GCC (.part.0), і обидва місця закріплено (cold_runtime.txt) */
static void __attribute__((noinline, noclone)) bbox_compute(GMInstance *in) GM_PIN("gm_update_bbox.part.0");
/* __builtin_expect(…, 1): так gm_collision_solid і gm_any_collision не довшають (перевірено трьома варіантами, 2026-12-28) */
void gm_update_bbox(GMInstance *in) { if (__builtin_expect(in->bbox_stale, 1)) bbox_compute(in); }
static void bbox_compute(GMInstance *in) {
    const GMSpriteDef *sp;
    gm_real l, r, t, b, s, c;
    sp = mask_sprite(in);
    if (!sp) {
        in->bbox_left = in->bbox_right = in->bbox_top = in->bbox_bottom = -100000;
        in->bbox_stale = 0;
        return;
    }
    if (sp == s_bbm.sp && in->x == s_bbm.x && in->y == s_bbm.y && in->image_xscale == s_bbm.xs &&
        in->image_yscale == s_bbm.ys && in->image_angle == s_bbm.ang && !(gm_rt_opt_off & 1024u)) {
        in->bbox_left = s_bbm.l; in->bbox_right = s_bbm.r; in->bbox_top = s_bbm.t; in->bbox_bottom = s_bbm.b;
        in->bbox_stale = 0;
#ifdef GM_SOLID_CHECK
        {   /* самоперевірка: повне обчислення — той самий результат. Пам'ять — до перерахунку: повне обчислення
             * перезаписує і in->bbox_*, і s_bbm (аудит 2026-12-16, P2.1 — колишнє порівняння завжди було рівним) */
        int ml = s_bbm.l, mr = s_bbm.r, mt = s_bbm.t, mb = s_bbm.b;
        in->bbox_stale = 1;
        s_bbm.sp = 0;
        gm_update_bbox(in);
        if (in->bbox_left != ml || in->bbox_right != mr || in->bbox_top != mt || in->bbox_bottom != mb) {
            fprintf(stderr, "[gm] SOLID_CHECK: bbox memo differs obj=%d frame=%ld\n", in->object, (long)gm_state.frame);
            abort();
        }
        }
#endif
        return;
    }
    if (!GM_RUN7) bbox_opengmk(in, sp);
    else {
        /* раннер 0x4ac250: (ліво − xorig) · xscale + x, (право − xorig + 1) · xscale + x − 1. Порядок дій важить: на рівних
         * половинах інший порядок дає сусідній піксель (tools/gmlc/refcmp.py: objWave, добивання на межі) */
        l = (gm_real)(sp->bbox_left - sp->xorig) * in->image_xscale;
        r = (gm_real)(sp->bbox_right - sp->xorig + 1) * in->image_xscale;
        t = (gm_real)(sp->bbox_top - sp->yorig) * in->image_yscale;
        b = (gm_real)(sp->bbox_bottom - sp->yorig + 1) * in->image_yscale;
        if (in->image_angle == 0) {
            int p = round_int_call(l + in->x), q = round_int_call(r + in->x - 1);
            in->bbox_left = p < q ? p : q;
            in->bbox_right = p < q ? q : p;
            p = round_int_call(t + in->y);
            q = round_int_call(b + in->y - 1);
            in->bbox_top = p < q ? p : q;
            in->bbox_bottom = p < q ? q : p;
        } else {
            gm_real cl, cr, ct, cb, sl, sr, st, sb;
            bbox_trig(in);
            r -= 1; b -= 1;
            c = in->bb_cos;
            s = -in->bb_sin;   /* bb_sin = sin(−кут) */
            cl = c * l; cr = c * r; ct = c * t; cb = c * b;
            sl = s * l; sr = s * r; st = s * t; sb = s * b;
            in->bbox_left = round_int_call((cr < cl ? cr : cl) + in->x + (sb < st ? sb : st));
            in->bbox_right = round_int_call((cr > cl ? cr : cl) + in->x + (sb > st ? sb : st));
            in->bbox_top = round_int_call((cb < ct ? cb : ct) + in->y - (sr > sl ? sr : sl));
            in->bbox_bottom = round_int_call((cb > ct ? cb : ct) + in->y - (sr < sl ? sr : sl));
        }
    }
    in->bbox_stale = 0;
    s_bbm.sp = sp; s_bbm.x = in->x; s_bbm.y = in->y; s_bbm.xs = in->image_xscale; s_bbm.ys = in->image_yscale;
    s_bbm.ang = in->image_angle;
    s_bbm.l = in->bbox_left; s_bbm.r = in->bbox_right; s_bbm.t = in->bbox_top; s_bbm.b = in->bbox_bottom;
}

/* Маски, стиснуті по спрайту (masks_z.bin): розпаковка при першому зверненні, кеш до кінця кімнати
 * (load_room → mask_cache_clear). На PS2 замість 2.5 МБ сирих масок у RAM — лише маски спрайтів кімнати. */
static unsigned char **s_mblk;
static void mask_cache_clear(void) {
    int k;
    if (!s_mblk) return;
    for (k = 0; k < gm_sprite_count; k++) { free(s_mblk[k]); s_mblk[k] = 0; }
}
static const unsigned char *mask_block(int spr) {
    static int warned;
    const unsigned char *e;
    unsigned zoff, zsize, raw;
    uLongf rs;
    if (spr < 0 || spr >= gm_sprite_count) return 0;
    if (!s_mblk && !(s_mblk = (unsigned char **)calloc((size_t)gm_sprite_count, sizeof(*s_mblk)))) {
        gm_alloc_fail("mask table", (unsigned long)gm_sprite_count * sizeof(*s_mblk));
        return 0;
    }
    if (s_mblk[spr]) return s_mblk[spr];
    e = gm_masks_z + 8 + 12 * spr;
    zoff = (unsigned)e[0] | (unsigned)e[1] << 8 | (unsigned)e[2] << 16 | (unsigned)e[3] << 24;
    zsize = (unsigned)e[4] | (unsigned)e[5] << 8 | (unsigned)e[6] << 16 | (unsigned)e[7] << 24;
    raw = (unsigned)e[8] | (unsigned)e[9] << 8 | (unsigned)e[10] << 16 | (unsigned)e[11] << 24;
    if (!raw || !(s_mblk[spr] = (unsigned char *)malloc(raw))) {
        if (raw) gm_alloc_fail("sprite mask", (unsigned long)raw);
        if (raw && !warned++) fprintf(stderr, "[gm] mask of sprite %d: out of memory (%u B) — bbox used\n", spr, raw);
        return 0;
    }
    rs = raw;
    if (uncompress(s_mblk[spr], &rs, gm_masks_z + zoff, zsize) != Z_OK || rs != raw) {
        free(s_mblk[spr]); s_mblk[spr] = 0;
        return 0;
    }
    return s_mblk[spr];
}

/* Піксельна перевірка маски (sprite.rs check_collision_point_precise) */
/* (int)R_FLOOR(v) без програмної floorf EE (R1.9.1, бій на нижньому поверсі метро, семплювання Step objDeadBody на
 * консолі: collision_precise 38 %, floorf 29 % — по два виклики на піксель перетину масок). Для |v| < 2^30 — те саме
 * ціле: (int) відкидає дріб, для від'ємного нецілого — мінус 1; решта (NaN, нескінченності, великі) — колишнім шляхом.
 * Тест — tools/gmlc/tests/test_round_exact.py. */
static inline int ifloor_exact(gm_real v) {
    if (v > (gm_real)-1073741824 && v < (gm_real)1073741824) {
        int i = (int)v;
        return i - (v < (gm_real)i);
    }
    return (int)R_FLOOR(v);
}
static int mask_point(const GMSpriteDef *sp, int frame, int px, int py, int ix, int iy,
                      gm_real xs, gm_real ys, gm_real s, gm_real c) {
    gm_real x = (gm_real)(px - ix), y = (gm_real)(py - iy), xn, yn;
    int mx, my, w, h, k;
    if (xs == 0 || ys == 0) return 0;
    xn = x * c - y * s;
    yn = x * s + y * c;
    mx = ifloor_exact((gm_real)sp->xorig + xn / xs);
    my = ifloor_exact((gm_real)sp->yorig + yn / ys);
    if (mx < sp->bbox_left || my < sp->bbox_top || mx > sp->bbox_right || my > sp->bbox_bottom) return 0;
    if (!sp->precise || sp->mask_offset < 0 || (!gm_masks && !gm_masks_z)) return 1;   /* неточна маска — прямокутник bbox */
    w = sp->bbox_right - sp->bbox_left + 1;
    h = sp->bbox_bottom - sp->bbox_top + 1;
    k = (my - sp->bbox_top) * w + (mx - sp->bbox_left);
    if (!gm_masks) {
        const unsigned char *b = mask_block((int)(sp - gm_sprites));
        return b ? (b[frame * ((w * h + 7) / 8) + (k >> 3)] >> (k & 7)) & 1 : 1;
    }
    return (gm_masks[sp->mask_offset + frame * ((w * h + 7) / 8) + (k >> 3)] >> (k & 7)) & 1;
}

static int frame_of(GMInstance *in, const GMSpriteDef *sp) {
    int f = ifloor_exact(in->image_index), n = sp->frames > 0 ? sp->frames : 1;
    f %= n;
    if (f < 0) f += n;
    /* окрема маска на кадр: раннер 0x4a61a4 будує [кадр][x][y], 0x4a6368 бере кадр за модулем кількості */
    return f;
}

typedef struct {
    int ix, iy, bl, br, bt, bb, w;
    gm_real xorig, yorig, xs, ys, cx, sx, sy, cy;
    int unit_scale, unrot_rect;
    int ident;                  /* sin = 0, cos = 1, масштаб 1: координата в масці = піксель − ix + xorig (ціле, точно) */
    int ox, oy;                 /* xorig − ix, yorig − iy (ident) */
    const unsigned char *bits;
} PrecMask;

static void prep_prec(PrecMask *m, GMInstance *in, const GMSpriteDef *sp, int frame, gm_real s, gm_real c) {
    int h = sp->bbox_bottom - sp->bbox_top + 1;
    gm_real xs = in->image_xscale, ys = in->image_yscale;
    m->ix = gm_round_int(in->x);
    m->iy = gm_round_int(in->y);
    m->bl = sp->bbox_left; m->br = sp->bbox_right;
    m->bt = sp->bbox_top;  m->bb = sp->bbox_bottom;
    m->w = m->br - m->bl + 1;
    m->xorig = (gm_real)sp->xorig;
    m->yorig = (gm_real)sp->yorig;
    m->xs = xs; m->ys = ys;
    m->unit_scale = (xs == 1 || xs == -1) && (ys == 1 || ys == -1);
    if (m->unit_scale) {
        m->cx = xs < 0 ? -c : c; m->sx = xs < 0 ? -s : s;
        m->sy = ys < 0 ? -s : s; m->cy = ys < 0 ? -c : c;
    } else {
        m->cx = c; m->sx = s; m->sy = s; m->cy = c;
    }
    m->bits = 0;
    if (sp->precise && sp->mask_offset >= 0 && (gm_masks || gm_masks_z)) {
        int stride = (m->w * h + 7) / 8;
        if (gm_masks) m->bits = gm_masks + sp->mask_offset + frame * stride;
        else {
            const unsigned char *mb = mask_block((int)(sp - gm_sprites));
            if (mb) m->bits = mb + frame * stride;
        }
    }
    m->unrot_rect = (!m->bits && s == 0 && c == 1 && xs == 1 && ys == 1);
    /* prec_hit при s == 0, c == 1, xs = ys = 1: dx = x·1 − y·(±0) = x, dy = x·(±0) + y = y — цілі в межах 2^24, тож
     * xorig + dx і ifloor_exact точні: mx = px − ix + xorig, my = py − iy + yorig. */
    m->ident = (s == 0 && c == 1 && xs == 1 && ys == 1);
    m->ox = sp->xorig - m->ix;
    m->oy = sp->yorig - m->iy;
}

/* prec_hit для ident-масок: обидві (або одна, коли p2 == 0) — цілими; той самий порядок пікселів, той самий результат.
 * Рядок / стовпець поза bbox маски — промах для кожного пікселя, тож межі обрізаються наперед. */
static int prec_ident_loop(const PrecMask *p1, const PrecMask *p2, int left, int right, int top, int bottom) {
    int px, py;
    if (left < p1->bl - p1->ox) left = p1->bl - p1->ox;
    if (right > p1->br - p1->ox) right = p1->br - p1->ox;
    if (top < p1->bt - p1->oy) top = p1->bt - p1->oy;
    if (bottom > p1->bb - p1->oy) bottom = p1->bb - p1->oy;
    if (p2) {
        if (left < p2->bl - p2->ox) left = p2->bl - p2->ox;
        if (right > p2->br - p2->ox) right = p2->br - p2->ox;
        if (top < p2->bt - p2->oy) top = p2->bt - p2->oy;
        if (bottom > p2->bb - p2->oy) bottom = p2->bb - p2->oy;
    }
    if (left > right || top > bottom) return 0;
    for (py = top; py <= bottom; py++) {
        int r1 = (py + p1->oy - p1->bt) * p1->w - p1->bl + p1->ox;   /* k1 = r1 + px */
        int r2 = p2 ? (py + p2->oy - p2->bt) * p2->w - p2->bl + p2->ox : 0;
        for (px = left; px <= right; px++) {
            int k1 = r1 + px;
            if (p1->bits && !((p1->bits[k1 >> 3] >> (k1 & 7)) & 1)) continue;
            if (p2 && p2->bits) {
                int k2 = r2 + px;
                if (!((p2->bits[k2 >> 3] >> (k2 & 7)) & 1)) continue;
            }
            return 1;
        }
    }
    return 0;
}

static int __attribute__((noinline)) prec_hit(const PrecMask *m, int px, gm_real y_sx, gm_real y_cy) {   /* закріплення рішень: позавбудовна, як з межею бюджету */
    gm_real x = (gm_real)(px - m->ix);
    gm_real dx = x * m->cx - y_sx;
    gm_real dy = x * m->sy + y_cy;
    int mx, my, k;
    if (!m->unit_scale) { dx /= m->xs; dy /= m->ys; }
    mx = ifloor_exact(m->xorig + dx);
    my = ifloor_exact(m->yorig + dy);
    if (mx < m->bl || my < m->bt || mx > m->br || my > m->bb) return 0;
    if (!m->bits) return 1;
    k = (my - m->bt) * m->w + (mx - m->bl);
    return (m->bits[k >> 3] >> (k & 7)) & 1;
}

/* Точна частина перевірки (bbox уже перетинаються) — окремо, щоб швидка відмова за bbox не платила
 * за пролог із 16 збереженими регістрами (на EE — помітно: place_free переглядає десятки інстансів). */
/* Змішаний випадок: одна маска ident (ціла, з бітами), друга — повернута або масштабована (float). Той самий порядок
 * пікселів і той самий предикат «обидві влучили» (prec_hit без побічних дій, тож порядок перевірки в пікселі не
 * важливий): спершу біт цілої маски, float — лише де він 1; рядки / стовпці поза bbox цілої маски — наперед.
 * rmHouse4Right: objPoolChair (повернутий шезлонг) проти objPool — ≈ 1400 пікселів на виклик, 0 влучань. */
static int prec_mixed_loop(const PrecMask *q, const PrecMask *o, int left, int right, int top, int bottom) {
    int px, py;
    if (left < q->bl - q->ox) left = q->bl - q->ox;
    if (right > q->br - q->ox) right = q->br - q->ox;
    if (top < q->bt - q->oy) top = q->bt - q->oy;
    if (bottom > q->bb - q->oy) bottom = q->bb - q->oy;
    for (py = top; py <= bottom; py++) {
        int rq = (py + q->oy - q->bt) * q->w - q->bl + q->ox;
        gm_real y = (gm_real)(py - o->iy), y_sx = y * o->sx, y_cy = y * o->cy;
        for (px = left; px <= right; px++) {
            int k = rq + px;
            if (q->bits && !((q->bits[k >> 3] >> (k & 7)) & 1)) continue;
            if (prec_hit(o, px, y_sx, y_cy)) return 1;
        }
    }
    return 0;
}
/* повернуті або масштабовані маски — float; p2 == 0 — друга маска вже врахована межами */
static HM_TAIL int prec_float_loop(const PrecMask *p1, const PrecMask *p2, int left, int right, int top, int bottom) {
    int px, py;
    if (!p2) {
        for (py = top; py <= bottom; py++) {
            gm_real y = (gm_real)(py - p1->iy), y_sx = y * p1->sx, y_cy = y * p1->cy;
            for (px = left; px <= right; px++)
                if (prec_hit(p1, px, y_sx, y_cy)) return 1;
        }
        return 0;
    }
    for (py = top; py <= bottom; py++) {
        gm_real y1 = (gm_real)(py - p1->iy), y1_sx = y1 * p1->sx, y1_cy = y1 * p1->cy;
        gm_real y2 = (gm_real)(py - p2->iy), y2_sx = y2 * p2->sx, y2_cy = y2 * p2->cy;
        for (px = left; px <= right; px++)
            if (prec_hit(p1, px, y1_sx, y1_cy) && prec_hit(p2, px, y2_sx, y2_cy)) return 1;
    }
    return 0;
}
static HM_TAIL void angle_sincos(const GMInstance *in, gm_real *s, gm_real *c) {
    gm_real rad = gm_deg2rad(in->image_angle);
    *s = R_SIN(rad);
    *c = R_COS(rad);
}
/* Хоч одна маска неточна, bbox уже перетинаються — раннер GM 7.0:
 *   - жодної точної (0x4ae83f) — влучання, повороту не видно; так само двоє без спрайта (обидва bbox — −100000);
 *   - неточний спрайт проти точного (0x4a64ca, 0x4a65f3, 0x4a67c4) — весь його кадр width × height, а не bbox: різниця лише для
 *     спрайтів, чий bbox менший за кадр (меблі), тож решта (маски гравця й ворогів 16 × 16) — звичайним шляхом.
 * −1 — рахувати як завжди (і в записах вводу до версії 19). */
static HM_TAIL int imprecise7(GMInstance *a, GMInstance *b, const GMSpriteDef *sa, const GMSpriteDef *sb) {
    const GMSpriteDef *sp;
    PrecMask ma, mb, *m;
    gm_real s, c;
    if (!GM_RUN7) return -1;
    if (!(sa && sa->precise) && !(sb && sb->precise)) return 1;
    if (!sa || !sb) return 0;
    sp = sa->precise ? sb : sa;
    if (sp->bbox_right - sp->bbox_left + 1 == sp->width && sp->bbox_bottom - sp->bbox_top + 1 == sp->height) return -1;
    if (a->image_xscale == 0 || a->image_yscale == 0 || b->image_xscale == 0 || b->image_yscale == 0) return 0;
    angle_sincos(a, &s, &c); prep_prec(&ma, a, sa, frame_of(a, sa), s, c);
    angle_sincos(b, &s, &c); prep_prec(&mb, b, sb, frame_of(b, sb), s, c);
    m = sp == sa ? &ma : &mb;
    m->bl = m->bt = 0; m->br = sp->width - 1; m->bb = sp->height - 1;
    return prec_float_loop(&ma, &mb, a->bbox_left > b->bbox_left ? a->bbox_left : b->bbox_left,
                           a->bbox_right < b->bbox_right ? a->bbox_right : b->bbox_right,
                           a->bbox_top > b->bbox_top ? a->bbox_top : b->bbox_top,
                           a->bbox_bottom < b->bbox_bottom ? a->bbox_bottom : b->bbox_bottom);
}
static int s_prec_float;      /* GM_SOLID_CHECK: еталонний розрахунок колишнім циклом (float) */
int __attribute__((noinline)) collision_precise(GMInstance *a, GMInstance *b) {
    const GMSpriteDef *sa = mask_sprite(a), *sb = mask_sprite(b);
    int top, bottom, left, right, px, py, fa, fb;
    gm_real s1, c1, s2, c2;
    PrecMask ma, mb;
    const PrecMask *p1, *p2;
    /* раннер 0x4ae7c4: знищений інстанс не торкається нікого, навіть якщо його подія ще триває (place_meeting після
     * instance_destroy — початок добивання, objPlayerMouse Step) */
    if ((!a->active || !b->active) && GM_RUN7) return 0;
    if (!(sa && sb && sa->precise && sb->precise) && (px = imprecise7(a, b, sa, sb)) >= 0) return px;
    if (!sa || !sb) return 0;
    if (a->image_xscale == 0 || a->image_yscale == 0 || b->image_xscale == 0 || b->image_yscale == 0) return 0;
    fa = frame_of(a, sa);
    fb = frame_of(b, sb);
    if (a->bb_trig_ok && a->bb_angle == a->image_angle) { s1 = -a->bb_sin; c1 = a->bb_cos; }
    else { gm_real rad = gm_deg2rad(a->image_angle); s1 = R_SIN(rad); c1 = R_COS(rad); }
    if (b->bb_trig_ok && b->bb_angle == b->image_angle) { s2 = -b->bb_sin; c2 = b->bb_cos; }
    else { gm_real rad = gm_deg2rad(b->image_angle); s2 = R_SIN(rad); c2 = R_COS(rad); }
    top = a->bbox_top > b->bbox_top ? a->bbox_top : b->bbox_top;
    bottom = a->bbox_bottom < b->bbox_bottom ? a->bbox_bottom : b->bbox_bottom;
    left = a->bbox_left > b->bbox_left ? a->bbox_left : b->bbox_left;
    right = a->bbox_right < b->bbox_right ? a->bbox_right : b->bbox_right;
    prep_prec(&ma, a, sa, fa, s1, c1);
    prep_prec(&mb, b, sb, fb, s2, c2);
    /* Неповернутий прямокутник 1:1 точно еквівалентний обрізанню [left..right] x [top..bottom] */
    if (ma.unrot_rect) {
        int l2 = ma.ix - sa->xorig + ma.bl, r2 = ma.ix - sa->xorig + ma.br;
        int t2 = ma.iy - sa->yorig + ma.bt, b2 = ma.iy - sa->yorig + ma.bb;
        if (l2 > left) left = l2;
        if (r2 < right) right = r2;
        if (t2 > top) top = t2;
        if (b2 < bottom) bottom = b2;
    }
    if (mb.unrot_rect) {
        int l2 = mb.ix - sb->xorig + mb.bl, r2 = mb.ix - sb->xorig + mb.br;
        int t2 = mb.iy - sb->yorig + mb.bt, b2 = mb.iy - sb->yorig + mb.bb;
        if (l2 > left) left = l2;
        if (r2 < right) right = r2;
        if (t2 > top) top = t2;
        if (b2 < bottom) bottom = b2;
    }
    if (left > right || top > bottom) return 0;
    if (ma.unrot_rect && mb.unrot_rect) return 1;
    p1 = &ma; p2 = &mb;
    if (ma.unrot_rect) { p1 = &mb; p2 = 0; }
    else if (mb.unrot_rect) { p1 = &ma; p2 = 0; }
    else if (!ma.bits && mb.bits) { p1 = &mb; p2 = &ma; }
    if (p1->ident && (!p2 || p2->ident) && !(gm_rt_opt_off & 128u) && !s_prec_float) {
#ifdef GM_SOLID_CHECK
        int r = prec_ident_loop(p1, p2, left, right, top, bottom), ref;
        s_prec_float = 1;
        ref = collision_precise(a, b);
        s_prec_float = 0;
        if (r != ref) {
            fprintf(stderr, "[gm] SOLID_CHECK: ident mask loop differs obj %d/%d frame=%ld\n", a->object, b->object,
                    (long)gm_state.frame);
            abort();
        }
        return r;
#else
        return prec_ident_loop(p1, p2, left, right, top, bottom);
#endif
    }
    if (p2 && p1->ident != p2->ident && !(gm_rt_opt_off & 128u) && !s_prec_float) {
        const PrecMask *q = p1->ident ? p1 : p2, *o = p1->ident ? p2 : p1;
#ifdef GM_SOLID_CHECK
        int r = prec_mixed_loop(q, o, left, right, top, bottom), ref;
        s_prec_float = 1;
        ref = collision_precise(a, b);
        s_prec_float = 0;
        if (r != ref) {
            fprintf(stderr, "[gm] SOLID_CHECK: mixed mask loop differs obj %d/%d frame=%ld\n", a->object, b->object,
                    (long)gm_state.frame);
            abort();
        }
        return r;
#else
        return prec_mixed_loop(q, o, left, right, top, bottom);
#endif
    }
    return prec_float_loop(p1, p2, left, right, top, bottom);
}
int gm_check_collision(GMInstance *a, GMInstance *b) {
    if (a == b) return 0;
    gm_update_bbox(a);
    gm_update_bbox(b);
    if (a->bbox_right < b->bbox_left || b->bbox_right < a->bbox_left ||
        a->bbox_bottom < b->bbox_top || b->bbox_bottom < a->bbox_top) return 0;
    return collision_precise(a, b);
}
/* gm_check_collision(a, t) для a з уже оновленим bbox: відмова за bbox без виклику (цикли place_meeting /
 * place_free — у туторіалі scrCollisionLineExt: ~75 кроків × 3 place_meeting × ~43 цілі на виклик) */
static inline int collide_fast(GMInstance *a, GMInstance *t) {
    if (t == a) return 0;
    if (t->bbox_stale) gm_update_bbox(t);
    if (a->bbox_right < t->bbox_left || t->bbox_right < a->bbox_left ||
        a->bbox_bottom < t->bbox_top || t->bbox_bottom < a->bbox_top) return 0;
    return collision_precise(a, t);
}

int gm_check_collision_point(GMInstance *a, gm_real x, gm_real y, int precise) {
    const GMSpriteDef *sa = mask_sprite(a);
    int px = gm_round_int(x), py = gm_round_int(y);
    gm_update_bbox(a);
    if (!sa) return 0;
    if (px < a->bbox_left || px > a->bbox_right || py < a->bbox_top || py > a->bbox_bottom) return 0;
    if (!precise) return 1;
    return mask_point(sa, frame_of(a, sa), px, py, round_int_call(a->x), round_int_call(a->y), a->image_xscale,
                      a->image_yscale, R_SIN(gm_deg2rad(a->image_angle)), R_COS(gm_deg2rad(a->image_angle)));
}

/* Інстанс проти прямокутника (OpenGMK game.rs check_collision_rectangle; раннер GM 7.0 0x4adfa0 — та сама
 * структура, docs/GM7_RUNNER.md, розділ 3): відмова за bbox; без точності або для неточної маски — перетин;
 * інакше попіксельно в перетині bbox і прямокутника. */
int gm_check_collision_rect(GMInstance *a, int x1, int y1, int x2, int y2, int precise) {
    const GMSpriteDef *sa = mask_sprite(a);
    int l = x1 < x2 ? x1 : x2, r = x1 < x2 ? x2 : x1, t = y1 < y2 ? y1 : y2, b = y1 < y2 ? y2 : y1;
    int px, py, ix, iy, f;
    gm_real s, c;
    gm_update_bbox(a);
    if (a->bbox_right < l || r < a->bbox_left || a->bbox_bottom < t || b < a->bbox_top) return 0;
    if (!precise) return 1;
    if (!sa) return 0;
    if (!sa->precise) return 1;   /* раннер: маска інстанса не піксельна — перетин уже є */
    if (l < a->bbox_left) l = a->bbox_left;
    if (r > a->bbox_right) r = a->bbox_right;
    if (t < a->bbox_top) t = a->bbox_top;
    if (b > a->bbox_bottom) b = a->bbox_bottom;
    f = frame_of(a, sa);
    ix = round_int_call(a->x);
    iy = round_int_call(a->y);
    s = R_SIN(gm_deg2rad(a->image_angle));
    c = R_COS(gm_deg2rad(a->image_angle));
    for (py = t; py <= b; py++)
        for (px = l; px <= r; px++)
            if (mask_point(sa, f, px, py, ix, iy, a->image_xscale, a->image_yscale, s, c)) return 1;
    return 0;
}

/* Піксель маски для точки з дробовими координатами (collision_line: друга координата — точка на відрізку).
 * Та сама формула, що mask_point (раннер 0x4a6f80: Floor((dx·cos − dy·sin)/xscale + xorig), Floor((dx·sin + dy·cos)/
 * yscale + yorig)); маска — у межах bbox спрайта, як і в mask_point. */
static int mask_point_f(const GMSpriteDef *sp, int frame, gm_real px, gm_real py, int ix, int iy,
                        gm_real xs, gm_real ys, gm_real s, gm_real c) {
    gm_real x = px - (gm_real)ix, y = py - (gm_real)iy;
    int mx, my, w, h, k;
    if (xs == 0 || ys == 0) return 0;
    mx = ifloor_exact((x * c - y * s) / xs + (gm_real)sp->xorig);
    my = ifloor_exact((x * s + y * c) / ys + (gm_real)sp->yorig);
    if (mx < sp->bbox_left || my < sp->bbox_top || mx > sp->bbox_right || my > sp->bbox_bottom) return 0;
    if (!sp->precise || sp->mask_offset < 0 || (!gm_masks && !gm_masks_z)) return 1;
    w = sp->bbox_right - sp->bbox_left + 1;
    h = sp->bbox_bottom - sp->bbox_top + 1;
    k = (my - sp->bbox_top) * w + (mx - sp->bbox_left);
    if (!gm_masks) {
        const unsigned char *b = mask_block((int)(sp - gm_sprites));
        return b ? (b[frame * ((w * h + 7) / 8) + (k >> 3)] >> (k & 7)) & 1 : 1;
    }
    return (gm_masks[sp->mask_offset + frame * ((w * h + 7) / 8) + (k >> 3)] >> (k & 7)) & 1;
}

/* Інстанс проти відрізка — раннер GM 7.0 (docs/GM7_RUNNER.md, розділ 8): 0x4ae540 (bbox, обрізання) і 0x4a6f80
 * (попіксельно). Відрізняється від OpenGMK check_collision_line діапазоном точок і випадком x1 = x2 / y1 = y2. */
int gm_check_collision_line(GMInstance *a, gm_real x1, gm_real y1, gm_real x2, gm_real y2, int precise) {
    const GMSpriteDef *sp;
    gm_real L, T, R1, B1, t, s, c, slope;
    int X1, Y1, X2, Y2, ix, iy, f, p, from, to;
    gm_update_bbox(a);
    L = (gm_real)a->bbox_left; T = (gm_real)a->bbox_top;
    R1 = (gm_real)(a->bbox_right + 1); B1 = (gm_real)(a->bbox_bottom + 1);
    if (R1 <= (x1 < x2 ? x1 : x2) || L > (x1 > x2 ? x1 : x2) ||
        B1 <= (y1 < y2 ? y1 : y2) || T > (y1 > y2 ? y1 : y2)) return 0;
    if (x2 < x1) { t = x1; x1 = x2; x2 = t; t = y1; y1 = y2; y2 = t; }
    if (L > x1) { y1 = (L - x1) * (y2 - y1) / (x2 - x1) + y1; x1 = L; }
    if (R1 < x2) { y2 = (R1 - x2) * (y2 - y1) / (x2 - x1) + y2; x2 = R1; }
    if (T > y1 && T > y2) return 0;
    if (y1 >= B1 && y2 >= B1) return 0;
    if (!precise) return 1;
    sp = mask_sprite(a);
    if (!sp || sp->frames <= 0) return 0;
    if (!sp->precise) return 1;
    X1 = round_int_call(x1); Y1 = round_int_call(y1); X2 = round_int_call(x2); Y2 = round_int_call(y2);
    if (X1 == X2 || Y1 == Y2)   /* вертикальний / горизонтальний відрізок — як прямокутник (0x4a6a18) */
        return gm_check_collision_rect(a, X1 < X2 ? X1 : X2, Y1 < Y2 ? Y1 : Y2, X1 < X2 ? X2 : X1, Y1 < Y2 ? Y2 : Y1, 1);
    f = frame_of(a, sp);
    ix = round_int_call(a->x);
    iy = round_int_call(a->y);
    s = R_SIN(gm_deg2rad(a->image_angle));
    c = R_COS(gm_deg2rad(a->image_angle));
    if (abs(X2 - X1) >= abs(Y2 - Y1)) {   /* обхід по x у межах bbox; y — точка на відрізку */
        if (X2 < X1) { p = X1; X1 = X2; X2 = p; p = Y1; Y1 = Y2; Y2 = p; }
        slope = (gm_real)(Y2 - Y1) / (gm_real)(X2 - X1);
        from = X1 > a->bbox_left ? X1 : a->bbox_left;
        to = X2 < a->bbox_right ? X2 : a->bbox_right;
        for (p = from; p <= to; p++)
            if (mask_point_f(sp, f, (gm_real)p, (gm_real)(p - X1) * slope + (gm_real)Y1, ix, iy, a->image_xscale,
                             a->image_yscale, s, c)) return 1;
    } else {                               /* обхід по y */
        if (Y2 < Y1) { p = X1; X1 = X2; X2 = p; p = Y1; Y1 = Y2; Y2 = p; }
        slope = (gm_real)(X2 - X1) / (gm_real)(Y2 - Y1);
        from = Y1 > a->bbox_top ? Y1 : a->bbox_top;
        to = Y2 < a->bbox_bottom ? Y2 : a->bbox_bottom;
        for (p = from; p <= to; p++)
            if (mask_point_f(sp, f, (gm_real)(p - Y1) * slope + (gm_real)X1, (gm_real)p, ix, iy, a->image_xscale,
                             a->image_yscale, s, c)) return 1;
    }
    return 0;
}

/* Будь-який твердий інстанс, що перетинається з inst (не обов'язково перший у порядку малювання — див. s_solid). */
/* Колишній цикл (t->active && !t->inactive && collide_fast) з тими самими перевірками в тому самому порядку k:
 * копія bbox (gm_sbox) замість читання інстанса; інстанс читається лише для недійсної копії (оновлення bbox — як
 * у collide_fast і лише для живого, як раніше) і для кандидата з перетином bbox. */
static GMInstance *collision_solid_ref(GMInstance *inst) {
    int k, n = s_nsolid;
    for (k = 0; k < n; k++) {
        GMInstance *t = s_solid[k];
        if (t->solid && t->active && !t->inactive && collide_fast(inst, t)) return t;
    }
    return 0;
}
unsigned gm_rt_opt_off;
static int grid_cx(int v) { return v < 0 ? 0 : (v >> GRID_SHIFT) >= s_grid_w ? s_grid_w - 1 : v >> GRID_SHIFT; }
static int grid_cy(int v) { return v < 0 ? 0 : (v >> GRID_SHIFT) >= s_grid_h ? s_grid_h - 1 : v >> GRID_SHIFT; }
/* Побудова сітки. Копія bbox оновлюється лише для живих (active, !inactive) — як і в циклі перегляду; решта — у вільний
 * список. Оновлення bbox інстанса не спостережне (лінивий кеш тієї самої функції). 0 — немає пам'яті (лінійний перегляд). */
static int grid_build(void) {
    int k, n = s_nsolid, cells, total = 0, cx0, cx1, cy0, cy1, x, y;
    s_grid_rw = gm_state.width;
    s_grid_rh = gm_state.height;
    s_grid_w = (s_grid_rw > 0 ? (s_grid_rw >> GRID_SHIFT) : 0) + 1;
    s_grid_h = (s_grid_rh > 0 ? (s_grid_rh >> GRID_SHIFT) : 0) + 1;
    cells = s_grid_w * s_grid_h;
    if (cells + 1 > s_gcells_cap) {
        int *nb = (int *)realloc(s_gstart, sizeof(int) * (size_t)(cells + 1));
        if (!nb) { gm_alloc_fail("solid grid cells", (unsigned long)(cells + 1) * sizeof(int)); return 0; }
        s_gstart = nb;
        s_gcells_cap = cells + 1;
    }
    memset(s_gstart, 0, sizeof(int) * (size_t)(cells + 1));
    s_nloose = 0;
    for (k = 0; k < n; k++) {   /* 1) копії й кількість на комірку (s_gstart[c + 1]) */
        GMSolidBox *e = &gm_sbox[k];
        GMInstance *t = s_solid[k];
        e->gr = 0;
        if (!t->active || t->inactive) { s_loose[s_nloose++] = k; continue; }
        if (!e->ok) {
            gm_update_bbox(t);
            e->l = t->bbox_left; e->r = t->bbox_right; e->t = t->bbox_top; e->b = t->bbox_bottom;
            e->ok = 1;
        }
        cx0 = grid_cx(e->l); cx1 = grid_cx(e->r); cy0 = grid_cy(e->t); cy1 = grid_cy(e->b);
        if (cx1 < cx0 || cy1 < cy0 || (cx1 - cx0 + 1) * (cy1 - cy0 + 1) > GRID_SPAN_MAX) { s_loose[s_nloose++] = k; continue; }
        e->gr = 1;
        for (y = cy0; y <= cy1; y++)
            for (x = cx0; x <= cx1; x++) s_gstart[y * s_grid_w + x + 1]++;
        total += (cx1 - cx0 + 1) * (cy1 - cy0 + 1);
    }
    if (total > s_gitem_cap) {
        int *nb = (int *)realloc(s_gitem, sizeof(int) * (size_t)total);
        if (!nb) { gm_alloc_fail("solid grid items", (unsigned long)total * sizeof(int)); for (k = 0; k < n; k++) gm_sbox[k].gr = 0; return 0; }
        s_gitem = nb;
        s_gitem_cap = total;
    }
    for (k = 0; k < cells; k++) s_gstart[k + 1] += s_gstart[k];
    for (k = 0; k < n; k++) {   /* 2) заповнення; s_gstart[c] тимчасово — позиція запису в комірці c */
        const GMSolidBox *e = &gm_sbox[k];
        if (!e->gr) continue;
        cx0 = grid_cx(e->l); cx1 = grid_cx(e->r); cy0 = grid_cy(e->t); cy1 = grid_cy(e->b);
        for (y = cy0; y <= cy1; y++)
            for (x = cx0; x <= cx1; x++) s_gitem[s_gstart[y * s_grid_w + x]++] = k;
    }
    for (k = cells; k > 0; k--) s_gstart[k] = s_gstart[k - 1];   /* повернути початки комірок */
    s_gstart[0] = 0;
    s_nloose_max = s_nloose + GRID_LOOSE_MAX;
    if (s_nloose_max > s_solid_cap) s_nloose_max = s_solid_cap;   /* місткість s_loose */
    s_grid_ok = 1;
    return 1;
}
/* Перевірка запису k проти inst (bbox al..ab) — тіло колишнього лінійного циклу. */
static inline GMInstance *solid_try(GMInstance *inst, int k, int al, int ar, int at, int ab) {
    GMSolidBox *e = &gm_sbox[k];
    GMInstance *t;
    if (!e->on) return 0;
    if (!e->ok) {
        t = s_solid[k];
        if (!t->active || t->inactive || t == inst) return 0;
        gm_update_bbox(t);
        e->l = t->bbox_left; e->r = t->bbox_right; e->t = t->bbox_top; e->b = t->bbox_bottom;
        e->ok = 1;
    }
    if (ar < e->l || e->r < al || ab < e->t || e->b < at) return 0;
    t = s_solid[k];
    if (t == inst || !t->active || t->inactive) return 0;
    return collision_precise(inst, t) ? t : 0;
}
GMInstance *gm_collision_solid(GMInstance *inst) {
    int k, n = s_nsolid, al, ar, at, ab;
    GMInstance *hit = 0;
    gm_update_bbox(inst);
    if (gm_rt_opt_off & 64u) return collision_solid_ref(inst);
#ifdef GM_SOLID_CHECK
    for (k = 0; k < n; k++) {   /* інваріант копії: дійсна — bbox не застарів і збігається з копією */
        const GMInstance *t = s_solid[k];
        const GMSolidBox *e = &gm_sbox[k];
        if (e->on != t->solid) {
            fprintf(stderr, "[gm] SOLID_CHECK: solid flag copy k=%d obj=%d frame=%ld\n", k, t->object, (long)gm_state.frame);
            abort();
        }
        if (e->ok && (t->bbox_stale || e->l != t->bbox_left || e->r != t->bbox_right || e->t != t->bbox_top ||
                      e->b != t->bbox_bottom)) {
            fprintf(stderr, "[gm] SOLID_CHECK: stale box k=%d obj=%d frame=%ld\n", k, t->object, (long)gm_state.frame);
            abort();
        }
    }
    if (s_grid_ok) {   /* інваріант сітки: gr ⇒ ok; кожен запис з gr = 0 — у вільному списку рівно раз */
        int nl = 0, i;
        for (k = 0; k < n; k++) {
            if (gm_sbox[k].gr && !gm_sbox[k].ok) { fprintf(stderr, "[gm] SOLID_CHECK: grid entry not ok k=%d\n", k); abort(); }
            if (!gm_sbox[k].gr) {
                int c = 0;
                for (i = 0; i < s_nloose; i++) c += s_loose[i] == k;
                if (c != 1) { fprintf(stderr, "[gm] SOLID_CHECK: loose list k=%d count=%d\n", k, c); abort(); }
                nl++;
            }
        }
        if (nl != s_nloose) { fprintf(stderr, "[gm] SOLID_CHECK: loose list size %d != %d\n", s_nloose, nl); abort(); }
    }
#endif
    al = inst->bbox_left; ar = inst->bbox_right; at = inst->bbox_top; ab = inst->bbox_bottom;
    if (!(gm_rt_opt_off & 2048u) && n > 0 &&
        ((s_grid_ok && s_grid_rw == gm_state.width && s_grid_rh == gm_state.height) || grid_build())) {
        int cx0 = grid_cx(al), cx1 = grid_cx(ar), cy0 = grid_cy(at), cy1 = grid_cy(ab), x, y, single;
        for (k = 0; k < s_nloose && !hit; k++) hit = solid_try(inst, s_loose[k], al, ar, at, ab);
        single = cx0 == cx1 && cy0 == cy1;   /* одна комірка — повторів немає */
        if (!single && ++s_qstamp == 0) { memset(s_gstamp, 0, sizeof(unsigned) * (size_t)n); s_qstamp = 1; }
        for (y = cy0; y <= cy1 && !hit; y++)
            for (x = cx0; x <= cx1 && !hit; x++) {
                int c = y * s_grid_w + x, i, end = s_gstart[c + 1];
                for (i = s_gstart[c]; i < end; i++) {
                    int kk = s_gitem[i];
                    if (!gm_sbox[kk].gr) continue;   /* копія застаріла: запис у вільному списку */
                    if (!single) {
                        if (s_gstamp[kk] == s_qstamp) continue;
                        s_gstamp[kk] = s_qstamp;
                    }
                    if ((hit = solid_try(inst, kk, al, ar, at, ab)) != 0) break;
                }
            }
    } else {
        for (k = 0; k < n; k++)
            if ((hit = solid_try(inst, k, al, ar, at, ab)) != 0) break;
    }
#ifdef GM_SOLID_CHECK
    if ((hit != 0) != (collision_solid_ref(inst) != 0)) {
        fprintf(stderr, "[gm] SOLID_CHECK: result differs frame=%ld\n", (long)gm_state.frame);
        abort();
    }
#endif
    return hit;
}
GMInstance *gm_collision_any(GMInstance *inst) {
    GMIter it;
    GMInstance *t;
    gm_iter_draw(&it);
    while ((t = gm_iter_next(&it)) != 0)
        if (t != inst && gm_check_collision(inst, t)) return t;
    return 0;
}

GMInstance *gm_find_instance_with(GMCtx *ctx, int object, int (*pred)(GMInstance *, void *), void *ud) {
    GMIter it;
    GMInstance *t;
    (void)ctx;
    if (object == GM_ALL) gm_iter_draw(&it);
    else if (object < 0) return 0;
    else if (object < 100000) gm_iter_identity(&it, object);
    else {
        t = gm_instance_by_id(object);
        return (t && pred(t, ud)) ? t : 0;
    }
    while ((t = gm_iter_next(&it)) != 0)
        if (pred(t, ud)) return t;
    return 0;
}

static int pred_collide_rt(GMInstance *t, void *ud) { return gm_check_collision((GMInstance *)ud, t); }

/* Налагодження (R1.8.6, бюджет RAM): інстанси кімнати (з деактивованими) і комірки їхніх масивів. */
void gm_mem_stat(int *ninst, long *ncells, long *nset) {
    int k, v;
    *ninst = 0;
    *ncells = 0;
    *nset = 0;
    for (k = 0; k < s_count; k++) {
        GMInstance *in = s_list[k];
        if (!in->active) continue;
        (*ninst)++;
        *ncells += (long)in->arrn;
        for (v = 0; v < USER_VARS; v++) *nset += !GM_IS_UNSET(in->vars[v]);
    }
}

/* Хеш повного стану гри (налагодження: перевірка, що оптимізація рантайму не змінила поведінку).
 * Інстанси в порядку вставки: id, об'єкт, прапорці, координати, рух, спрайт, аларми, усі змінні й комірки
 * масивів; глобальні змінні; зерно RNG. Рядки — за вмістом. Кеш bbox не входить (лінивий: залежить від порядку перевірок). */
static unsigned hash_bytes(unsigned h, const void *p, size_t n) {
    const unsigned char *b = (const unsigned char *)p;
    while (n--) h = (h ^ *b++) * 16777619u;
    return h;
}
static unsigned hash_value(unsigned h, GMValue v) {
    if (GM_IS_UNSET(v)) return hash_bytes(h, "U", 1);
    if (v.s) return hash_bytes(hash_bytes(h, "S", 1), v.s, strlen(v.s));
    return hash_bytes(h, &v.r, sizeof v.r);
}
static unsigned stored_rooms_hash(unsigned h);   /* розділ «Стан кімнат і збереження» */
unsigned gm_state_hash(void) {
    unsigned h = 2166136261u;
    int k, v;
    for (k = 0; k < s_count; k++) {
        GMInstance *in = s_list[k];
        GMArrCell *c;
        /* поля поіменно (не діапазоном зсувів): хеш не залежить від розкладу структури */
        /* seq (абсолютний лічильник вставок) не входить: порядок задає обхід s_list, а відновлена з persistent-кімнати
         * чи знімка game_load кімната отримує нові seq у тому самому відносному порядку */
        int iv[] = { in->id, in->object, in->active, in->inactive, in->solid, in->sprite_index,
                     in->mask_index, in->image_blend, in->visible, in->persistent };
        gm_real rv[] = { in->x, in->y, in->xprevious, in->yprevious, in->xstart, in->ystart, in->hspeed, in->vspeed,
                         in->direction, in->speed, in->friction, in->gravity, in->gravity_direction, in->image_index,
                         in->image_speed, in->image_xscale, in->image_yscale, in->image_angle, in->image_alpha, in->depth,
                         in->path_index, in->path_position, in->path_positionprevious, in->path_speed, in->path_scale,
                         in->path_orientation, in->path_endaction, in->path_xstart, in->path_ystart, in->timeline_index, in->timeline_position,
                         in->timeline_speed };
        h = hash_bytes(h, iv, sizeof iv);
        h = hash_bytes(h, rv, sizeof rv);
        h = hash_bytes(h, in->alarm, sizeof in->alarm);
        /* додані для globalvar (з кінця номерів) — лише присвоєні: хеші записів, зроблених до них, ті самі */
        for (v = 0; v < GM_INST_VAR_COUNT - GM_INST_BUILTIN_COUNT; v++)
            if (v < GM_INST_DYN_FIRST - GM_INST_BUILTIN_COUNT || !GM_IS_UNSET(in->vars[v])) h = hash_value(h, in->vars[v]);
        for (c = in->arrays; c; c = c->next) {
            h = hash_bytes(h, &c->var, sizeof c->var * 3);
            h = hash_value(h, c->v);
        }
    }
    for (k = 0; k < GM_GLOBAL_VAR_COUNT; k++) h = hash_value(h, s_globals[k]);
    h = hash_bytes(h, &gm_state.rand_seed, sizeof gm_state.rand_seed);
    h = stored_rooms_hash(h);
    return hash_bytes(h, &gm_state.room, sizeof gm_state.room);
}

/* Копія bbox для кожного списку за об'єктом (place_meeting; R1.9.2, rmHouse4Right / rmPoliceHQFloor3: scrSeeThroughCollision
 * на кожному кроці променя — 5 place_meeting проти скла й меблів; цикл читав перший рядок кожного інстанса — промах
 * кешу EE на кожен). Запис i відповідає s_obj[o][i]; ok = 0 — не дійсний. Скидається вся копія списку, коли змінився
 * склад інстансів (s_with_epoch: списки, seq, active / inactive) або в списку є інстанс із застарілим bbox
 * (gm_odirty[o], gm_bbox_dirty). Нерухомі меблі й скло копію не скидають. */
/* gen — покоління копії: +1 на кожне скидання (сітка копії, objgrid.c, дійсна лише для свого покоління). */
typedef struct { unsigned epoch; int cap; GMSolidBox *box; unsigned gen; } ObjBoxes;
static ObjBoxes *s_ob;
unsigned char *gm_odirty;
static GMSolidBox *obj_boxes(int o, int n) {
    ObjBoxes *m;
    int i;
    if (!s_ob) {
        s_ob = (ObjBoxes *)calloc((size_t)gm_object_count, sizeof(ObjBoxes));
        gm_odirty = (unsigned char *)calloc((size_t)gm_object_count, 1);
        if (!s_ob || !gm_odirty) {
            gm_alloc_fail("object boxes", (unsigned long)gm_object_count * (sizeof(ObjBoxes) + 1));
            free(s_ob); free(gm_odirty); s_ob = 0; gm_odirty = 0; return 0;
        }
    }
    m = &s_ob[o];
    if (m->cap < n) {
        int cap = n < 8 ? 8 : n * 2;
        GMSolidBox *nb = (GMSolidBox *)realloc(m->box, sizeof(GMSolidBox) * (size_t)cap);
        if (!nb) { gm_alloc_fail("object box list", (unsigned long)cap * sizeof(GMSolidBox)); return 0; }
        m->box = nb;
        m->cap = cap;
        m->epoch = s_with_epoch - 1u;   /* скинути нижче */
    }
    if (m->epoch != s_with_epoch || gm_odirty[o]) {
        for (i = 0; i < m->cap; i++) m->box[i].ok = 0;
        m->epoch = s_with_epoch;
        gm_odirty[o] = 0;
        m->gen++;
    }
    return m->box;
}
/* place_meeting: чи перетинається self з будь-яким інстансом object (з нащадками) — gm_check_collision(self, t)
 * для тих самих інстансів, що й gm_any_instance_with, без виклику через вказівник на кожну ціль. */
int gm_any_collision(GMInstance *self, int object) {
    GMIter it;
    IdCache *c;
    GMInstance *t;
    int k;
    if (object < 0 || object >= 100000 || !s_obj) return gm_any_instance_with(object, pred_collide_rt, self);
    gm_update_bbox(self);
    /* Дійсний кеш списків (gm_iter_identity, kind 3) — прямо з кешу, без копії в GMIter (R1.9.6 п.5: scrCollisionLineExt —
     * сотні викликів на кадр). Кількість кожного списку — s_obj_n на момент виклику, як dcnt у gm_iter_identity: перегляд
     * нічого не змінює в списках. Інакше (кеш не дійсний, запасний повний перегляд) — gm_iter_identity, як раніше. */
    c = (object < gm_object_count && s_idc) ? s_idc[object] : 0;
    if (!c || c->epoch != s_nonempty_epoch || c->full) {
        gm_iter_identity(&it, object);
        if (it.kind != 3) {
            while ((t = iter_next_call(&it)) != 0)
                if (collide_fast(self, t)) return 1;
            return 0;
        }
        c = s_idc[object];
    }
    for (k = 0; k < c->nd; k++) {
        int o = c->dobj[k], n = s_obj_n[o], i;
        GMSolidBox *bx = (gm_rt_opt_off & 512u) ? 0 : obj_boxes(o, s_obj_n[o]);
        if (!bx) {
            for (i = 0; i < n && i < s_obj_n[o]; i++) {
                t = s_obj[o][i];
                if (t->active && !t->inactive && collide_fast(self, t)) return 1;
            }
            continue;
        }
        if (n > s_obj_n[o]) n = s_obj_n[o];
        {
            GMInstance **lst = s_obj[o];
            int al = self->bbox_left, ar = self->bbox_right, at = self->bbox_top, ab = self->bbox_bottom, hit = 0;
#ifdef GM_SOLID_CHECK
            for (i = 0; i < n; i++) {   /* інваріант копії: дійсна — bbox не застарів і збігається */
                const GMSolidBox *e = &bx[i];
                if (e->ok && (lst[i]->bbox_stale || e->l != lst[i]->bbox_left || e->r != lst[i]->bbox_right ||
                              e->t != lst[i]->bbox_top || e->b != lst[i]->bbox_bottom)) {
                    fprintf(stderr, "[gm] SOLID_CHECK: stale object box obj=%d i=%d frame=%ld\n", o, i, (long)gm_state.frame);
                    abort();
                }
            }
#endif
            if (n < GM_OBG_MIN || (hit = gm_obg_scan(o, n, self, bx, lst, s_ob[o].gen)) < 0) {   /* без сітки (objgrid.c) — лінійний перегляд */
                hit = 0;
            for (i = 0; i < n; i++) {
                GMSolidBox *e = &bx[i];
                if (!e->ok) {
                    t = lst[i];
                    if (!t->active || t->inactive || t == self) continue;
                    gm_update_bbox(t);
                    e->l = t->bbox_left; e->r = t->bbox_right; e->t = t->bbox_top; e->b = t->bbox_bottom;
                    e->ok = 1;
                }
                if (ar < e->l || e->r < al || ab < e->t || e->b < at) continue;
                t = lst[i];
                if (t == self || !t->active || t->inactive) continue;
                if (collision_precise(self, t)) { hit = 1; break; }
            }
            }
#ifdef GM_SOLID_CHECK
            {
                int ref = 0;
                for (i = 0; i < n && !ref; i++) {
                    t = lst[i];
                    if (t->active && !t->inactive && collide_fast(self, t)) ref = 1;
                }
                if (ref != hit) {
                    fprintf(stderr, "[gm] SOLID_CHECK: place_meeting differs obj=%d frame=%ld\n", o, (long)gm_state.frame);
                    abort();
                }
            }
#endif
            if (hit) return 1;
        }
    }
    return 0;
}

/* Чи є інстанс об'єкта (з нащадками), що задовольняє pred. Порядок перегляду не важливий — лише для pred
 * без побічних ефектів (place_meeting): списки об'єкта й нащадків переглядаються по черзі, без злиття за seq
 * (злиття — O(кількість списків) на крок; objEnemy → objSolid у туторіалі — ~1400 перевірок на кадр).
 * Ті самі інстанси, що й у gm_find_instance_with (той самий знімок кількості на старті). */
int gm_any_instance_with(int object, int (*pred)(GMInstance *, void *), void *ud) {
    GMIter it;
    GMInstance *t;
    int k;
    if (object < 0 || object >= 100000) return gm_find_instance_with(0, object, pred, ud) != 0;
    gm_iter_identity(&it, object);
    if (it.kind != 3) {
        while ((t = gm_iter_next(&it)) != 0)
            if (pred(t, ud)) return 1;
        return 0;
    }
    for (k = 0; k < it.nd; k++) {
        int o = it.dobj[k], n = it.dcnt[k], i;
        for (i = 0; i < n && i < s_obj_n[o]; i++) {
            t = s_obj[o][i];
            if (t->active && !t->inactive && pred(t, ud)) return 1;
        }
    }
    return 0;
}

/* ====================================================================== */
/* Стан кімнат і збереження (R1.8.6): persistent-кімнати, game_save / load */
/* ====================================================================== */
/* Компактний знімок (docs/GM7_RUNNER.md, розділ 9): структура інстанса без вказівників, лише задані змінні (пари
 * «номер → значення»; у середньому 1–3 на інстанс замість 475 слотів), комірки масивів, рядки — копіями (знімок не
 * бере участі в збиранні рядків). Формат живе лише в пам'яті процесу (VFS у пам'яті), між версіями не переноситься. */
typedef struct { unsigned char *p; size_t n, cap; int bad; } Blob;
typedef struct { const unsigned char *p; size_t n, pos; int bad; } BRd;

static inline void bput_body(Blob *b, const void *d, size_t n) {
    if (b->bad) return;
    if (b->n + n > b->cap) {
        size_t cap = b->cap ? b->cap : 4096;
        unsigned char *q;
        while (cap < b->n + n) cap += cap < 65536u ? cap : 65536u;   /* без подвоєння: 518 КБ просили 1 МБ поспіль */
        q = (unsigned char *)gm_blob_realloc(b->p, cap);
        if (!q) { gm_alloc_fail("save blob", (unsigned long)cap); b->bad = 1; return; }
        b->p = q;
        b->cap = cap;
    }
    memcpy(b->p + b->n, d, n);
    b->n += n;
}
/* Закріплення рішень (див. початок файлу): з межею бюджету запис ішов викликами bput і її клону з n = 4
 * (bput.constprop.0); без межі GCC вбудовував bput у write_room / read_room / gm_game_save — холодний код ріс на ~4 КБ
 * і зсував теплі функції колізій за ним (набори I-кешу). used — щоб IPA не змінювала тіло за відомими викликачами. */
static void __attribute__((noinline, noclone, used)) bput_fn(Blob *b, const void *d, size_t n) GM_PIN("bput");
static void bput_fn(Blob *b, const void *d, size_t n) { bput_body(b, d, n); }
static void __attribute__((noinline, noclone)) bput4(Blob *b, const void *d) GM_PIN("bput.constprop.0");
static void bput4(Blob *b, const void *d) { bput_body(b, d, 4); }
#define bput(b, d, n) (__builtin_constant_p(n) && (n) == 4 ? bput4((b), (d)) : bput_fn((b), (d), (n)))
static void bput_i(Blob *b, int v) { bput(b, &v, sizeof v); }
static inline __attribute__((always_inline)) void bput_val(Blob *b, GMValue v) {
    unsigned char t = GM_IS_UNSET(v) ? 2 : v.s ? 1 : 0;
    bput(b, &t, 1);
    if (t == 0) bput(b, &v.r, sizeof v.r);
    else if (t == 1) { int n = (int)strlen(v.s); bput_i(b, n); bput(b, v.s, (size_t)n); }
}
static void bget(BRd *r, void *d, size_t n) {
    if (r->bad || r->pos + n > r->n) { r->bad = 1; memset(d, 0, n); return; }
    memcpy(d, r->p + r->pos, n);
    r->pos += n;
}
static int bget_i(BRd *r) { int v; bget(r, &v, sizeof v); return v; }
/* bget з n = 4 під назвою клону, який GCC робив сам з межею бюджету (bget.constprop.0), і читання int через нього —
 * для викликів, що лишались позавбудовними (закріплення рішень, див. початок файлу) */
static void __attribute__((noinline, noclone)) bget4(BRd *r, void *d) GM_PIN("bget.constprop.0");
static void bget4(BRd *r, void *d) { bget(r, d, 4); }
static int bget_i_pin(BRd *r) { int v; bget4(r, &v); return v; }
static GMValue bget_val(BRd *r) {
    unsigned char t = 0;
    GMValue v = GM_UNDEF;
    bget(r, &t, 1);
    if (t == 0) bget(r, &v.r, sizeof v.r);
    else if (t == 1) {
        int n = bget_i(r);
        char *q;
        if (n < 0 || r->pos + (size_t)n > r->n) { r->bad = 1; return v; }
        q = gm_str_alloc((size_t)n);
        if (!q) { r->bad = 1; return v; }
        memcpy(q, r->p + r->pos, (size_t)n);
        q[n] = 0;
        r->pos += (size_t)n;
        v.s = q;
    } else { v.r = 0; v.s = GM_UNSET_MARK; }
    return v;
}

/* комірки масиву — у зворотному порядку списку: відновлення вставляє в голову (arr_cell), тож список той самий */
static void write_cells(Blob *b, GMArrCell *head, unsigned n) {
    GMArrCell **v = (GMArrCell **)malloc(sizeof(*v) * (size_t)(n + 1));
    GMArrCell *a;
    unsigned k = 0;
    if (!v) { gm_alloc_fail("save array cells", (unsigned long)(n + 1) * sizeof(*v)); b->bad = 1; return; }
    for (a = head; a && k < n; a = a->next) v[k++] = a;
    bput_i(b, (int)k);
    while (k--) { bput_i(b, v[k]->var); bput_i(b, v[k]->i); bput_i(b, v[k]->j); bput_val(b, v[k]->v); }
    free(v);
}
static void write_instance(Blob *b, GMInstance *in) {
    GMInstance c = *in;
    int v, n = 0;
    c.vars = 0; c.arrays = 0; c.arrtab = 0; c.arrn = 0; c.solid_idx = -1; c.bb_trig_ok = 0; c.bbox_stale = 1;
    if (GM_RUN7) c.seq = 0;   /* номер у списках — не стан: відновлення дає новий (list_push), а хеш і стиснення знімка від нього залежали б */
    bput(b, &c, sizeof c);
    for (v = 0; v < USER_VARS; v++) n += !GM_IS_UNSET(in->vars[v]);
    bput_i(b, n);
    for (v = 0; v < USER_VARS; v++)
        if (!GM_IS_UNSET(in->vars[v])) { bput_i(b, v); bput_val(b, in->vars[v]); }
    write_cells(b, in->arrays, in->arrn);
}
static GMInstance *read_instance(BRd *r) {
    GMInstance *in = (GMInstance *)inst_alloc_mem();
    int k, n, solid;
    if (!in) { r->bad = 1; return 0; }
    bget(r, in, sizeof *in);
    in->vars = (GMValue *)gm_xrealloc(0, sizeof(GMValue) * (USER_VARS > 0 ? USER_VARS : 1), "instance variables");
    in->arrays = 0; in->arrtab = 0; in->arrn = 0; in->solid_idx = -1; in->bb_trig_ok = 0; gm_bbox_dirty(in);
    for (k = 0; k < USER_VARS; k++) { in->vars[k].r = 0; in->vars[k].s = GM_UNSET_MARK; }
    n = bget_i(r);
    for (k = 0; k < n && !r->bad; k++) {
        int v = bget_i(r);
        GMValue val = bget_val(r);
        if (v >= 0 && v < USER_VARS) in->vars[v] = val; else r->bad = 1;
    }
    n = bget_i(r);
    for (k = 0; k < n && !r->bad; k++) {
        int var = bget_i(r), i = bget_i(r), j = bget_i(r);
        GMValue val = bget_val(r);
        *arr_cell(&in->arrays, &in->arrtab, &in->arrn, var, i, j, 1) = val;
    }
    solid = in->solid;
    in->solid = 0;
    set_solid(in, solid);
    return in;
}

/* Стан кімнати (OpenGMK RoomState): розміри, швидкість, persistent, види, фони, колір, плитки й інстанси. Інстанси —
 * у порядку вставки; окремо — їхній порядок малювання (стабільне сортування за глибиною зберігає попередній порядок
 * однакових глибин, тож його не можна відновити із самої вставки). skip_persistent — без persistent-інстансів (вони
 * йдуть у наступну кімнату). */
static void write_room(Blob *b, int skip_persistent) {
    int k, n = 0, nt = gm_draw_tile_count();
    unsigned char *tf;
    bput_i(b, gm_state.width); bput_i(b, gm_state.height); bput_i(b, gm_state.speed); bput_i(b, gm_state.persistent);
    bput_i(b, gm_state.views_enabled);
    bput(b, gm_state.views, sizeof gm_state.views);
    bput(b, gm_state.view_angle, sizeof gm_state.view_angle);
    bput(b, gm_state.backgrounds, sizeof gm_state.backgrounds);
    bput_i(b, gm_state.background_color); bput_i(b, gm_state.background_showcolor);
    bput_i(b, nt);
    tf = (unsigned char *)malloc((size_t)nt + 1);
    if (!tf) { gm_alloc_fail("save tile flags", (unsigned long)nt + 1); b->bad = 1; return; }
    gm_draw_tile_flags_get(tf);
    bput(b, tf, (size_t)nt);
    free(tf);
#define KEEP_IN_ROOM(in) ((in)->active && !(skip_persistent && (in)->persistent))
    for (k = 0; k < s_count; k++) n += KEEP_IN_ROOM(s_list[k]);
    bput_i(b, n);
    for (k = 0; k < s_count; k++) if (KEEP_IN_ROOM(s_list[k])) write_instance(b, s_list[k]);
    for (k = 0, n = 0; k < s_count; k++) if (KEEP_IN_ROOM(s_list[k])) s_list[k]->solid_idx = n++;   /* тимчасово: номер у знімку */
    for (k = 0; k < s_count; k++) if (KEEP_IN_ROOM(s_draw[k])) bput_i(b, s_draw[k]->solid_idx);
    for (k = 0; k < s_count; k++) if (KEEP_IN_ROOM(s_list[k])) s_list[k]->solid_idx = -1;
    for (k = 0; k < s_nsolid; k++) s_solid[k]->solid_idx = k;   /* відновити позиції у списку твердих */
#undef KEEP_IN_ROOM
}
/* Відновлення в кімнату gm_state.room (плитки вже скинуто gm_draw_room_start). Інстанс з id уже наявного
 * (persistent) не відновлюється — OpenGMK load_room: persistent-інстанс перекриває збережений. */
/* globalvar (раннер GM 7.0, docs/GM7_RUNNER.md, розділ 5): оголошення — інструкція, яка під час виконання ставить байт імені
 * (0x529974), а звернення без «global.» цей байт перевіряє (0x52bb53 → 0x5299fc). До того ім'я — змінна інстанса. Байти входять
 * у game_save (0x529a48) і відновлюються game_load (0x529aa4); game_restart їх не скидає (так і в OpenGMK).
 * DEVIATION(D-73): у розкладці PS — як у порту Updated: стале розділення (gm_globalvar_own), оголошення нічого не змінює. */
unsigned char gm_globalvar[GM_GLOBALVAR_COUNT] HM_BSS_TAIL = {1};
extern const short gm_globalvar_var[GM_GLOBALVAR_COUNT];
extern const unsigned char gm_globalvar_own[GM_GLOBALVAR_COUNT];
static int globalvar_dynamic(void) { return gm_pad_layout != GM_LAYOUT_PS && gm_upd_clear; }
static HM_TAIL void globalvar_init(void) {   /* записи вводу до версії 11 — усі імена глобальні від старту, як тоді */
    int k;
    for (k = 0; k < GM_GLOBALVAR_COUNT; k++) gm_globalvar[k] = !gm_upd_clear || (gm_pad_layout == GM_LAYOUT_PS && !gm_globalvar_own[k]);
}
HM_TAIL void gm_globalvar_exec(int k) {
    int g = gm_globalvar_var[k];
    if (!globalvar_dynamic() || gm_globalvar[k]) return;
    gm_globalvar[k] = 1;
    if (g >= 0 && !gm_global_is_set(g)) gm_gset(g, gm_num(0));   /* OpenGMK: globals.fields.or_insert(0) */
}

static void read_room(BRd *r) {
    int k, n, nt, base;
    GMInstance **tmp;
    unsigned char *tf;
    gm_state.width = bget_i(r); gm_state.height = bget_i(r); gm_state.speed = bget_i(r); gm_state.persistent = bget_i(r);
    gm_state.views_enabled = bget_i(r);
    bget(r, gm_state.views, sizeof gm_state.views);
    bget(r, gm_state.view_angle, sizeof gm_state.view_angle);
    bget(r, gm_state.backgrounds, sizeof gm_state.backgrounds);
    gm_state.background_color = bget_i(r); gm_state.background_showcolor = bget_i(r);
    nt = bget_i(r);
    if (nt < 0 || r->pos + (size_t)nt > r->n) { r->bad = 1; return; }
    tf = (unsigned char *)malloc((size_t)nt + 1);
    if (!tf) { gm_alloc_fail("load tile flags", (unsigned long)nt + 1); r->bad = 1; return; }
    bget(r, tf, (size_t)nt);
    gm_draw_tile_flags_set(tf, nt);
    free(tf);
    n = bget_i(r);
    if (n < 0 || r->bad) { r->bad = 1; return; }
    tmp = (GMInstance **)gm_xcalloc((size_t)n + 1, sizeof(*tmp), "room restore");
    base = s_count;
    for (k = 0; k < n && !r->bad; k++) {
        GMInstance *in = read_instance(r);
        if (!in) break;
        if (gm_instance_by_id(in->id)) { instance_free(in); continue; }   /* є persistent з цим id */
        tmp[k] = in;
        list_push(in);
    }
    /* порядок малювання відновлених: s_draw[base…] — у записаному порядку */
    for (k = 0; k < n && !r->bad; k++) {
        int idx = bget_i(r);
        if (idx >= 0 && idx < n && tmp[idx]) { s_draw[base++] = tmp[idx]; tmp[idx] = 0; }   /* битий порядок — без дублікатів */
    }
    free(tmp);
    /* хвіст знімка game_save (у збереженій кімнаті його немає) — прапорці globalvar; тут, а не в do_game_load: gm_frame, куди її
     * вбудовано, займає рівно свій резерв (hot_funcs.txt) */
    if (globalvar_dynamic() && !r->bad && r->n - r->pos == GM_GLOBALVAR_COUNT) {
        memcpy(gm_globalvar, r->p + r->pos, GM_GLOBALVAR_COUNT);
        r->pos += GM_GLOBALVAR_COUNT;
    }
}

/* збережені persistent-кімнати і прапорець persistent кімнати-ресурсу (room_set_persistent змінює ресурс) */
static Blob *s_stored;
static signed char *s_room_pers;
static int room_persistent_flag(int room) {
    if (!s_room_pers) {
        int k;
        s_room_pers = (signed char *)gm_xrealloc(0, (size_t)gm_room_count, "room persistent flags");
        for (k = 0; k < gm_room_count; k++) s_room_pers[k] = (signed char)(gm_rooms[k].persistent ? 1 : 0);
    }
    return s_room_pers[room];
}
void gm_room_set_persistent(int room, int on) {
    if (room < 0 || room >= gm_room_count || !gm_rooms[room].name) return;
    room_persistent_flag(room);
    s_room_pers[room] = (signed char)(on ? 1 : 0);
}
static void stored_free(int room) {   /* і без p: невдале перше виділення лишає bad = 1, і кімната більше не зберігалась */
    if (s_stored) { free(s_stored[room].p); memset(&s_stored[room], 0, sizeof(Blob)); }
}
static unsigned stored_rooms_hash(unsigned h) {   /* збережені кімнати (байти знімка) і прапорці persistent */
    int r;
    for (r = 0; s_stored && r < gm_room_count; r++)
        if (s_stored[r].p) {   /* хеш — за вмістом, а не за стисненими байтами */
            size_t n = 0;
            unsigned char *raw = gm_blob_unpack(s_stored[r].p, s_stored[r].n, &n);
            h = hash_bytes(h, &r, sizeof r);
            if (raw) h = hash_bytes(h, raw, n);
            free(raw);
        }
    if (s_room_pers) h = hash_bytes(h, s_room_pers, (size_t)gm_room_count);
    return h;
}
unsigned long gm_stored_rooms_bytes(int *count) {   /* налагодження / журнал PS2 */
    unsigned long sum = 0;
    int k, n = 0;
    for (k = 0; s_stored && k < gm_room_count; k++) if (s_stored[k].p) { sum += s_stored[k].n; n++; }
    if (count) *count = n;
    return sum;
}

/* game_save: глобальні змінні, прапорці кімнат, усі збережені кімнати, поточна кімната (з persistent-інстансами),
 * last_instance_id — як у раннері GM 7.0 (0x4d8ec0; генератора випадкових чисел, структур даних і поверхонь немає). */
static const char SAVE_MAGIC[4] = { 'H', 'M', 'S', '1' };
static unsigned long s_last_save_bytes;
unsigned long gm_last_save_bytes(void) { return s_last_save_bytes; }   /* журнал PS2 */
static int s_save_lost HM_BSS_TAIL = 0;
/* Знімок не вмістився. Старий лишати не можна: рестарт кинув би гравця на місце, де його зроблено, — у попередню главу (play24, 2026-12-29).
 * Тож звільнити його й спробувати ще раз на звільненому місці; і тоді ні — рестарт почне поточну кімнату спочатку (load_missing). */
static HM_TAIL void save_failed(const char *name) {
    static int again HM_BSS_TAIL = 0;
    unsigned long n;
    if (!again && gm_vfs_get(name, &n)) {
        printf("[gm] game_save: out of memory, retry without the old snapshot\n");
        gm_vfs_drop(name);
        again = 1;
        s_save_lost = 0;
        gm_game_save(name);
        again = 0;
        return;
    }
    s_save_lost = 1;
    gm_runtime_error("game_save: out of memory");
}
static HM_TAIL void load_missing(const char *msg) {
    if (s_save_lost) { printf("[gm] game_load: no snapshot, restarting the room\n"); gm_goto_room(gm_state.room); }
    else gm_runtime_error(msg);
}
void gm_game_save(const char *name) {
    Blob b;
    int k, n = 0;
    memset(&b, 0, sizeof b);
    if (!s_globals_init) globals_init();
    bput(&b, SAVE_MAGIC, 4);
    bput_i(&b, gm_state.room);
    bput_i(&b, gm_state.last_instance_id);
    for (k = GM_GLOBAL_BUILTIN_COUNT; k < GM_GLOBAL_VAR_COUNT; k++) n += !GM_IS_UNSET(s_globals[k]);
    bput_i(&b, n);
    for (k = GM_GLOBAL_BUILTIN_COUNT; k < GM_GLOBAL_VAR_COUNT; k++)
        if (!GM_IS_UNSET(s_globals[k])) { bput_i(&b, k); bput_val(&b, s_globals[k]); }
    write_cells(&b, s_garrays, s_garrn);
    room_persistent_flag(0);
    bput_i(&b, gm_room_count);
    bput(&b, s_room_pers, (size_t)gm_room_count);
    for (k = 0; k < gm_room_count; k++) {
        int has = s_stored && s_stored[k].p;
        bput_i(&b, has ? (int)s_stored[k].n : -1);
        if (has) bput(&b, s_stored[k].p, s_stored[k].n);
    }
    write_room(&b, 0);
    if (globalvar_dynamic()) bput(&b, gm_globalvar, GM_GLOBALVAR_COUNT);   /* читає read_room */
    bput(&b, "", 1);   /* нуль-термінатор для VFile (не входить у розмір) */
    if (b.bad) {
        free(b.p);
        save_failed(name);
    } else {
        size_t sz = b.n - 1;
        unsigned char *q = (unsigned char *)realloc(b.p, sz + 1);
        if (q) { b.p = q; b.cap = sz + 1; }
        else gm_alloc_fail("save file", (unsigned long)sz + 1);
        if (gm_vfs_take(name, (char *)b.p, (unsigned long)sz, (unsigned long)b.cap)) {
            s_last_save_bytes = (unsigned long)sz;
        } else {
            free(b.p);
            save_failed(name);
        }
    }
}

static char s_load_name[64];
void gm_game_load(const char *name) {   /* відкладено до кінця кадру, як зміна кімнати (раннер: код сцени −300) */
    strncpy(s_load_name, name, sizeof s_load_name - 1);
    s_load_name[sizeof s_load_name - 1] = 0;
    gm_state.pending_room = -4;
}
static void do_game_load(void);   /* після load_room — використовує його допоміжні */
extern unsigned char gm_key_held[256], gm_mouse_held[4];

/* ====================================================================== */
/* Кімнати (game.rs load_room)                                             */
/* ====================================================================== */
void gm_goto_room(int room) {
    if (room < 0 || room >= gm_room_count || !gm_rooms[room].name) {
        gm_runtime_error("room_goto: room does not exist");
        return;
    }
    gm_state.pending_room = room;
}

static void run_other_event_all(int sub) {
    GMIter it;
    GMInstance *in;
    gm_iter_draw(&it);
    while ((in = gm_iter_next(&it)) != 0) gm_run_instance_event(GM_EV_OTHER, sub, in, in);
}

/* DEVIATION(D-98): рівні порту; записи вводу до версії 15 і розкладка exe — рівні exe */
static HM_TAIL int upd_rooms(void) { return gm_pad_layout == GM_LAYOUT_PS && gm_upd_rest; }
HM_TAIL const GMRoomDef *gm_room_def(int room) {
    int k;
    for (k = 0; k < gm_rooms_upd_count && upd_rooms(); k++) if (gm_rooms_upd_index[k] == room) return &gm_rooms_upd[k];
    return &gm_rooms[room];
}
static HM_TAIL int first_instance_id(void) { return upd_rooms() ? gm_last_instance_id_upd : gm_last_instance_id; }

/* Раннер (0x540448 → 0x540048): persistent-інстанси переходять у нову кімнату копіями й дописуються в кінець головного списку,
 * після її власних, — ще до коду створення й Create. np — скільки їх на початку списків. */
static HM_TAIL void persistent_last(int np) {
    size_t rest = sizeof(*s_draw) * (size_t)(s_count - np);
    GMInstance **t;
    if (np > 0 && rest) {
        t = (GMInstance **)gm_xrealloc(0, sizeof(*t) * (size_t)np, "persistent instances");
        memcpy(t, s_draw, sizeof(*t) * (size_t)np);
        memmove(s_draw, s_draw + np, rest);
        memmove(s_list, s_list + np, rest);
        memcpy(s_draw + s_count - np, t, sizeof(*t) * (size_t)np);
        memcpy(s_list + s_count - np, t, sizeof(*t) * (size_t)np);
        free(t);
    }
    order_set();
}

static void load_room(int room) {
    const GMRoomDef *r = gm_room_def(room);
    GMInstance **created;
    int k, ncreated = 0, is_stored, np;
    if (GM_RUN7) cleanup_reorder();   /* раннер 0x540458: прибирання — до Room End */
    /* Room End для поточної кімнати */
    if (gm_state.room >= 0) {
        int saved = gm_state.pending_room;
        gm_state.pending_room = -1;
        run_other_event_all(5);
        gm_state.pending_room = saved;
    }
    gm_state.pending_room = -1;
    /* persistent-кімната зберігається без persistent-інстансів (вони переходять далі) — OpenGMK load_room:
     * `if self.room.persistent && !self.game_start { stored_rooms.push(room_state) }` */
    if (!s_stored) s_stored = (Blob *)gm_xcalloc((size_t)gm_room_count, sizeof(Blob), "stored rooms");
    if (gm_state.room >= 0 && gm_state.persistent && s_stored) {
        stored_free(gm_state.room);
        write_room(&s_stored[gm_state.room], 1);
        if (s_stored[gm_state.room].bad ||
            !gm_blob_pack(&s_stored[gm_state.room].p, &s_stored[gm_state.room].n, &s_stored[gm_state.room].cap)) { stored_free(gm_state.room); gm_runtime_error("persistent room: out of memory"); }
    }
    cleanup_deleted(1);   /* лишаються тільки persistent-інстанси */
    np = s_count;
    s_reorder = 0;
    mask_cache_clear();
    plat_room_start();
    gm_state.room = room;
    is_stored = s_stored && s_stored[room].p;
    gm_draw_room_start();
    if (is_stored) {   /* збережений стан: без створення інстансів, Create і коду кімнати */
        BRd rd;
        unsigned char *raw = gm_blob_unpack(s_stored[room].p, s_stored[room].n, &rd.n);
        rd.p = raw; rd.pos = 0; rd.bad = !raw;
        if (raw) read_room(&rd);
        free(raw);
        if (rd.bad) gm_runtime_error("persistent room: corrupt state");
        stored_free(room);
        if (GM_RUN7) {
            persistent_last(np);
            /* у збереженій кімнаті раннера ті, хто перейшов з неї далі, лежать позначеними знищеними до першого прибирання: воно й
             * перебудує списки за об'єктом */
            s_reorder = 1;
        }
    } else {
    gm_state.width = r->width;
    gm_state.height = r->height;
    gm_state.speed = r->speed;
    gm_state.persistent = room_persistent_flag(room);
    gm_state.views_enabled = r->views_enabled;
    memcpy(gm_state.views, r->views, sizeof(gm_state.views));
    memset(gm_state.view_angle, 0, sizeof(gm_state.view_angle));
    memcpy(gm_state.backgrounds, r->backgrounds, sizeof(gm_state.backgrounds));
    gm_state.background_color = r->color;
    gm_state.background_showcolor = r->draw_color;

    created = (GMInstance **)gm_xrealloc(0, sizeof(GMInstance *) * (size_t)(r->instance_count + 1), "room instances");
    for (k = 0; k < r->instance_count; k++) {
        const GMRoomInstDef *d = &r->instances[k];
        if (d->object < 0 || d->object >= gm_object_count || !gm_objects[d->object].name) continue;
        if (gm_instance_by_id(d->id)) { created[ncreated++] = 0; s_reorder = 1; continue; }   /* вже є (persistent); раннер — створює й позначає знищеним */
        created[ncreated++] = instance_new(d->id, (gm_real)d->x, (gm_real)d->y, d->object);
    }
    if (GM_RUN7) persistent_last(np);
    {
        int ci = 0;
        for (k = 0; k < r->instance_count; k++) {
            const GMRoomInstDef *d = &r->instances[k];
            GMInstance *in;
            if (d->object < 0 || d->object >= gm_object_count || !gm_objects[d->object].name) continue;
            in = created[ci++];
            if (!in || !in->active) continue;
            /* спершу код створення, потім Create — раннер 0x540239…0x5402a8 (так і OpenGMK, swap_creation_events = false) */
            if (d->creation_code) {
                GMCtx ctx;
                ctx.self = ctx.other = in;
                ctx.argc = 0;
                ctx.argv = 0;
                d->creation_code(&ctx);
            }
            gm_run_instance_event(GM_EV_CREATE, 0, in, in);
        }
    }
    free(created);
    }
    if (gm_state.game_start) {
        run_other_event_all(2);
        gm_state.game_start = 0;
    }
    if (r->creation_code && !is_stored) {
        GMInstance *dummy = instance_new(-1, 0, 0, 0);   /* фіктивний інстанс об'єкта 0 (раннер 0x540330: id 0, поза списками) */
        GMCtx ctx;
        dummy->active = 1;
        if (GM_RUN7) dummy->inactive = 1;   /* у списках його не видно */
        s_with_epoch++;
        ctx.self = ctx.other = dummy;
        ctx.argc = 0;
        ctx.argv = 0;
        r->creation_code(&ctx);
        dummy->active = 0;
        s_reorder |= s_dead_pending;   /* знищених у Create раннер прибирає лише після першого кроку — тоді ж і перебудова */
        s_dead_pending = 1;
        s_with_epoch++;
        cleanup_deleted(0);
    }
    run_other_event_all(4);
    /* «Кадр 0»: OpenGMK game.rs load_room — якщо Room Start не запитав нову зміну кімнати, кімната одразу
     * малюється (self.draw(), без показу на екрані: present — лише в кінці frame()). Події Draw змінюють стан
     * гри, тож вони виконуються раз іще до першого Step: objTitle саме в Draw уперше задає `color`, який читає
     * Step (без кадру 0 раннер GM 7.0 дав би «Unknown variable color» — прапорець treat_uninitialized_as_0 = 0,
     * docs/GM7_RUNNER.md). */
    if (gm_state.pending_room == -1) gm_draw_frame();
}

/* game_load (OpenGMK load_gm_save / GMSave::into_game): без подій; інстанси, збережені кімнати й глобальні змінні —
 * зі знімка; структури даних, шляхи, сітки, поверхні й генератор випадкових чисел не змінюються; ввід очищується. */
static void do_game_load(void) {
    unsigned long size = 0;
    const char *data = gm_vfs_get(s_load_name, &size);
    BRd rd;
    char magic[4];
    int k, n, room;
    gm_state.pending_room = -1;
    if (!data) { load_missing("game_load: file does not exist"); return; }
    rd.p = (const unsigned char *)data; rd.n = size; rd.pos = 0; rd.bad = 0;
    bget4(&rd, magic);
    if (memcmp(magic, SAVE_MAGIC, 4)) { gm_runtime_error("game_load: not a save file"); return; }
    room = bget_i_pin(&rd);
    if (room < 0 || room >= gm_room_count || !gm_rooms[room].name) { gm_runtime_error("game_load: bad room"); return; }
    s_with_epoch++;
    for (k = 0; k < s_count; k++) s_list[k]->active = 0;   /* усі інстанси — без подій */
    s_dead_pending = 1;
    cleanup_deleted(0);
    gm_state.last_instance_id = bget_i_pin(&rd);
    if (!s_globals_init) globals_init();
    for (k = GM_GLOBAL_BUILTIN_COUNT; k < GM_GLOBAL_VAR_COUNT; k++) { s_globals[k].r = 0; s_globals[k].s = GM_UNSET_MARK; }
    while (s_garrays) { GMArrCell *c = s_garrays; s_garrays = c->next; free(c); }
    arr_tab_free(s_garrtab); s_garrtab = 0; s_garrn = 0;
    n = bget_i_pin(&rd);
    for (k = 0; k < n && !rd.bad; k++) {
        int v = bget_i_pin(&rd);
        GMValue val = bget_val(&rd);
        if (v >= GM_GLOBAL_BUILTIN_COUNT && v < GM_GLOBAL_VAR_COUNT) s_globals[v] = val; else rd.bad = 1;
    }
    n = bget_i_pin(&rd);
    for (k = 0; k < n && !rd.bad; k++) {
        int var = bget_i(&rd), i = bget_i_pin(&rd), j = bget_i_pin(&rd);
        GMValue val = bget_val(&rd);
        *arr_cell(&s_garrays, &s_garrtab, &s_garrn, var, i, j, 1) = val;
    }
    n = bget_i_pin(&rd);
    room_persistent_flag(0);
    if (n != gm_room_count) rd.bad = 1;
    else bget(&rd, s_room_pers, (size_t)n);
    if (!s_stored) s_stored = (Blob *)gm_xcalloc((size_t)gm_room_count, sizeof(Blob), "stored rooms");
    for (k = 0; k < gm_room_count && !rd.bad; k++) {
        int len = bget_i(&rd);
        stored_free(k);
        if (len < 0) continue;
        if (rd.pos + (size_t)len > rd.n) { rd.bad = 1; break; }
        s_stored[k].p = (unsigned char *)malloc((size_t)len + 1);
        if (!s_stored[k].p) { gm_alloc_fail("load stored room", (unsigned long)len + 1); rd.bad = 1; break; }
        memcpy(s_stored[k].p, rd.p + rd.pos, (size_t)len);
        s_stored[k].n = s_stored[k].cap = (size_t)len;
        rd.pos += (size_t)len;
    }
    mask_cache_clear();
    plat_room_start();
    gm_state.room = room;
    gm_draw_room_start();
    read_room(&rd);
    if (rd.bad) gm_runtime_error("game_load: corrupt save");
    if (GM_RUN7) order_from_draw();   /* раннер 0x4afb04: списки за об'єктом — з головного */
    gm_set_updated_mode();     /* D-73: global.hm_updated — від поточної розкладки, а не зі збереження */
    gm_padmap_reset_latch();
    memset(gm_key_held, 0, sizeof gm_key_held);   /* OpenGMK: keyboard_clear_all / mouse_clear_all */
    memset(gm_mouse_held, 0, sizeof gm_mouse_held);
}

static HM_TAIL void restart_reset(void) {   /* один виклик: gm_frame, куди це вбудовано, — закріпленого розміру */
    int k;
    /* Вихід у меню з паузи: об'єктів і глобальних змінних більше немає, тож номери спрайтів і сіток, створених під час гри,
     * загублено (в оригіналі їхня пам'ять лишається зайнятою). R1.9.3: кров рівня (objSurfacer, Room End) — ~100 КБ за кожен
     * вихід. Нумерація не змінюється. Другий виклик — знімок паузи: дозволяє поверхню паузи знову. */
    gm_dyn_sprites_drop();
    gm_screen_shot_drop();
    gm_grids_drop();
    gm_padmap_reset_latch();
    /* Раннер (0x540698, 0x5405dc) лічильника номерів інстансів і прапорців room_set_persistent (поле ресурсу, 0x5709d0) не
     * скидає; у грі це не спостережно. Записи до версії 19 — з колишнім скиданням. */
    if (GM_RUN7) return;
    gm_state.last_instance_id = first_instance_id();
    if (s_room_pers)
        for (k = 0; k < gm_room_count; k++) s_room_pers[k] = (signed char)(gm_rooms[k].persistent ? 1 : 0);
}
/* game_restart (pending_room == -3): повний перезапуск гри — Room End, Game End, скидання інстансів,
 * збережених кімнат, глобальних змінних і шляхів, перехід у першу кімнату (Game Start). */
static void do_game_restart(void) {
    int k;
    gm_state.pending_room = -1;
    if (gm_state.room >= 0) {
        run_other_event_all(5);   /* Room End */
        run_other_event_all(3);   /* Game End */
    }
    gm_state.pending_room = -1;
    s_with_epoch++;
    for (k = 0; k < s_count; k++) s_list[k]->active = 0;
    s_dead_pending = 1;
    cleanup_deleted(0);
    for (k = 0; s_stored && k < gm_room_count; k++) stored_free(k);
    globals_init();
    while (s_garrays) { GMArrCell *c = s_garrays; s_garrays = c->next; free(c); }
    arr_tab_free(s_garrtab); s_garrtab = 0; s_garrn = 0;
    gm_paths_reset();
    gm_state.room = -1;
    gm_state.pending_room = -1;
    gm_state.game_start = 1;
    gm_state.presented = 0;
    gm_state.refresh_pending = 0;
    gm_set_updated_mode();
    restart_reset();
    memset(gm_key_held, 0, sizeof gm_key_held);
    memset(gm_mouse_held, 0, sizeof gm_mouse_held);
    /* Раннер: −200 → кінець гри 0x540698, потім старт гри 0x5405dc, де System.Randomize (0x540618) — перед першою
     * кімнатою (docs/GM7_RUNNER.md, game_restart). */
    if (gm_reseed_on_restart) gm_state.rand_seed = gm_restart_seed_fn ? gm_restart_seed_fn() : gm_init_seed;
    load_room(gm_room_order[0]);
}

/* Restart у меню паузи — режим Updated (D-73; реверс HotlineGL.exe, docs/UPDATED_PORT.md «Restart у меню паузи»; накладка
 * tools/gmlc/updated.py). Кімнату рівня порт тримає в глобальній змінній; тут — поза global (нумерація глобальних входить
 * у хеші стану) і поза знімком game_save: її ставить саме меню маски ще до свого знімка tempsave.sav. */
int gm_pause_restart = 1;   /* 0 — відтворення запису вводу до версії 5: у меню паузи ще три пункти */
static int s_restart_room HM_BSS_TAIL = 0;   /* номер кімнати + 1; 0 — рестарт недоступний (заставка, екран оцінки) */
static int pause_has_restart(void) { return gm_pad_layout == GM_LAYOUT_PS && gm_pause_restart; }
HM_TAIL GMValue gmb_hm_restart_room(GMCtx *ctx, int argc, const GMValue *argv) {   /* 1 — поточна кімната, 0 — немає */
    (void)ctx;
    s_restart_room = argc && gm_truthy(argv[0]) ? gm_state.room + 1 : 0;
    return GM_UNDEF;
}
HM_TAIL GMValue gmb_hm_pause_items(GMCtx *ctx, int argc, const GMValue *argv) {
    (void)ctx; (void)argc; (void)argv;
    return gm_num(pause_has_restart() ? (gm_real)4 : (gm_real)3);
}
HM_TAIL GMValue gmb_hm_restart_item(GMCtx *ctx, int argc, const GMValue *argv) {   /* пункт меню: 0 — не Restart, 1 — доступний, 2 — сірий */
    (void)ctx;
    if (!pause_has_restart() || !argc || gm_round_int(argv[0].r) != 2) return gm_num(0);
    return gm_num(s_restart_room ? (gm_real)1 : (gm_real)2);
}
HM_TAIL GMValue gmb_hm_restart_go(GMCtx *ctx, int argc, const GMValue *argv) {
    int k;
    (void)ctx; (void)argc; (void)argv;
    if (!s_restart_room) return GM_UNDEF;
    for (k = 0; s_stored && k < gm_room_count; k++) stored_free(k);   /* рівень почнеться з даних кімнат */
    gm_dyn_sprites_drop();                                           /* кадр паузи, кров покинутих кімнат */
    gm_goto_room(s_restart_room - 1);
    return GM_UNDEF;
}

/* ====================================================================== */
/* Ініціалізація та кадр (game.rs frame)                                   */
/* ====================================================================== */
/* D-73: режим Updated для GML-накладок (tools/gmlc/updated.py: global.hm_updated) — розкладка PS. Платформа
 * викликає й після зміни gm_pad_layout. Якщо накладок немає (змінна не потрапила в таблицю) — нічого. */
void gm_set_updated_mode(void) {
    int k;
    for (k = GM_GLOBAL_BUILTIN_COUNT; k < GM_GLOBAL_VAR_COUNT; k++)
        if (gm_global_var_names[k] && !strcmp(gm_global_var_names[k], "hm_updated")) {
            gm_gset(k, gm_num(gm_pad_layout == GM_LAYOUT_PS ? (gm_real)1 : (gm_real)0));
            return;
        }
}

unsigned gm_init_seed;
unsigned (*gm_restart_seed_fn)(void);
int gm_reseed_on_restart = 1;

void gm_init(void) {
    s_cur_owner = -1;
    memset(&gm_state, 0, sizeof(gm_state));
    gm_state.room = -1;
    gm_state.pending_room = -1;
    gm_state.game_start = 1;
    gm_state.last_instance_id = first_instance_id();
    /* Раннер GM 7.0 на старті гри (0x5405dc) викликає System.Randomize (0x402c7c): зерно = молодші 32 біти
     * QueryPerformanceCounter (без нього — GetTickCount), тобто щоразу інше (docs/GM7_RUNNER.md, розділ 11).
     * Платформа гри задає gm_init_seed від свого таймера; інструменти лишають 0 (детермінізм, --seed N). */
    gm_state.rand_seed = gm_init_seed;
    globals_init();
    globalvar_init();
    gm_paths_reset();
    gm_set_updated_mode();
    build_events();
    gm_padmap_init();
    load_room(gm_room_order[0]);
}

/* ====================================================================== */
/* Збирання рядків гри (value.c: gm_str_alloc)                             */
/* ====================================================================== */
/* Корені — усе, де значення GML живе між кадрами: змінні й масиви всіх інстансів зі списку (активні,
 * деактивовані, ще не прибрані), глобальні змінні й масиви, ds_list. Викликається лише наприкінці gm_frame:
 * у цей момент жодна подія не виконується, тож тимчасових значень на стеку C немає. Збирання переносить
 * рядки, тому корінь записує повернуту адресу. Нове сховище значень (збережений стан persistent-кімнат,
 * game_save) має додати сюди свої корені; C-код не повинен тримати вказівник на рядок гри між кадрами. */
/* Поріг між збираннями. Виміри (hm_headless, 3000 кадрів): метро — 5 414 рядків на 18 КБ тексту, бій у туторіалі —
 * 1 848 на 37 КБ; разом із заголовками це десятки байтів на кадр, тобто збирання раз на десятки секунд. */
#define GM_STR_GC_BYTES (64ul * 1024ul)
int gm_str_gc_stress;
unsigned long gm_str_gc_runs;
static void strings_collect(void) {
    int k, v;
    GMArrCell *c;
    gm_str_gc_begin();
    for (k = 0; k < s_count; k++) {
        GMValue *vars = s_list[k]->vars;
        for (v = 0; v < USER_VARS; v++) GM_STR_KEEP(vars[v].s);
        for (c = s_list[k]->arrays; c; c = c->next) GM_STR_KEEP(c->v.s);
    }
    for (v = 0; v < GM_GLOBAL_VAR_COUNT; v++) GM_STR_KEEP(s_globals[v].s);
    for (c = s_garrays; c; c = c->next) GM_STR_KEEP(c->v.s);
    gm_ds_keep_strings();
    gm_str_gc_end();
    gm_str_gc_runs++;
}

static void run_alarms(void) {
    int a, k;
    for (a = 0; a < GM_ALARMS; a++) {
        Holder *h = holder_get(GM_EV_ALARM, a, 0);
        if (!h) continue;
        for (k = 0; k < h->n; k++) {
            GMIter it;
            GMInstance *in;
            gm_iter_object(&it, h->objs[k]);
            while ((in = gm_iter_next(&it)) != 0) {
                if (in->alarm[a] >= 0) {
                    in->alarm[a] -= 1;
                    if (in->alarm[a] == 0) run_event_call(GM_EV_ALARM, a, in, in);
                }
            }
        }
    }
}

/* Вхід (заповнює платформа): клавіші та кнопки миші, утримані / натиснуті / відпущені */
unsigned char gm_key_held[256], gm_key_pressed[256], gm_key_released[256];
unsigned char gm_mouse_held[4], gm_mouse_pressed[4], gm_mouse_released[4];

static void run_key_events(int type, const unsigned char *keys) {
    HolderList *l = &s_holders[type];
    int i, k, any = 0;
    for (k = 2; k < 256; k++) any |= keys[k];
    for (i = 0; i < l->n; i++) {
        int sub = l->h[i].sub, fire;
        if (sub == 0) fire = !any;          /* vk_nokey */
        else if (sub == 1) fire = any;      /* vk_anykey */
        else fire = (sub < 256) && keys[sub];
        if (fire) gm_run_object_event(type, sub);
    }
}
static void __attribute__((noinline, noclone)) run_key_events_call(int type, const unsigned char *keys) GM_PIN("run_key_events");
static void run_key_events_call(int type, const unsigned char *keys) { run_key_events(type, keys); }   /* закріплення рішень */

static void run_mouse_events(void) {
    HolderList *l = &s_holders[GM_EV_MOUSE];
    int i;
    for (i = 0; i < l->n; i++) {
        int sub = l->h[i].sub, fire = 0;
        /* глобальні події миші 50..58 (локальні 0..11 потребують перевірки курсора над інстансом — R2) */
        switch (sub) {
        case 50: fire = gm_mouse_held[1]; break;
        case 51: fire = gm_mouse_held[2]; break;
        case 52: fire = gm_mouse_held[3]; break;
        case 53: fire = gm_mouse_pressed[1]; break;
        case 54: fire = gm_mouse_pressed[2]; break;
        case 55: fire = gm_mouse_pressed[3]; break;
        case 56: fire = gm_mouse_released[1]; break;
        case 57: fire = gm_mouse_released[2]; break;
        case 58: fire = gm_mouse_released[3]; break;
        default: break;
        }
        if (fire) run_object_event_body(GM_EV_MOUSE, sub, 1);   /* у цій копії gm_iter_next — викликом */
    }
}

static void run_bound_events(void) {
    Holder *h;
    int k;
    for (h = holder_get(GM_EV_OTHER, 0, 0), k = 0; h && k < h->n; k++) {   /* Outside Room */
        GMIter it;
        GMInstance *in;
        gm_iter_object(&it, h->objs[k]);
        while ((in = gm_iter_next(&it)) != 0) {
            gm_update_bbox(in);
            if (in->bbox_right < 0 || in->bbox_left > gm_state.width || in->bbox_bottom < 0 ||
                in->bbox_top > gm_state.height)
                run_instance_event_pin(GM_EV_OTHER, 0, in, in, 1);   /* тіло gm_run_instance_event */
        }
    }
    /* Intersect Boundary (1) — у HM не використовується; перевіряється в R3 */
}

/* відкат при колізії з твердим: позиція й path_position — попередні (раннер 0x53c313, OpenGMK run_collisions) */
static void roll_back(GMInstance *in) {
    in->x = in->xprevious;
    in->y = in->yprevious;
    gm_bbox_dirty(in);
    in->path_position = in->path_positionprevious < 0 ? (gm_real)0
                      : in->path_positionprevious > 1 ? (gm_real)1 : in->path_positionprevious;
}
/* те саме, з позавбудовним gm_bbox_dirty — друга пара в collide_target (закріплення рішень, див. початок файлу) */
static void roll_back_pin(GMInstance *in) {
    in->x = in->xprevious;
    in->y = in->yprevious;
    bbox_dirty_call(in);
    in->path_position = in->path_positionprevious < 0 ? (gm_real)0
                      : in->path_positionprevious > 1 ? (gm_real)1 : in->path_positionprevious;
}

/* Одна ціль колізії для a: усі живі інстанси target_obj (раннер GM 7.0, OpenGMK game.rs). */
static void collide_target(GMInstance *a, int object, int target_obj) {
    GMIter it2;
    GMInstance *b;
    gm_iter_object(&it2, target_obj);
    while (a->active && (b = gm_iter_next(&it2)) != 0) {
        if (!gm_check_collision(a, b)) continue;
        if (a->solid || b->solid) { roll_back(a); roll_back(b); }
        gm_run_instance_event(GM_EV_COLLISION, target_obj, a, b);
        if (b->active) gm_run_instance_event(GM_EV_COLLISION, object, b, a);
        if (a->solid || b->solid) {
            /* раннер GM 7.0 (0x53c3ab): крок шляху обох (подія кінця тут не викликається),
             * потім x += hspeed обох */
            gm_path_step(a);
            gm_path_step(b);
            apply_speeds(a);
            apply_speeds(b);
            if (a->active && b->active && check_collision_call(a, b)) { roll_back_pin(a); roll_back_pin(b); }
        }
    }
}

/* Непорожні цілі кожного власника колізії (R1.9.6, бій Overdose на консолі: 152 інстанси × 2004 цілі за кадр,
 * з них 1974 — порожні списки, 1.4 % кадру на самому переборі). Індекси в h->objs у тому ж порядку; список
 * дійсний, доки s_nonempty_epoch не змінився (його збільшує кожен перехід списку 0 ↔ непорожній). Порожня ціль
 * у колишньому циклі нічого не робила, тож пропуск рівносильний, поки епоха та сама; якщо подія колізії
 * створила перший інстанс якогось об'єкта, решта цілей цього a — колишнім повним перебором.
 * --opt-off 33554432 — колишній повний перебір (A/B тим самим ELF). */
typedef struct { unsigned epoch; int n; short *ix; } ColNonEmpty;
static ColNonEmpty *s_colne;
static int s_colne_n;

static const ColNonEmpty *col_nonempty(int i, const Holder *h) {
    ColNonEmpty *c;
    int t;
    if (s_colne_n != s_holders[GM_EV_COLLISION].n) {   /* таблиця власників стала після build_events */
        free(s_colne);
        s_colne_n = s_holders[GM_EV_COLLISION].n;
        s_colne = (ColNonEmpty *)calloc((size_t)s_colne_n, sizeof(ColNonEmpty));
        if (!s_colne) { gm_alloc_fail("collision non-empty cache", (unsigned long)s_colne_n * sizeof(ColNonEmpty)); s_colne_n = 0; return 0; }
    }
    c = &s_colne[i];
    if (c->epoch == s_nonempty_epoch && c->ix) return c;
    if (!c->ix && !(c->ix = (short *)malloc((size_t)(h->n ? h->n : 1) * sizeof(short)))) {
        gm_alloc_fail("collision non-empty index", (unsigned long)(h->n ? h->n : 1) * sizeof(short));
        return 0;
    }
    c->n = 0;
    for (t = 0; t < h->n; t++)
        if (s_obj_n[h->objs[t]] > 0) c->ix[c->n++] = (short)t;
    c->epoch = s_nonempty_epoch;
    return c;
}

/* Раннер GM 7.0: список напрямлених пар «власник події → ціль» (0x53bf80), обидва за зростанням індексу; пара є, коли власник
 * має подію колізії з ціллю або її предком (0x4b18c0 — той самий пошук, що find_event). Фаза (0x53c22c) — пара за парою: усі
 * інстанси власника × усі цілі, подія власника, потім цілі. OpenGMK (GM8) групує за меншим індексом пари, тож куля, що в
 * одному кадрі торкнулась ворога objEnemyPatrol (28) і цегляної стіни (64), влучала у ворога; у раннері першою йде стіна.
 * Якщо подію мають обидва, у списку дві пари, і кожна подія виконується двічі, — у грі таких немає (0 з 1313). */
typedef struct { short owner, n; short *t; } ColOwner;
static ColOwner *s_colown HM_BSS_TAIL;
static int s_ncolown HM_BSS_TAIL;
static HM_TAIL void col_pairs_build(void) {
    const HolderList *l = &s_holders[GM_EV_COLLISION];
    unsigned char *hit = (unsigned char *)gm_xcalloc((size_t)gm_object_count * (size_t)gm_object_count / 8 + 1, 1, "collision pairs");
    int i, j, a, b, d, n;
    for (i = 0; i < l->n; i++)
        for (j = 0; j < l->h[i].n; j++)
            for (d = 0; d < 2; d++) {   /* s_holders — ненапрямлені пари: перевірити обидва напрями */
                a = d ? l->h[i].objs[j] : l->h[i].sub;
                b = d ? l->h[i].sub : l->h[i].objs[j];
                if (find_event(a, GM_EV_COLLISION, b, 0)) { n = a * gm_object_count + b; hit[n >> 3] |= (unsigned char)(1u << (n & 7)); }
            }
    s_colown = (ColOwner *)gm_xcalloc((size_t)gm_object_count, sizeof(ColOwner), "collision owners");
    for (a = 0; a < gm_object_count; a++) {
        ColOwner *c = &s_colown[s_ncolown];
        for (b = n = 0; b < gm_object_count; b++) { i = a * gm_object_count + b; n += (hit[i >> 3] >> (i & 7)) & 1; }
        if (!n) continue;
        c->owner = (short)a;
        c->t = (short *)gm_xcalloc((size_t)n, sizeof(short), "collision targets");
        for (b = 0; b < gm_object_count; b++) { i = a * gm_object_count + b; if ((hit[i >> 3] >> (i & 7)) & 1) c->t[c->n++] = (short)b; }
        s_ncolown++;
    }
    free(hit);
}
static HM_TAIL void collide_pair7(GMInstance *a, GMInstance *b, int owner, int target) {
    if (a->solid || b->solid) { roll_back(a); roll_back(b); }
    gm_run_instance_event(GM_EV_COLLISION, target, a, b);
    gm_run_instance_event(GM_EV_COLLISION, owner, b, a);   /* і тоді, коли перша подія знищила b (0x53c395) */
    if (a->solid || b->solid) {   /* 0x53c3ab: крок шляху обох (без події кінця), x += hspeed обох */
        gm_path_step(a);
        gm_path_step(b);
        apply_speeds(a);
        apply_speeds(b);
        if (a->active && b->active && gm_check_collision(a, b)) { roll_back(a); roll_back(b); }
    }
}
static HM_TAIL void run_collisions7(void) {
    int i, k;
    if (!s_obj) return;
    if (!s_colown) col_pairs_build();
    for (i = 0; i < s_ncolown; i++) {
        const ColOwner *c = &s_colown[i];
        if (!s_obj_n[c->owner]) continue;
        for (k = 0; k < c->n; k++) {
            GMIter ia, ib;
            GMInstance *a, *b;
            if (!s_obj_n[c->t[k]]) continue;
            gm_iter_object(&ia, c->owner);
            while ((a = gm_iter_next(&ia)) != 0) {
                gm_iter_object(&ib, c->t[k]);
                while (a->active && (b = gm_iter_next(&ib)) != 0)
                    if (gm_check_collision(a, b)) collide_pair7(a, b, c->owner, c->t[k]);
            }
        }
    }
}

static HM_TAIL void run_collisions(void) {   /* записи вводу до версії 19 */
    HolderList *l = &s_holders[GM_EV_COLLISION];
    int i, t;
    for (i = 0; i < l->n; i++) {
        const Holder *h = &l->h[i];
        int object = h->sub;
        GMIter it1;
        GMInstance *a;
        gm_iter_object(&it1, object);
        while ((a = gm_iter_next(&it1)) != 0) {
            const ColNonEmpty *c = (gm_rt_opt_off & 33554432u) ? 0 : col_nonempty(i, h);
            if (c) {
                unsigned ep = c->epoch;
                int q;
                for (q = 0; q < c->n && a->active; q++) {
                    t = c->ix[q];
                    collide_target(a, object, h->objs[t]);
                    if (s_nonempty_epoch != ep) {   /* з'явився перший інстанс якоїсь цілі — далі повним перебором */
                        for (t++; t < h->n && a->active; t++) collide_target(a, object, h->objs[t]);
                        break;
                    }
                }
            } else {
                for (t = 0; t < h->n && a->active; t++) collide_target(a, object, h->objs[t]);
            }
        }
    }
}

/* фази кадру за версією семантики — позавбудовно: gm_frame закріпленого розміру (hot_funcs.txt) */
static HM_TAIL void collision_phase(void) { if (GM_RUN7) run_collisions7(); else run_collisions(); }
static HM_TAIL void cleanup_step(void) { if (GM_RUN7) cleanup_reorder(); else cleanup_deleted(0); }

/* Для draw.c: малювання кадру (порядок view/фонів/тайлів) живе там */
int gm_has_draw_event(int object) {
    if (s_draw_fn && !(gm_rt_opt_off & 16777216u) && object >= 0 && object < gm_object_count) return s_draw_fn[object] != 0;
    return find_event_body(object, GM_EV_DRAW, 0, 0) != 0;
}
void gm_draw_sort_instances(void) { draw_sort(); }


static void animate(void) {
    GMIter it;
    GMInstance *in;
    gm_iter_draw(&it);
    while ((in = gm_iter_next(&it)) != 0) {
        const GMSpriteDef *sp = spr(in->sprite_index);
        gm_real n = (gm_real)(sp ? sp->frames : 0);
        in->image_index += in->image_speed;
        if (in->image_index >= n) {
            in->image_index -= n;
            run_instance_event_pin(GM_EV_OTHER, 7, in, in, 0);   /* Animation End (тіло gm_run_instance_event) */
        }
    }
}

#define CHECK_SCENE() do { if (gm_state.pending_room != -1) goto scene; } while (0)

/* фази кадру для профілю: PH_NEXT закриває попередню фазу (усього / з них у подіях верхнього рівня) */
#define PH_START(p) int ph_cur = (p); unsigned ph_t = gm_prof_clock ? gm_prof_clock() : 0, ph_e = s_ev_total
#define PH_NEXT(p) do { if (gm_prof_clock) { unsigned t_ = gm_prof_clock(); \
        if (ph_cur < PH_N) { s_ph[ph_cur] += t_ - ph_t; s_ph_ev[ph_cur] += s_ev_total - ph_e; } \
        ph_t = t_; ph_e = s_ev_total; } ph_cur = (p); } while (0)

void gm_frame(void) {
    GMIter it;
    GMInstance *in;
    int k, drawn;
    s_scratch_top = 0;
    gm_state.presented = 0;   /* зміна кімнати до Draw — кадр не малюється й не показується (OpenGMK) */
    gm_state.refresh_pending = 0;
    gm_iter_draw(&it);
    while ((in = gm_iter_next(&it)) != 0) {
        in->xprevious = in->x;
        in->yprevious = in->y;
        in->path_positionprevious = in->path_position;
    }
    PH_START(PH_BEGIN);
    gm_run_object_event(GM_EV_STEP, 1); CHECK_SCENE();       /* Begin Step */
    /* таймлайни: у HM обидва порожні */
    PH_NEXT(PH_ALARM);
    run_alarms(); CHECK_SCENE();
    PH_NEXT(PH_INPUT);
    run_key_events(GM_EV_KEYBOARD, gm_key_held); CHECK_SCENE();
    run_key_events_call(GM_EV_KEYPRESS, gm_key_pressed); CHECK_SCENE();
    run_key_events_call(GM_EV_KEYRELEASE, gm_key_released); CHECK_SCENE();
    run_mouse_events(); CHECK_SCENE();
    PH_NEXT(PH_STEP);
    gm_run_object_event(GM_EV_STEP, 0); CHECK_SCENE();       /* Step */
    PH_NEXT(PH_MOVE);
    /* Рух — один цикл по інстансах, як у раннері GM 7.0 (0x54084d): тертя й гравітація, крок шляху, подія
     * End of Path (Other 8), x += hspeed. В OpenGMK (GM8) — спершу тертя для всіх, потім x += hspeed і шлях. */
    gm_iter_draw(&it);
    while ((in = gm_iter_next(&it)) != 0) {
        process_speed(in);
        if (gm_path_step(in)) run_event_call(GM_EV_OTHER, 8, in, in);
        apply_speeds(in);   /* раннер — і для інстанса, знищеного подією End of Path */
    }
    run_bound_events(); CHECK_SCENE();
    PH_NEXT(PH_COLL);
    collision_phase(); CHECK_SCENE();
    PH_NEXT(PH_END);
    gm_run_object_event(GM_EV_STEP, 2); CHECK_SCENE();       /* End Step */
    cleanup_step();
    PH_NEXT(PH_DRAW);
    drawn = gm_draw_frame();
    for (k = 0; k < 8; k++) {
        gm_state.backgrounds[k].x += gm_state.backgrounds[k].hspeed;
        gm_state.backgrounds[k].y += gm_state.backgrounds[k].vspeed;
    }
    PH_NEXT(PH_ANIM);
    animate();
    /* AnimationEnd теж може змінити кімнату. screen_refresh у Draw цього кадру показав би його й тоді (R1.8.7) */
    gm_state.presented = drawn && (gm_state.pending_room == -1 || gm_state.refresh_pending);
scene:
    PH_NEXT(PH_ROOM);
    memset(gm_key_pressed, 0, sizeof gm_key_pressed);
    memset(gm_key_released, 0, sizeof gm_key_released);
    memset(gm_mouse_pressed, 0, sizeof gm_mouse_pressed);
    memset(gm_mouse_released, 0, sizeof gm_mouse_released);
    gm_state.frame++;
    if (gm_state.pending_room >= 0) load_room(gm_state.pending_room);
    else if (gm_state.pending_room == -3) do_game_restart();
    else if (gm_state.pending_room == -4) do_game_load();
    if (gm_str_gc_stress || gm_str_pending() >= GM_STR_GC_BYTES) strings_collect();
    PH_NEXT(PH_N);
}

/* Налагодження: «ім'я=значення» → global.ім'я. Значення: число, «@кімната» (індекс кімнати) або рядок.
 * Для переходу в кімнату зі станом, який гра задає по дорозі (напр. global.title для rmChapter). */
int gm_debug_gset(const char *spec) {
    char name[64];
    const char *eq = strchr(spec, '=');
    int k;
    size_t n;
    GMValue v;
    if (!eq || (n = (size_t)(eq - spec)) >= sizeof name) return 0;
    memcpy(name, spec, n); name[n] = 0;
    for (k = 0; k < GM_GLOBAL_VAR_COUNT; k++) if (gm_global_var_names[k] && !strcmp(gm_global_var_names[k], name)) break;
    if (k == GM_GLOBAL_VAR_COUNT) return 0;
    if (eq[1] == '@') {
        int r;
        for (r = 0; r < gm_room_count; r++) if (gm_rooms[r].name && !strcmp(gm_rooms[r].name, eq + 2)) break;
        if (r == gm_room_count) return 0;
        v = gm_num((gm_real)r);
    } else {
        char *end;
#ifdef GM_REAL_DOUBLE
        gm_real d = strtod(eq + 1, &end);
#else
        gm_real d = strtof(eq + 1, &end);   /* без double на EE (docs/ARCHITECTURE.md, розділ 4) */
#endif
        if (end != eq + 1 && *end == 0) v = gm_num(d);
        else { v.r = 0; v.s = eq + 1; }
    }
    gm_gset(k, v);
    return 1;
}
