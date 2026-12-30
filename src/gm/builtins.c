/*
 * builtins.c — вбудовані функції GML, що визначають логіку гри (математика, рядки, інстанси,
 * колізії, рух, кімнати, ds_list, ввід). Семантика — за OpenGMK gml/kernel.rs.
 * Малювання, звук, поверхні, файли — окремими модулями (R4/R7); до того — слабкі заглушки
 * з build/game/gm_builtin_stubs.c, які повідомляють про виклик.
 */
#include "rt.h"
#include "alloc_log.h"
#include "hm_tail.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef GM_REAL_DOUBLE
#define R_SIN sin
#define R_COS cos
#define R_SQRT sqrt
#define R_FLOOR floor
#define R_CEIL ceil
#define R_FABS fabs
#else
#define R_SIN sinf
#define R_COS cosf
#define R_SQRT sqrtf
#define R_FLOOR floorf
#define R_CEIL ceilf
#define R_FABS fabsf
#endif

#define BI(name) GMValue gmb_##name(GMCtx *ctx, int argc, const GMValue *argv)
#define UNUSED (void)ctx; (void)argc; (void)argv
#define NUM(k) ((k) < argc ? argv[k].r : (gm_real)0)
#define INT(k) (gm_round_int(NUM(k)))
#define STR(k) (((k) < argc && argv[k].s) ? argv[k].s : "")
#define BOOL(x) gm_num((gm_real)((x) ? 1 : 0))

extern unsigned char gm_key_held[256], gm_key_pressed[256], gm_key_released[256];
extern unsigned char gm_mouse_held[4], gm_mouse_pressed[4], gm_mouse_released[4];

static GMValue mkstr(const char *s, size_t n) {
    char *p;
    GMValue v;
    {   /* рядки рантайму — C-рядки: збирач (gm_str_gc_end) крокує блоком по strlen — довжина не довша за перший \0 */
        const char *z = (const char *)memchr(s, 0, n);
        if (z) n = (size_t)(z - s);
    }
    p = gm_str_alloc(n);
    if (!p) { gm_runtime_error("out of memory"); return GM_UNDEF; }
    memcpy(p, s, n);
    p[n] = 0;
    v.r = 0;
    v.s = p;
    return v;
}

/* string(): ціле — без дробової частини, інакше 2 знаки (OpenGMK value.rs repr). Без %f (PS2). */
const char *gm_value_to_string(GMValue v) {
    char buf[64];
    const char *s;
    if (v.s) return v.s;
    if (v.r == R_FLOOR(v.r) && R_FABS(v.r) < (gm_real)9e15) {
        snprintf(buf, sizeof buf, "%lld", gm_real_to_i64(v.r));
    } else {
        gm_real a = R_FABS(v.r);
        if (a < (gm_real)9e13) {
            long long cents = gm_real_to_i64(gm_round(a * 100));
            snprintf(buf, sizeof buf, "%s%lld.%02lld", (v.r < 0 && cents) ? "-" : "", cents / 100, cents % 100);
        } else if (a < (gm_real)9e18) {
            snprintf(buf, sizeof buf, "%lld", gm_real_to_i64(v.r));
        } else {
            snprintf(buf, sizeof buf, "0");
        }
    }
    s = mkstr(buf, strlen(buf)).s;
    return s ? s : "";
}

/* ---- математика ---- */
BI(random) { UNUSED; return gm_num(gm_random(NUM(0))); }
BI(choose) { UNUSED; if (argc <= 0) return GM_UNDEF; return argv[gm_irandom(argc - 1)]; }
BI(floor) { UNUSED; return gm_num(R_FLOOR(NUM(0))); }
BI(ceil) { UNUSED; return gm_num(R_CEIL(NUM(0))); }
BI(round) { UNUSED; return gm_num(gm_round(NUM(0))); }
BI(abs) { UNUSED; return gm_num(R_FABS(NUM(0))); }
BI(sign) { UNUSED; gm_real x = NUM(0); return gm_num((gm_real)(x > 0 ? 1 : x < 0 ? -1 : 0)); }   /* раннер 0x42c7c8: точно, без допуску */
BI(frac) { UNUSED; gm_real x = NUM(0); return gm_num(x - (x < 0 ? R_CEIL(x) : R_FLOOR(x))); }
BI(sqrt) { UNUSED; return gm_num(R_SQRT(NUM(0))); }
BI(sqr) { UNUSED; return gm_num(NUM(0) * NUM(0)); }
BI(sin) { UNUSED; return gm_num(R_SIN(NUM(0))); }
static inline gm_real fudge7(gm_real v) { return __builtin_expect(GM_RUN7, 1) ? gmn_fudge(v) : v; }
BI(lengthdir_x) { UNUSED; return gm_num(fudge7(gm_dir_cos(NUM(1)) * NUM(0))); }
BI(lengthdir_y) { UNUSED; return gm_num(fudge7(gm_dir_sin(NUM(1)) * -NUM(0))); }
BI(point_direction) { UNUSED; return gm_num(gm_point_direction(NUM(0), NUM(1), NUM(2), NUM(3))); }
BI(point_distance) {
    gm_real dx = NUM(2) - NUM(0), dy = NUM(3) - NUM(1);
    UNUSED;
    return gm_num(R_SQRT(dx * dx + dy * dy));
}

/* Типізовані входи (gm_typed.h) */
gm_real gmn_abs(gm_real x) { return R_FABS(x); }
gm_real gmn_floor(gm_real x) {   /* floorf на EE програмна; для |x| < 2^23 (і x ≠ ±0 — знак нуля) ціле з поправкою — те саме */
    if (x > (gm_real)-8388608 && x < (gm_real)8388608 && x != 0) {
        int i = (int)x;
        gm_real f = (gm_real)i;
        return x < f ? (gm_real)(i - 1) : f;
    }
    return R_FLOOR(x);
}
#ifdef GM_REAL_DOUBLE
gm_real gmn_lengthdir_x(gm_real len, gm_real dir) { return fudge7(gmn_mulf(len, gm_dir_cos(dir))); }
#else
static HM_TAIL gm_real lengthdir_x_miss(gm_real len, gm_real dir) { return fudge7(gmn_mulf(len, gm_dir_cos(dir))); }
gm_real gmn_lengthdir_x(gm_real len, gm_real dir) {   /* cos — з таблиці (runtime.c: gm_dcos) */
    union { gm_real f; unsigned u; } b;
    const GMDirCos *e;
    b.f = dir;
    e = &gm_dcos[GM_DCOS_SLOT(b.u)];
    if (__builtin_expect(e->key != b.u, 0)) return lengthdir_x_miss(len, dir);
    return fudge7(gmn_mulf(len, e->val));
}
#endif
gm_real gmn_lengthdir_y(gm_real len, gm_real dir) { return fudge7(-gmn_mulf(len, gm_dir_sin(dir))); }
gm_real gmn_point_distance(gm_real x1, gm_real y1, gm_real x2, gm_real y2) {
    gm_real dx = gmn_sub(x2, x1), dy = gmn_sub(y2, y1);
    gm_real xx = gmn_mulf(dx, dx), yy = gmn_mulf(dy, dy);
    return R_SQRT(gmn_add(yy, xx));
}

/* ---- рядки ---- */
BI(string) { UNUSED; GMValue v; v.r = 0; v.s = gm_value_to_string(argc ? argv[0] : GM_UNDEF); return v; }
BI(is_real) { UNUSED; return BOOL(argc && !argv[0].s); }
BI(real) {
    const char *s;
    gm_real r = 0, scale = 1;
    int neg = 0, frac = 0;
    UNUSED;
    if (!argc || !argv[0].s) return argc ? argv[0] : GM_UNDEF;
    s = argv[0].s;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-' || *s == '+') neg = (*s++ == '-');
    for (; *s; s++) {   /* власний розбір без strtod (double) */
        if (*s == '.') { if (frac) break; frac = 1; continue; }
        if (*s < '0' || *s > '9') break;
        if (frac) { scale /= 10; r += (gm_real)(*s - '0') * scale; }
        else r = r * 10 + (gm_real)(*s - '0');
    }
    return gm_num(neg ? -r : r);
}
BI(ord) { UNUSED; return gm_num((gm_real)(unsigned char)STR(0)[0]); }
BI(chr) { char c = (char)INT(0); UNUSED; return mkstr(&c, 1); }
BI(string_length) { UNUSED; return gm_num((gm_real)strlen(STR(0))); }
BI(string_copy) {   /* string_copy(str, index(1-based), count) */
    const char *s = STR(0);
    int len = (int)strlen(s), idx = INT(1), cnt = INT(2);
    UNUSED;
    if (idx < 1) idx = 1;
    if (idx > len || cnt <= 0) return mkstr("", 0);
    if (cnt > len - (idx - 1)) cnt = len - (idx - 1);   /* без переповнення idx - 1 + cnt при великому cnt */
    return mkstr(s + idx - 1, (size_t)cnt);
}
BI(string_upper) {
    GMValue v = mkstr(STR(0), strlen(STR(0)));
    char *p;
    UNUSED;
    if (!v.s) return GM_UNDEF;
    for (p = (char *)v.s; *p; p++) if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 32);
    return v;
}
BI(string_lower) {
    GMValue v = mkstr(STR(0), strlen(STR(0)));
    char *p;
    UNUSED;
    if (!v.s) return GM_UNDEF;
    for (p = (char *)v.s; *p; p++) if (*p >= 'A' && *p <= 'Z') *p = (char)(*p + 32);
    return v;
}
BI(string_count) {
    const char *sub = STR(0), *s = STR(1), *p;
    int n = 0;
    size_t ls = strlen(sub);
    UNUSED;
    if (!ls) return gm_num(0);
    for (p = strstr(s, sub); p; p = strstr(p + ls, sub)) n++;
    return gm_num((gm_real)n);
}
BI(string_replace) {   /* лише перше входження */
    const char *s = STR(0), *sub = STR(1), *nw = STR(2), *p;
    size_t ls = strlen(sub), ln = strlen(nw), lsrc = strlen(s);
    char *out;
    GMValue v;
    UNUSED;
    p = ls ? strstr(s, sub) : 0;
    if (!p) return mkstr(s, lsrc);
    out = gm_str_alloc(lsrc - ls + ln);
    if (!out) { gm_runtime_error("out of memory"); return GM_UNDEF; }
    memcpy(out, s, (size_t)(p - s));
    memcpy(out + (p - s), nw, ln);
    strcpy(out + (p - s) + ln, p + ls);
    v.r = 0;
    v.s = out;
    return v;
}
BI(string_digits) {
    const char *s = STR(0), *p;
    size_t n = 0;
    char *o;
    GMValue v;
    UNUSED;
    /* точна довжина до виділення: StrBlk не можна обрізати на місці (gm_str_gc_end крокує по strlen при OOM) */
    for (p = s; *p; p++) if (*p >= '0' && *p <= '9') n++;
    o = gm_str_alloc(n);
    if (!o) { gm_runtime_error("out of memory"); return GM_UNDEF; }
    v.r = 0;
    v.s = o;
    for (p = s; *p; p++) if (*p >= '0' && *p <= '9') *o++ = *p;
    *o = 0;
    return v;
}

/* ---- інстанси ---- */
BI(instance_create) {
    GMInstance *in;
    UNUSED;
    in = gm_instance_create(NUM(0), NUM(1), INT(2));
    return gm_num((gm_real)(in ? in->id : GM_NOONE));
}
BI(instance_destroy) { UNUSED; gm_instance_destroy(ctx->self); return GM_UNDEF; }
static int count_identity(GMCtx *ctx, int o) {
    GMIter it;
    int n = 0;
    if (o == GM_SELF) return ctx->self && ctx->self->active;
    if (o == GM_OTHER) return ctx->other && ctx->other->active;
    if (o >= 100000) return gm_instance_by_id(o) != 0;
    if (o == GM_ALL) gm_iter_draw(&it);
    else if (o >= 0) gm_iter_identity(&it, o);
    else return 0;
    while (gm_iter_next(&it)) n++;
    return n;
}
BI(instance_exists) {
    int o = INT(0);
    UNUSED;
    if (o >= 100000) return BOOL(gm_instance_by_id(o) != 0);
    return BOOL(count_identity(ctx, o) != 0);
}
BI(instance_number) { UNUSED; return gm_num((gm_real)count_identity(ctx, INT(0))); }
BI(instance_find) {
    GMIter it;
    GMInstance *in;
    int o = INT(0), n = INT(1);
    UNUSED;
    if (o >= 100000) { in = gm_instance_by_id(o); return gm_num((gm_real)(in && n == 0 ? in->id : GM_NOONE)); }
    if (o == GM_ALL) gm_iter_draw(&it);
    else if (o >= 0) gm_iter_identity(&it, o);
    else return gm_num(GM_NOONE);
    while ((in = gm_iter_next(&it)) != 0) if (n-- == 0) return gm_num((gm_real)in->id);
    return gm_num(GM_NOONE);
}
BI(instance_nearest) {
    GMIter it;
    GMInstance *in, *best = 0;
    gm_real x = NUM(0), y = NUM(1), maxd = 0;
    int o = INT(2);
    UNUSED;
    if (o >= 100000) { in = gm_instance_by_id(o); return gm_num((gm_real)(in ? in->id : GM_NOONE)); }
    if (o == GM_ALL) gm_iter_draw(&it);
    else if (o >= 0) gm_iter_identity(&it, o);
    else return gm_num(GM_NOONE);
    while ((in = gm_iter_next(&it)) != 0) {
        gm_real dx = in->x - x, dy = in->y - y, d = dx * dx + dy * dy;
        if (!best || d < maxd) { maxd = d; best = in; }
    }
    return gm_num((gm_real)(best ? best->id : GM_NOONE));
}
BI(instance_deactivate_all) { UNUSED; gm_deactivate_all((argc && gm_truthy(argv[0])) ? ctx->self : 0); return GM_UNDEF; }
BI(instance_activate_all) { UNUSED; gm_activate_all(); return GM_UNDEF; }
BI(instance_deactivate_object) { UNUSED; gm_deactivate_object(INT(0), 0, 1); return GM_UNDEF; }
BI(object_get_parent) { UNUSED; int o = INT(0); return gm_num((gm_real)((o >= 0 && o < gm_object_count) ? gm_objects[o].parent : -1)); }

/* ---- колізії та рух (kernel.rs place_free, place_meeting, move_contact_*) ---- */

/* Перевірка в точці (x, y): bbox позначається застарілим лише коли позиція справді змінюється. Усі записи
 * x/y/спрайта/маски/масштабу/кута ставлять bbox_stale (runtime.c), тож валідний bbox у тій самій позиції —
 * точний; раніше він перераховувався на кожен виклик (scrCollisionLineExt: три place_meeting на крок). */
BI(place_free) {
    GMInstance *s = ctx->self;
    gm_real ox = s->x, oy = s->y, nx = NUM(0), ny = NUM(1);
    int free_, moved = (nx != ox || ny != oy);
    UNUSED;
    s->x = nx; s->y = ny; if (moved) gm_bbox_dirty(s);
    free_ = gm_collision_solid(s) == 0;
    s->x = ox; s->y = oy; if (moved) gm_bbox_dirty(s);
    return BOOL(free_);
}
BI(place_meeting) {
    GMInstance *s = ctx->self;
    gm_real ox = s->x, oy = s->y, nx = NUM(0), ny = NUM(1);
    int o = INT(2), hit, moved = (nx != ox || ny != oy);
    UNUSED;
    s->x = nx; s->y = ny; if (moved) gm_bbox_dirty(s);
    if (o == GM_SELF) hit = 0;
    else if (o == GM_OTHER) hit = (ctx->other && ctx->other->active && !ctx->other->inactive) ? gm_check_collision(s, ctx->other) : 0;
    else hit = gm_any_collision(s, o);   /* булевий результат: порядок перегляду не важливий */
    s->x = ox; s->y = oy; if (moved) gm_bbox_dirty(s);
    return BOOL(hit);
}
static void move_contact(GMCtx *ctx, gm_real dir, gm_real maxd, int solid_only) {
    GMInstance *s = ctx->self;
    int n = maxd > 0 ? gm_round_int(maxd) : 1000, k;
    gm_real sx = R_COS(gm_deg2rad(dir)), sy = -R_SIN(gm_deg2rad(dir));
    GMInstance *(*hit)(GMInstance *) = solid_only ? gm_collision_solid : gm_collision_any;
    if (hit(s)) return;
    for (k = 0; k < n; k++) {
        gm_real ox = s->x, oy = s->y;
        s->x += sx; s->y += sy; gm_bbox_dirty(s);
        if (hit(s)) { s->x = ox; s->y = oy; gm_bbox_dirty(s); break; }
    }
}
BI(move_contact_solid) { UNUSED; move_contact(ctx, NUM(0), NUM(1), 1); return GM_UNDEF; }
BI(move_contact_all) { UNUSED; move_contact(ctx, NUM(0), NUM(1), 0); return GM_UNDEF; }
BI(move_outside_solid) {
    GMInstance *s = ctx->self;
    int n = NUM(1) > 0 ? INT(1) : 1000, k;
    gm_real sx = R_COS(gm_deg2rad(NUM(0))), sy = -R_SIN(gm_deg2rad(NUM(0)));
    UNUSED;
    for (k = 0; k < n && gm_collision_solid(s); k++) { s->x += sx; s->y += sy; gm_bbox_dirty(s); }
    return GM_UNDEF;
}
/* move_bounce_all / move_bounce_solid (раннер GM 7.0 0x55c614 / 0x55c5ec → 0x4d8288; docs/GM7_RUNNER.md, розділ 8).
 * «Зайнято» — place_empty (0x4d7cb8, будь-який інстанс) або place_free (0x4d7d48, лише тверді) у точці. Режим
 * advanced (аргумент >= 0.5) у грі не використовується — повідомлення замість вигадування. */
static int occupied_at(GMInstance *s, gm_real x, gm_real y, int all) {
    gm_real ox = s->x, oy = s->y;
    int hit, moved = (x != ox || y != oy);
    s->x = x; s->y = y; if (moved) gm_bbox_dirty(s);
    hit = (all ? gm_collision_any(s) : gm_collision_solid(s)) != 0;
    s->x = ox; s->y = oy; if (moved) gm_bbox_dirty(s);
    return hit;
}
static void move_bounce(GMCtx *ctx, int argc, const GMValue *argv, int all) {
    GMInstance *s = ctx->self;
    int xb, yb, d;
    if (!s) return;
    if (NUM(0) >= (gm_real)0.5) { gm_runtime_error("move_bounce: advanced mode is not implemented"); return; }
    if (occupied_at(s, s->x, s->y, all)) {   /* у зайнятій позиції — назад у попередню */
        if (s->x != s->xprevious || s->y != s->yprevious) { s->x = s->xprevious; s->y = s->yprevious; gm_bbox_dirty(s); }
    }
    xb = occupied_at(s, s->x + s->hspeed, s->y, all);
    yb = occupied_at(s, s->x, s->y + s->vspeed, all);
    d = occupied_at(s, s->x + s->hspeed, s->y + s->vspeed, all);
    if ((xb && yb) || (!xb && !yb && d)) { gm_set_hspeed(s, -s->hspeed); gm_set_vspeed(s, -s->vspeed); }
    else if (xb) gm_set_hspeed(s, -s->hspeed);
    else if (yb) gm_set_vspeed(s, -s->vspeed);
}
BI(move_bounce_all) { move_bounce(ctx, argc, argv, 1); return GM_UNDEF; }
BI(move_bounce_solid) { move_bounce(ctx, argc, argv, 0); return GM_UNDEF; }

/* collision_line(x1, y1, x2, y2, obj, prec, notme) — раннер 0x55d6b0 → 0x4d72d8: перший інстанс (all / об'єкт з
 * нащадками / id), що перетинає відрізок; без себе при notme. Результат — id або noone (−4). */
typedef struct { GMInstance *self; int notme, prec; gm_real x1, y1, x2, y2; } LineUd;
static int pred_line(GMInstance *t, void *u) {
    LineUd *l = (LineUd *)u;
    if (l->notme && t == l->self) return 0;
    return gm_check_collision_line(t, l->x1, l->y1, l->x2, l->y2, l->prec);
}
BI(collision_line) {
    LineUd l;
    GMInstance *t;
    l.self = ctx->self;
    l.x1 = NUM(0); l.y1 = NUM(1); l.x2 = NUM(2); l.y2 = NUM(3);
    l.prec = NUM(5) >= (gm_real)0.5;
    l.notme = NUM(6) >= (gm_real)0.5;
    t = gm_find_instance_with(ctx, INT(4), pred_line, &l);
    return gm_num((gm_real)(t ? t->id : GM_NOONE));
}

BI(motion_add) {
    GMInstance *s = ctx->self;
    gm_real d = gm_deg2rad(NUM(0)), sp = NUM(1);
    UNUSED;
    gm_set_hvspeed(s, s->hspeed + R_COS(d) * sp, s->vspeed - R_SIN(d) * sp);
    return GM_UNDEF;
}

/* ---- події ---- */
BI(event_perform) { UNUSED; gm_event_perform(ctx, INT(0), INT(1)); return GM_UNDEF; }
BI(event_inherited) { UNUSED; gm_event_inherited(ctx); return GM_UNDEF; }

/* ---- кімнати ---- */
static int order_pos(int room) {
    int k;
    for (k = 0; k < gm_room_order_count; k++) if (gm_room_order[k] == room) return k;
    return -1;
}
BI(room_goto) { UNUSED; gm_goto_room(INT(0)); return GM_UNDEF; }
BI(room_goto_next) {
    int p = order_pos(gm_state.room);
    UNUSED;
    if (p >= 0 && p + 1 < gm_room_order_count) gm_goto_room(gm_room_order[p + 1]);
    else gm_runtime_error("room_goto_next: no next room");
    return GM_UNDEF;
}
BI(room_restart) { UNUSED; gm_goto_room(gm_state.room); return GM_UNDEF; }
BI(room_next) { int p = order_pos(INT(0)); UNUSED; return gm_num((gm_real)((p >= 0 && p + 1 < gm_room_order_count) ? gm_room_order[p + 1] : -1)); }
BI(room_previous) { int p = order_pos(INT(0)); UNUSED; return gm_num((gm_real)(p > 0 ? gm_room_order[p - 1] : -1)); }
BI(room_exists) { int r = INT(0); UNUSED; return BOOL(r >= 0 && r < gm_room_count && gm_rooms[r].name); }
BI(room_get_name) { int r = INT(0); UNUSED; return (r >= 0 && r < gm_room_count && gm_rooms[r].name) ? mkstr(gm_rooms[r].name, strlen(gm_rooms[r].name)) : mkstr("", 0); }
BI(game_end) { UNUSED; gm_state.pending_room = -2; return GM_UNDEF; }
/* sleep(ms) — раннер GM 7.0 0x55e590 → 0x49c650 (docs/GM7_RUNNER.md, розділ 10): мкс = ms · 1000.0, ціле за
 * fistp (округлення FPU до найближчого парного, як gm_round); ≤ 0 — повернення. Очікування — платформа
 * (gm_sleep_hook); у раннері — WaitForSingleObject на (мкс − 1000) / 1000 мс від 2000 мкс, далі цикл
 * Application.ProcessMessages до кінця за QueryPerformanceCounter. Обробку повідомлень вікна (клавіатура)
 * під час sleep не моделюємо: ввід платформи читається раз на кадр. */
unsigned long gm_sleep_us_total;
void (*gm_sleep_hook)(long us);
BI(sleep) {
    gm_real us = gm_round(NUM(0) * 1000);
    long u;
    UNUSED;
    if (!(us > 0)) return GM_UNDEF;
    u = us >= (gm_real)2000000000 ? 2000000000L : (long)us;
    gm_sleep_us_total += (unsigned long)u;
    if (gm_sleep_hook) gm_sleep_hook(u);
    return GM_UNDEF;
}
BI(game_restart) { UNUSED; gm_state.pending_room = -3; return GM_UNDEF; }
/* game_save / game_load — знімок стану в VFS у пам'яті (runtime.c: gm_game_save; раннер GM 7.0 0x55e518 / 0x55e4f4) */
BI(game_save) { UNUSED; gm_game_save(STR(0)); return GM_UNDEF; }
BI(game_load) { UNUSED; gm_game_load(STR(0)); return GM_UNDEF; }
BI(room_set_persistent) { UNUSED; gm_room_set_persistent(INT(0), NUM(1) >= (gm_real)0.5); return GM_UNDEF; }

/* ---- спрайти (метадані) ---- */
static const GMSpriteDef *sp_arg(int s) { return (s >= 0 && s < gm_sprite_count && gm_sprites[s].name) ? &gm_sprites[s] : 0; }
BI(sprite_get_number) { int id = INT(0); const GMSpriteDef *s = sp_arg(id); UNUSED; return gm_num((gm_real)(s ? s->frames : gm_dyn_sprite_exists(id) ? 1 : 0)); }
BI(sprite_get_width) { int id = INT(0), w = 0; const GMSpriteDef *s = sp_arg(id); UNUSED; return gm_num((gm_real)(s ? s->width : (gm_dyn_sprite_size(id, &w, 0) ? w : 0))); }
BI(sprite_get_height) { int id = INT(0), h = 0; const GMSpriteDef *s = sp_arg(id); UNUSED; return gm_num((gm_real)(s ? s->height : (gm_dyn_sprite_size(id, 0, &h) ? h : 0))); }
BI(sprite_exists) { UNUSED; return BOOL(sp_arg(INT(0)) != 0 || gm_dyn_sprite_exists(INT(0))); }
BI(sprite_get_name) { const GMSpriteDef *s = sp_arg(INT(0)); UNUSED; return s ? mkstr(s->name, strlen(s->name)) : mkstr("", 0); }

/* ---- змінні за іменем ---- */
BI(variable_global_exists) {
    int k;
    UNUSED;
    for (k = 0; k < GM_GLOBAL_VAR_COUNT; k++)
        if (strcmp(gm_global_var_names[k], STR(0)) == 0) return BOOL(gm_global_is_set(k));
    return BOOL(0);
}
BI(variable_local_exists) {
    int k;
    UNUSED;
    for (k = 0; k < GM_INST_VAR_COUNT; k++)
        if (strcmp(gm_inst_var_names[k], STR(0)) == 0)
            return BOOL(k < GM_INST_BUILTIN_COUNT || !GM_IS_UNSET(ctx->self->vars[k - GM_INST_BUILTIN_COUNT]));
    return BOOL(0);
}

/* ---- ds_list ---- */
typedef struct { GMValue *v; int n, cap, used; } DsList;
static DsList *s_lists;
static int s_nlists;
void gm_ds_keep_strings(void) {   /* корені збирача рядків: значення всіх списків */
    int k, i;
    for (k = 0; k < s_nlists; k++)
        if (s_lists[k].used)
            for (i = 0; i < s_lists[k].n; i++)
                GM_STR_KEEP(s_lists[k].v[i].s);
}
static DsList *dsl(int id) {
    if (id < 0 || id >= s_nlists || !s_lists[id].used) { gm_runtime_error("ds_list: list does not exist"); return 0; }
    return &s_lists[id];
}
BI(ds_list_create) {
    int k;
    UNUSED;
    for (k = 0; k < s_nlists; k++) if (!s_lists[k].used) break;
    if (k == s_nlists) {
        s_lists = (DsList *)gm_xrealloc(s_lists, sizeof(DsList) * (size_t)(s_nlists + 1), "ds_list table");
        s_nlists++;
    }
    memset(&s_lists[k], 0, sizeof(DsList));
    s_lists[k].used = 1;
    return gm_num((gm_real)k);
}
BI(ds_list_destroy) { DsList *l = dsl(INT(0)); UNUSED; if (l) { free(l->v); memset(l, 0, sizeof *l); } return GM_UNDEF; }
BI(ds_list_clear) { DsList *l = dsl(INT(0)); UNUSED; if (l) l->n = 0; return GM_UNDEF; }
BI(ds_list_size) { DsList *l = dsl(INT(0)); UNUSED; return gm_num((gm_real)(l ? l->n : 0)); }
BI(ds_list_add) {
    DsList *l = dsl(INT(0));
    int k;
    UNUSED;
    if (!l) return GM_UNDEF;
    for (k = 1; k < argc; k++) {
        if (l->n == l->cap) {   /* без пам'яті: решта значень не додається (раніше — розіменування NULL) */
            int nc = l->cap ? l->cap * 2 : 8;
            GMValue *nv = (GMValue *)realloc(l->v, sizeof(GMValue) * (size_t)nc);
            if (!nv) { gm_alloc_fail("ds_list_add", (unsigned long)nc * sizeof(GMValue)); return GM_UNDEF; }
            l->v = nv;
            l->cap = nc;
        }
        l->v[l->n++] = argv[k];
    }
    return GM_UNDEF;
}
BI(ds_list_find_value) {
    DsList *l = dsl(INT(0));
    int p = INT(1);
    UNUSED;
    if (!l || p < 0 || p >= l->n) return GM_UNDEF;
    return l->v[p];
}
BI(ds_list_delete) {
    DsList *l = dsl(INT(0));
    int p = INT(1);
    UNUSED;
    if (!l || p < 0 || p >= l->n) return GM_UNDEF;
    memmove(&l->v[p], &l->v[p + 1], sizeof(GMValue) * (size_t)(l->n - p - 1));
    l->n--;
    return GM_UNDEF;
}
/* ds_list_sort — OpenGMK kernel.rs: стабільне sort_by з ds::cmp (gml/ds.rs): дійсні в межах ds_precision
 * (типово 0.00000001, game.rs: ds_precision; ds_set_precision гра не викликає) — рівні; дійсне < рядок; рядки — побайтово.
 * Спадання — cmp(y, x), теж стабільно. Сортування вставками: стабільне на всіх платформах (qsort newlib на
 * PS2 — ні, як у D-75), списки гри короткі. Раннер (0x576560) — те саме сортування вставками; за спаданням він міняє місцями й
 * рівних, але в грі всі чотири сортування — за зростанням. */
#ifdef GM_REAL_DOUBLE
#define DS_PRECISION ((gm_real)1e-8)
#else
#define DS_PRECISION ((gm_real)1e-8f)
#endif
static int ds_cmp(GMValue x, GMValue y) {
    if (!x.s && !y.s) {
        gm_real d = x.r - y.r;
        if (R_FABS(d) <= DS_PRECISION) return 0;
        return x.r < y.r ? -1 : 1;
    }
    if (x.s && y.s) { int c = strcmp(x.s, y.s); return c < 0 ? -1 : c > 0 ? 1 : 0; }
    return x.s ? 1 : -1;
}
BI(ds_list_sort) {
    DsList *l = dsl(INT(0));
    int asc = (argc < 2) || gm_truthy(argv[1]), i, j;
    UNUSED;
    if (!l) return GM_UNDEF;
    for (i = 1; i < l->n; i++) {
        GMValue v = l->v[i];
        for (j = i; j > 0 && (asc ? ds_cmp(l->v[j - 1], v) : ds_cmp(v, l->v[j - 1])) > 0; j--) l->v[j] = l->v[j - 1];
        l->v[j] = v;
    }
    return GM_UNDEF;
}
BI(ds_list_shuffle) {
    /* Раннер (0x57663c): 8 · len разів — два індекси Random(len) (спершу перший, потім другий) і обмін, тобто 16 · len звернень
     * до генератора. OpenGMK (GM8) і записи вводу до версії 19 — len − 1 обмінів. */
    DsList *l = dsl(INT(0));
    int k, n;
    UNUSED;
    if (!l) return GM_UNDEF;
    n = GM_RUN7 ? l->n * 8 : l->n - 1;
    for (k = 0; k < n; k++) {
        int a = gm_irandom(l->n - 1);
        int b = gm_irandom(l->n - 1);
        GMValue t = l->v[a]; l->v[a] = l->v[b]; l->v[b] = t;
    }
    return GM_UNDEF;
}

/* ---- ввід ---- */
BI(keyboard_check) { int k = INT(0); UNUSED; return BOOL(k >= 0 && k < 256 && gm_key_held[k]); }
BI(keyboard_check_direct) { int k = INT(0); UNUSED; return BOOL(k >= 0 && k < 256 && gm_key_held[k]); }
BI(keyboard_check_pressed) { int k = INT(0); UNUSED; return BOOL(k >= 0 && k < 256 && gm_key_pressed[k]); }
BI(mouse_check_button) { int b = INT(0); UNUSED; return BOOL(b >= 1 && b <= 3 && gm_mouse_held[b]); }
BI(mouse_check_button_pressed) { int b = INT(0); UNUSED; return BOOL(b >= 1 && b <= 3 && gm_mouse_pressed[b]); }

/* ---- діагностичні ---- */
BI(show_error) { UNUSED; gm_runtime_error(STR(0)); return GM_UNDEF; }
BI(show_message) { UNUSED; fprintf(stderr, "[gm] show_message: %s\n", gm_value_to_string(argc ? argv[0] : GM_UNDEF)); return GM_UNDEF; }
