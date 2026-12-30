/*
 * paths.c — вбудовані функції шляхів і mp_grid та рух інстанса за шляхом. Ядро (модель шляху, крок, сітка,
 * пошук) — path_core.c; тут — аргументи GML, інстанси й зв'язок із рантаймом. Семантика — раннер GM 7.0
 * (docs/GM7_RUNNER.md, розділи 3, 4, 7); адреси обгорток — у коментарях.
 * Функції, яких гра не викликає (path_delete, mp_grid_destroy, …), не реалізовано.
 */
#include "rt.h"
#include "path_core.h"

#define BI(name) GMValue gmb_##name(GMCtx *ctx, int argc, const GMValue *argv)
#define NUM(k) ((k) < argc ? argv[k].r : (gm_real)0)
#define INT(k) (gm_round_int(NUM(k)))   /* Round раннера (0x402d24) — банківське */
#define HALF(k) (NUM(k) >= (gm_real)0.5)   /* логічний аргумент раннера: >= 0.5 */

static void path_err(const char *msg) { gm_runtime_error(msg); }

void gm_paths_reset(void) {
    gm_path_error_hook = path_err;
    gm_paths_init(gm_path_slots);
}

/* ---- шляхи ---- */
BI(path_add) { (void)ctx; (void)argc; (void)argv; return gm_num((gm_real)gm_path_add()); }   /* 0x56f7fc */
BI(path_exists) { (void)ctx; return gm_num((gm_real)(gm_path_get(INT(0)) != 0)); }         /* 0x56f314 */
BI(path_get_length) {                                                                         /* 0x56f3ac */
    GMPath *p = gm_path_get(INT(0));
    (void)ctx;
    return gm_num(p ? p->length : (gm_real)-1);
}
BI(path_set_kind) { GMPath *p = gm_path_get(INT(0)); (void)ctx; if (p) gm_path_set_kind(p, INT(1)); return GM_UNDEF; }
BI(path_set_closed) { GMPath *p = gm_path_get(INT(0)); (void)ctx; if (p) gm_path_set_closed(p, HALF(1)); return GM_UNDEF; }
BI(path_set_precision) {
    GMPath *p = gm_path_get(INT(0));
    (void)ctx;
    if (p) gm_path_set_precision(p, INT(1));
    return GM_UNDEF;
}

/* Спільна функція раннера для path_start / path_end (0x4ad8ec): path_index = шлях; якщо < 0 — більше нічого;
 * неіснуючий шлях або довжина не > 0 — path_index = −1; scale < 0 — path_index = −1 (після запису speed і
 * позиції). Абсолютний режим переносить інстанс у точку початку (кінця при speed < 0). */
static void inst_path_start(GMInstance *in, int path, gm_real speed, int endaction, gm_real orientation,
                            gm_real scale, int absolute) {
    GMPath *p;
    in->path_index = (gm_real)path;
    if (path < 0) return;
    p = gm_path_get(path);
    if (!p || !(p->length > 0)) { in->path_index = -1; return; }
    in->path_speed = speed;
    in->path_position = speed < 0 ? (gm_real)1 : (gm_real)0;
    in->path_positionprevious = in->path_position;
    in->path_scale = scale;
    if (!(scale >= 0)) { in->path_index = -1; return; }
    in->path_orientation = orientation;
    in->path_endaction = (gm_real)endaction;
    if (absolute) {
        GMPathPoint pt = gm_path_point_at(p, speed < 0 ? (gm_real)1 : (gm_real)0);
        if (in->x != pt.x || in->y != pt.y) { in->x = pt.x; in->y = pt.y; gm_bbox_dirty(in); }   /* 0x4ad740 */
    }
    in->path_xstart = in->x;
    in->path_ystart = in->y;
}

/* path_start(path, speed, endaction, absolute) — 0x55cbb0: orientation 0, scale 1 */
BI(path_start) {
    if (!ctx->self) return GM_UNDEF;
    inst_path_start(ctx->self, INT(0), NUM(1), INT(2), 0, 1, HALF(3));
    return GM_UNDEF;
}
/* path_end() — 0x55cc00: та сама функція з шляхом −1 (змінює лише path_index) */
BI(path_end) {
    (void)argc; (void)argv;
    if (ctx->self) inst_path_start(ctx->self, -1, 0, 0, 0, 1, 0);
    return GM_UNDEF;
}

/* Крок шляху інстанса в циклі руху (раннер 0x540866 → 0x4ada80). Нова позиція записується, як у раннері:
 * hspeed = nx − x, vspeed = ny − y (сетери з перерахунком direction / speed, лише при зміні), speed = 0
 * (лише при зміні), x, y = nx, ny. Повертає 1, якщо шлях закінчився (подія End of Path). */
int gm_path_step(GMInstance *in) {
    GMPathMotion m;
    gm_real nx, ny;
    int r;
    if (in->path_index < 0) return 0;
    m.index = gm_round_int(in->path_index);
    m.position = in->path_position;
    m.speed = in->path_speed;
    m.scale = in->path_scale;
    m.orientation = in->path_orientation;
    m.endaction = gm_round_int(in->path_endaction);
    m.xstart = in->path_xstart;
    m.ystart = in->path_ystart;
    r = gm_path_motion_step(&m, &nx, &ny);
    if (!r) return 0;
    in->path_index = (gm_real)m.index;
    in->path_position = m.position;
    in->path_speed = m.speed;
    in->path_xstart = m.xstart;
    in->path_ystart = m.ystart;
    gm_set_hspeed(in, nx - in->x);
    gm_set_vspeed(in, ny - in->y);
    if (in->speed != 0) gm_set_speed(in, 0);
    if (in->x != nx || in->y != ny) { in->x = nx; in->y = ny; gm_bbox_dirty(in); }
    return (r & GM_PATH_END) != 0;
}

/* ---- сітка ---- */
/* mp_grid_create(left, top, hcells, vcells, cellwidth, cellheight) — 0x55d09c: усі аргументи Round */
BI(mp_grid_create) {
    (void)ctx;
    return gm_num((gm_real)gm_grid_create(INT(0), INT(1), INT(2), INT(3), INT(4), INT(5)));
}

typedef struct { GMInstance *in; } RectUd;
static int rect_hit(void *ud, int x1, int y1, int x2, int y2) {
    return gm_check_collision_rect(((RectUd *)ud)->in, x1, y1, x2, y2, 1);
}
static void grid_add_inst(GMGrid *g, GMInstance *in, int prec) {   /* 0x55b630 */
    RectUd ud;
    gm_update_bbox(in);
    ud.in = in;
    gm_grid_add_bbox(g, in->bbox_left, in->bbox_top, in->bbox_right, in->bbox_bottom, prec, rect_hit, &ud);
}

/* mp_grid_add_instances(id, obj, prec) — 0x55d20c: self / other / all, об'єкт (з нащадками) або id інстанса.
 * Результат не залежить від порядку інстансів (комірка лише стає −1). */
BI(mp_grid_add_instances) {
    GMGrid *g = gm_grid_get(INT(0));
    int obj = INT(1), prec = HALF(2);
    GMIter it;
    GMInstance *in;
    if (!g) return GM_UNDEF;
    if (obj == GM_SELF) { if (ctx->self) grid_add_inst(g, ctx->self, prec); return GM_UNDEF; }
    if (obj == GM_OTHER) { if (ctx->other) grid_add_inst(g, ctx->other, prec); return GM_UNDEF; }
    if (obj >= 100000) { if ((in = gm_instance_by_id(obj)) != 0) grid_add_inst(g, in, prec); return GM_UNDEF; }
    if (obj == GM_ALL) gm_iter_draw(&it);
    else if (obj >= 0) gm_iter_identity(&it, obj);
    else return GM_UNDEF;
    while ((in = gm_iter_next(&it)) != 0) grid_add_inst(g, in, prec);
    return GM_UNDEF;
}

/* mp_grid_path(id, path, xstart, ystart, xgoal, ygoal, allowdiag) — 0x55d3a8 */
BI(mp_grid_path) {
    GMGrid *g = gm_grid_get(INT(0));
    GMPath *p = gm_path_get(INT(1));
    (void)ctx;
    if (!p) { gm_runtime_error("Trying to assign to a non-existing path."); return GM_UNDEF; }
    if (!g) return GM_UNDEF;
    return gm_num((gm_real)gm_grid_path(g, p, INT(2), INT(3), INT(4), INT(5), HALF(6)));
}
