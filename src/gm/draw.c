/*
 * draw.c — малювання GameMaker поверх примітивів платформи (gm_platform.h).
 * Семантика — за OpenGMK (game/draw.rs, gml/kernel.rs, render.rs, render/opengl.rs):
 *   - кадр: для кожного видимого view — фони, злиття тайлів та інстансів за depth
 *     (інстанс раніше, якщо його depth >= depth тайла), передні фони;
 *   - draw_sprite: білий, альфа 1; примітиви — draw_colour / draw_alpha;
 *   - текст: '#', CR, LF — перенос; '\#' — символ '#'; висота рядка — найвищий гліф;
 *   - коло: 24 сегменти; прямокутник: до цілого x2/y2 додається 0.01 (растеризація D3D).
 */
#include "gm_platform.h"
#include "rt.h"
#include "hm_tail.h"
#include "lang.h"
#include "gm_typed.h"

#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#ifdef GM_REAL_DOUBLE
#define R_SIN sin
#define R_COS cos
#define R_FLOOR floor
#define R_FABS fabs
#define R_SQRT sqrt
#define R_FMOD fmod
#else
#define R_SIN sinf
#define R_COS cosf
#define R_FLOOR floorf
#define R_FABS fabsf
#define R_SQRT sqrtf
#define R_FMOD fmodf
#endif

#define BI(name) GMValue gmb_##name(GMCtx *ctx, int argc, const GMValue *argv)
#define UNUSED (void)ctx; (void)argc; (void)argv
#define NUM(k) ((k) < argc ? argv[k].r : (gm_real)0)
#define INT(k) (gm_round_int(NUM(k)))
#define COL(k) ((unsigned)(INT(k)) & 0xFFFFFFu)
#define STR(k) (((k) < argc && argv[k].s) ? argv[k].s : gm_value_to_string((k) < argc ? argv[k] : GM_UNDEF))

/* ---- стан малювання ---- */
static unsigned s_color = 0;          /* draw_colour (типово c_black) */
static gm_real s_alpha = 1;
static int s_font = -1, s_halign = 0, s_valign = 0;
static int s_auto_draw = 1;
static int s_view_current = 0;
static int s_target = -1;             /* поточна поверхня */
static int s_cur_view_valid;
static int s_cv[9];                   /* параметри поточного view для surface_reset_target */
static gm_real s_cv_angle;

/* ---- тайли кімнати (змінна копія) ---- */
typedef struct { GMTileDef d; int visible; int alive; int ord; } RTile;   /* ord — порядок у кімнаті */
static RTile *s_tiles;
static int s_ntiles;
static int cmp_tile_depth(const void *a, const void *b);
/* R1.9.2 (rmHouse4Right: 1157 плиток, 1121 — підлога на глибині 1000000, запечена в поверхню й схована; draw_view
 * щокадру проходив усі, draw_tile лише перевіряв прапорці — ≈ 0.3 мс/кадр у семплері смуги). s_tnext[k] — найменший
 * j ≥ k з alive && visible (s_ntiles, якщо такої немає); перебудовується, коли s_tile_gen змінився (кожна зміна
 * прапорців: кімната, gm_draw_tile_flags_set, tile_layer_hide / show, tile_delete — зокрема з події Draw: objDizzy
 * → scrSurfaceTiles). 4096 × 2 байти = 8 КБ — кратне 4 КБ, тож дані за ним лишаються на тих самих наборах D-кешу. */
#define TNEXT_MAX 4096
static unsigned short s_tnext[TNEXT_MAX];
static unsigned s_tile_gen = 1, s_tnext_gen;

/* Знак нахилу картинки (view_angle). Раннер (0x4a066c: LookAtLH, «вгору» = (−sin a, cos a)) за додатного кута крутить картинку проти
 * годинникової стрілки, порт Updated (0x424490, 0x8bb8f0: той самий кут — у матриці камери) — за нею; автор помітив це, порівнюючи зі
 * Steam. Розкладка PS — як порт (D-104), крім лікарні: там рух за стіком (90 − view_angle, scrXboxPlayerHospitalMove) розраховано на
 * знак exe, і порт його не змінив. Стан гри (view_angle) той самий, змінюється лише показ. */
static gm_real s_tilt HM_BSS_TAIL = 1;
static HM_TAIL void tilt_room(const GMRoomDef *r) {
    int k;
    s_tilt = gm_pad_layout == GM_LAYOUT_PS ? (gm_real)-1 : (gm_real)1;
    for (k = 0; k < r->instance_count; k++) {
        const char *n = gm_objects[r->instances[k].object].name;
        if (n && !strcmp(n, "objDizzy")) s_tilt = 1;
    }
}
void gm_draw_room_start(void) {
    const GMRoomDef *r = gm_room_def(gm_state.room);
    int k;
    tilt_room(r);
    free(s_tiles);
    s_ntiles = r->tile_count;
    s_tiles = (RTile *)gm_xrealloc(0, sizeof(RTile) * (size_t)(s_ntiles + 1), "room tiles");
    for (k = 0; k < s_ntiles; k++) {
        s_tiles[k].d = r->tiles[k];
        s_tiles[k].visible = 1;
        s_tiles[k].alive = r->tiles[k].background >= 0;
        s_tiles[k].ord = k;
    }
    s_tile_gen++;
    /* Порядок малювання: глибина за спаданням, однакова глибина — порядок кімнати (OpenGMK instancelist.rs
     * TileList::draw_sort — стабільний sort_by за глибиною, вставка в порядку кімнати). Плитки під час гри не
     * додаються й глибини не змінюють (tile_delete / tile_layer_hide|show лише позначають), тож досить раз. */
    qsort(s_tiles, (size_t)s_ntiles, sizeof(RTile), cmp_tile_depth);
    if (gm_cow_on) gm_draw_tiles_cow();
}
/* Підлога, яку scrSurfaceTiles запікає в global.surf3 (усі шари, крім 1002): кольори прямокутника кімнати — звичайні й режиму Рассела.
 * Альфа 0 — плитки немає або вона напівпрозора. */
HM_TAIL void gm_draw_floor(int x, int y, int w, int h, unsigned *color, unsigned *cow) {
    int k, i, j, n = gm_background_count;
    unsigned row[64];
    memset(color, 0, sizeof *color * (size_t)(w * h));
    memset(cow, 0, sizeof *cow * (size_t)(w * h));
    for (k = 0; k < s_ntiles; k++) {
        const GMTileDef *d = &s_tiles[k].d;
        int x0 = d->x > x ? d->x : x, x1 = d->x + d->width < x + w ? d->x + d->width : x + w;
        int y0 = d->y > y ? d->y : y, y1 = d->y + d->height < y + h ? d->y + d->height : y + h, a, b;
        if (!s_tiles[k].alive || d->depth == 1002 || x0 >= x1) continue;
        for (j = y0; j < y1; j++)
            for (a = x0; a < x1; a = b) {
                b = x1 - a > 64 ? a + 64 : x1;
                if (!plat_tex_row(GM_TEX_BACKGROUND, d->background % n, 0, d->tile_x + a - d->x, d->tile_y + j - d->y, b - a, row)) continue;
                for (i = a; i < b; i++) {
                    unsigned c = row[i - a], at = (unsigned)((j - y) * w + i - x);
                    if (!(c >> 24)) continue;
                    color[at] = c >> 24 == 255u ? c : 0;
                    cow[at] = color[at] ? gm_cow_tile(c, d->depth > 0) : 0;
                }
            }
    }
}
/* Маска Рассела (D-99): номер фону + n — сіра копія, + 2n — сіра з інверсією (глибина > 0); n — кількість фонів (pack_data.py) */
HM_TAIL void gm_draw_tiles_cow(void) {
    int k, n = gm_background_count;
    for (k = 0; k < s_ntiles; k++) {
        int b = s_tiles[k].d.background;
        if (b >= 0) s_tiles[k].d.background = (short)(b % n + (!gm_cow_on ? 0 : s_tiles[k].d.depth > 0 ? 2 * n : n));
    }
}
/* Змінний стан плиток для збереження кімнати (R1.8.6): прапорці visible | alive << 1 за порядком у кімнаті (ord). */
int gm_draw_tile_count(void) { return s_ntiles; }
void gm_draw_tile_flags_get(unsigned char *f) {
    int k;
    for (k = 0; k < s_ntiles; k++) f[s_tiles[k].ord] = (unsigned char)((s_tiles[k].visible ? 1 : 0) | (s_tiles[k].alive ? 2 : 0));
}
void gm_draw_tile_flags_set(const unsigned char *f, int n) {
    int k;
    for (k = 0; k < s_ntiles; k++)
        if (s_tiles[k].ord < n) {
            s_tiles[k].visible = f[s_tiles[k].ord] & 1;
            s_tiles[k].alive = (f[s_tiles[k].ord] >> 1) & 1;
        }
    s_tile_gen++;
}
/* Журнал платформ: FNV-1a порядку малювання плиток кімнати (номери в кімнаті) — однаковий на всіх платформах */
unsigned gm_draw_tile_order_hash(void) {
    unsigned h = 2166136261u;
    int k;
    for (k = 0; k < s_ntiles; k++) h = (h ^ (unsigned)s_tiles[k].ord) * 16777619u;
    return h;
}

/* Налагодження (hm_headless --draw-stats F): кількість квадів за видом і за індексом спрайта в кадрі. */
int gm_draw_stats_on;
unsigned gm_draw_stats_kind[4], gm_draw_stats_spr[4096];

/* ---- побудова квадів ---- */
/* quad_sc — те саме, що quad, з уже порахованими s = sin, c = cos кута (тими самими виразами, що в quad): текст
 * рахує їх раз на рядок, а не на кожен гліф (R1.9.6 п.5, objScore — ≈ 300 гліфів на кадр). */
static void quad_sc(int kind, int index, int frame, gm_real u0, gm_real v0, gm_real w, gm_real h,
                    gm_real x, gm_real y, gm_real xs, gm_real ys, gm_real ox, gm_real oy, gm_real s, gm_real c,
                    const unsigned col[4], gm_real alpha);
/* sin / cos кута в градусах (ті самі вирази, що були в quad і draw_text_ext): без повороту не рахуємо (на EE sinf / cosf
 * програмні), sin(0) = 0, cos(0) = 1 точно. R1.9.6 п.5: пам'ять двох останніх кутів — objScore малює той самий текст
 * 10 разів з тим самим image_angle, спрайти часто повторюють кут. Ключ — біти кута: ті самі біти → ті самі s, c.
 * --opt-off 2 — без пам'яті. */
static struct { gm_real key, s, c; int ok; } s_scm[2];
static int s_scm_n;
static void sincos_deg(gm_real angle, gm_real *s, gm_real *c) {
    gm_real a;
    if (angle == 0) { *s = 0; *c = 1; return; }
    if (!(gm_rt_opt_off & 2u)) {
        if (s_scm[0].ok && !memcmp(&s_scm[0].key, &angle, sizeof angle)) { *s = s_scm[0].s; *c = s_scm[0].c; return; }
        if (s_scm[1].ok && !memcmp(&s_scm[1].key, &angle, sizeof angle)) { *s = s_scm[1].s; *c = s_scm[1].c; return; }
    }
    a = gm_deg2rad(angle);
    *s = R_SIN(a);
    *c = R_COS(a);
    s_scm[s_scm_n].key = angle; s_scm[s_scm_n].s = *s; s_scm[s_scm_n].c = *c; s_scm[s_scm_n].ok = 1;
    s_scm_n ^= 1;
}
static void quad(int kind, int index, int frame, gm_real u0, gm_real v0, gm_real w, gm_real h,
                 gm_real x, gm_real y, gm_real xs, gm_real ys, gm_real ox, gm_real oy, gm_real angle,
                 const unsigned col[4], gm_real alpha) {
    gm_real s, c;
    sincos_deg(angle, &s, &c);
    quad_sc(kind, index, frame, u0, v0, w, h, x, y, xs, ys, ox, oy, s, c, col, alpha);
}
static void quad_sc(int kind, int index, int frame, gm_real u0, gm_real v0, gm_real w, gm_real h,
                    gm_real x, gm_real y, gm_real xs, gm_real ys, gm_real ox, gm_real oy, gm_real s, gm_real c,
                    const unsigned col[4], gm_real alpha) {
    if (gm_draw_stats_on) {
        if (kind >= 0 && kind < 4) gm_draw_stats_kind[kind]++;
        if (kind == GM_TEX_SPRITE && index >= 0 && index < 4096) gm_draw_stats_spr[index]++;
    }
    /* локальні кути відносно origin, масштаб, поворот проти годинникової (y донизу).
     * GM8 зсуває лівий і верхній край на −0.5 (після масштабу, до повороту), щоб компенсувати піввідступ
     * пікселя D3D: OpenGMK render/opengl.rs draw_sprite_general. Растеризація — за конвенцією D3D
     * (центр пікселя в цілих координатах): GS — нативно, PC (plat_gl.c) — зсувом на півпікселя. */
    gm_real l = -ox * xs - (gm_real)GMLIT(0.5), r = (w - ox) * xs - (gm_real)GMLIT(0.5);
    gm_real tp = -oy * ys - (gm_real)GMLIT(0.5), bt = (h - oy) * ys - (gm_real)GMLIT(0.5);
    gm_real lx[4] = { l, r, r, l };
    gm_real ly[4] = { tp, tp, bt, bt };
    gm_real uu[4] = { u0, u0 + w, u0 + w, u0 };
    gm_real vv[4] = { v0, v0, v0 + h, v0 + h };
    GMVert q[4], t[6];
    int k;
    for (k = 0; k < 4; k++) {
        q[k].x = x + lx[k] * c + ly[k] * s;
        q[k].y = y - lx[k] * s + ly[k] * c;
    }
    for (k = 0; k < 4; k++) {
        q[k].u = uu[k];
        q[k].v = vv[k];
        q[k].color = col[k];
        q[k].alpha = alpha;
    }
    if (plat_draw_quad(kind, index, frame, q)) return;   /* PS2: відсічено або намальовано з кутів без копій t[6] */
    t[0] = q[0]; t[1] = q[1]; t[2] = q[2];
    t[3] = q[0]; t[4] = q[2]; t[5] = q[3];
    if (kind < 0) plat_draw_color_tris(t, 6);
    else plat_draw_tex_tris(kind, index, frame, t, 6);
}

/* ---- динамічні спрайти (sprite_create_from_surface, D-65) ----
 * Номер — як у GM 7.0: новий слот у кінці списку спрайтів (раннер 0x4a8988), номери не перевикористовуються.
 * Пікселі — на боці платформи (GM_TEX_DYN): PS2 / hm_gssim — стиснені тайли програмної поверхні, PC — текстура. */
#define MAX_DYNSPR 64
typedef struct { int id, plat, w, h, xorig, yorig; } DynSpr;   /* id 0 — вільний слот */
static DynSpr s_dynspr[MAX_DYNSPR];
static int s_dyn_next;
static DynSpr *dyn_of(int s) {
    int k;
    if (s < gm_sprite_count) return 0;
    for (k = 0; k < MAX_DYNSPR; k++) if (s_dynspr[k].id == s) return &s_dynspr[k];
    return 0;
}
int gm_dyn_sprite_exists(int s) { return dyn_of(s) != 0; }
int gm_dyn_sprite_size(int s, int *w, int *h) {
    DynSpr *d = dyn_of(s);
    if (!d) return 0;
    if (w) *w = d->w;
    if (h) *h = d->h;
    return 1;
}

/* (int)floor(v) для |v| < 2^31 без програмної floorf (EE): (int) відкидає дріб, для від'ємного нецілого — мінус 1.
 * Те саме ціле, що й (int)R_FLOOR(v) (знак нуля після перетворення в int не має значення). */
static int ifloor_r(gm_real v) { int i = (int)v; return i - (v < (gm_real)i); }
static int sprite_frame(int spr, gm_real sub, GMCtx *ctx) {
    const GMSpriteDef *sp;
    if (spr >= gm_sprite_count) return 0;   /* динамічний — один кадр */
    sp = &gm_sprites[spr];
    int f = (sub < 0 && ctx && ctx->self) ? ifloor_r(ctx->self->image_index) : ifloor_r(sub);
    int n = sp->frames > 0 ? sp->frames : 1;
    if ((unsigned)f < (unsigned)n) return f;   /* найчастіше: без ділення */
    f %= n;
    if (f < 0) f += n;
    return f;
}

static int spr_ok(int s) { return s >= 0 && s < gm_sprite_count && gm_sprites[s].name && gm_sprites[s].frames > 0; }
static int spr_any(int s) { return spr_ok(s) || dyn_of(s) != 0; }   /* статичний або динамічний */

static int s_cull_valid = -1;   /* -1: не запитано, 0: не можна, 1: дійсний прямокутник */
static gm_real s_cx0, s_cy0, s_cx1, s_cy1;

int (*gm_sprite_fast)(int index, int frame, const GMSpriteQuad *q) HM_BSS_TAIL;
static HM_TAIL void draw_sprite_slow(int spr, int frame, gm_real x, gm_real y, gm_real xs, gm_real ys, gm_real angle,
                                     unsigned color, gm_real alpha) {
    int w, h;
    unsigned col[4];
    DynSpr *d = dyn_of(spr);
    if (gm_cow_on && !d) color = gm_cow_tint(spr, color);
    col[0] = col[1] = col[2] = col[3] = color;
    if (d) {
        if (!plat_tex_size(GM_TEX_DYN, d->plat, 0, &w, &h)) return;
        quad(GM_TEX_DYN, d->plat, 0, 0, 0, (gm_real)w, (gm_real)h, x, y, xs, ys, (gm_real)d->xorig, (gm_real)d->yorig,
             angle, col, alpha);
        return;
    }
    if (!spr_ok(spr)) return;
    if (!plat_tex_size(GM_TEX_SPRITE, spr, frame, &w, &h)) return;
    quad(GM_TEX_SPRITE, spr, frame, 0, 0, (gm_real)w, (gm_real)h, x, y, xs, ys,
         (gm_real)gm_sprites[spr].xorig, (gm_real)gm_sprites[spr].yorig, angle, col, alpha);
}
/* Спрайт: раннє відсікання за прямокутником світу, далі — злитий шлях платформи (gm_sprite_fast) або draw_sprite_slow.
 * Кути l, r, t, b — ті самі вирази, що й у quad_sc (sp->width = ширина текстури: її звіряє sf_fill), порядок операндів
 * EE — як у зібраному quad_sc (R1.9.2). */
void gm_draw_sprite_ext(int spr, int frame, gm_real x, gm_real y, gm_real xs, gm_real ys, gm_real angle,
                        unsigned color, gm_real alpha) {
    if ((unsigned)spr < (unsigned)gm_sprite_count && !gm_draw_stats_on) {
        const GMSpriteDef *sp = &gm_sprites[spr];
        const gm_real half = (gm_real)GMLIT(0.5);
        gm_real ox, oy;
        GMSpriteQuad q;
        if (!sp->name || sp->frames <= 0) return;
        if (s_cull_valid < 0) s_cull_valid = plat_cull_rect(&s_cx0, &s_cy0, &s_cx1, &s_cy1);
        if (s_cull_valid == 1) {
            ox = (gm_real)sp->xorig; oy = (gm_real)sp->yorig;
            q.l = -gmn_add(gmn_mulf(xs, ox), half);
            q.r = gmn_sub(gmn_mulf(xs, (gm_real)(sp->width - sp->xorig)), half);
            q.t = -gmn_add(gmn_mulf(ys, oy), half);
            q.b = gmn_sub(gmn_mulf(ys, (gm_real)(sp->height - sp->yorig)), half);
            if (angle == 0) {
                gm_real x0 = x + (q.l < q.r ? q.l : q.r), x1 = x + (q.l < q.r ? q.r : q.l);
                gm_real y0 = y + (q.t < q.b ? q.t : q.b), y1 = y + (q.t < q.b ? q.b : q.t);
                if (x1 < s_cx0 || x0 > s_cx1 || y1 < s_cy0 || y0 > s_cy1) return;
            } else {
                gm_real al = R_FABS(q.l), ar = R_FABS(q.r), at = R_FABS(q.t), ab = R_FABS(q.b);
                gm_real rad = (al > ar ? al : ar) + (at > ab ? at : ab);
                if (x + rad < s_cx0 || x - rad > s_cx1 || y + rad < s_cy0 || y - rad > s_cy1) return;
            }
            if (gm_sprite_fast) {
                if (angle == 0) { q.s = 0; q.c = 1; } else sincos_deg(angle, &q.s, &q.c);
                q.x = x; q.y = y; q.alpha = alpha; q.color = color; q.w = sp->width; q.h = sp->height;
                if (gm_sprite_fast(spr, frame, &q)) return;
            }
        }
    }
    draw_sprite_slow(spr, frame, x, y, xs, ys, angle, color, alpha);
}

/* ---- малювання кадру (game/draw.rs) ---- */
static void draw_background(const GMRoomBgDef *b, int sx, int sy, int sw, int sh) {
    int w, h;
    gm_real x0, y0, x, y, xe, ye;
    unsigned col[4] = { 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF };
    if (!b->visible || b->background < 0 || !plat_tex_size(GM_TEX_BACKGROUND, b->background, 0, &w, &h)) return;
    if (w <= 0 || h <= 0) return;   /* інакше цикли плиток нижче не закінчуються */
    x0 = (gm_real)b->x;
    y0 = (gm_real)b->y;
    if (b->htiled) while (x0 > (gm_real)sx) x0 -= (gm_real)w;
    if (b->vtiled) while (y0 > (gm_real)sy) y0 -= (gm_real)h;
    xe = b->htiled ? (gm_real)(sx + sw + sh / 2) : x0 + 1;
    ye = b->vtiled ? (gm_real)(sy + sh + sw / 2) : y0 + 1;
    for (y = y0; y < ye; y += (gm_real)h)
        for (x = x0; x < xe; x += (gm_real)w)
            quad(GM_TEX_BACKGROUND, b->background, 0, 0, 0, (gm_real)w, (gm_real)h, x, y, 1, 1, 0, 0, 0, col, 1);
}

static void draw_tile(const RTile *t);
/* Один крок колишнього циклу draw_view по плитці ti (поточний інстанс in малюється пізніше: !in або in->depth < глибини
 * ti); повертає наступне ti. Невидима плитка — draw_tile нічого не малює і GML не виконується, тож колишній цикл далі
 * так само порівнює той самий in з наступною плиткою. Блок невидимих [ti, j) він пройшов би весь, якщо in->depth менша
 * за глибину кожної плитки блоку, тобто за глибину останньої (плитки відсортовані за спаданням глибини) — тоді одразу
 * ti = j. Інакше — крок на одну плитку, як було: порядок малювання і місце, з якого цикл продовжить після зміни
 * прапорців у події Draw, — ті самі. noinline: тіло не росте в draw_view (гарячий список, резерв). --opt-off 2147483648 —
 * без пропуску. */
static int __attribute__((noinline)) tile_step(int ti, const GMInstance *in) {
    int j;
    if ((gm_rt_opt_off & 2147483648u) || s_ntiles >= TNEXT_MAX) { draw_tile(&s_tiles[ti]); return ti + 1; }
    if (s_tnext_gen != s_tile_gen) {
        int k, nx = s_ntiles;
        for (k = s_ntiles - 1; k >= 0; k--) {
            if (s_tiles[k].alive && s_tiles[k].visible) nx = k;
            s_tnext[k] = (unsigned short)nx;
        }
        s_tnext_gen = s_tile_gen;
    }
    j = s_tnext[ti];
    if (j == ti) { draw_tile(&s_tiles[ti]); return ti + 1; }
    if (!in || in->depth < (gm_real)s_tiles[j - 1].d.depth) return j;
    return ti + 1;
}
static void draw_tile(const RTile *t) {
    unsigned col[4] = { 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF };
    int w, h;
    if (!t->alive || !t->visible || !plat_tex_size(GM_TEX_BACKGROUND, t->d.background, 0, &w, &h)) return;
    quad(GM_TEX_BACKGROUND, t->d.background, 0, (gm_real)t->d.tile_x, (gm_real)t->d.tile_y,
         (gm_real)t->d.width, (gm_real)t->d.height, (gm_real)t->d.x, (gm_real)t->d.y, 1, 1, 0, 0, 0, col, 1);
}

/* Більша глибина — раніше; рівні — за порядком у кімнаті. Без другого ключа qsort не стабільний: newlib (PS2)
 * переставляв плитки однієї глибини — у rmSequence1Downstairs (400, 88) земля лягала на цеглу (повідомлення
 * автора 2026-11-10, Updated — цегла); glibc на хості сортує злиттям, тож ПК-збірка показувала правильно. */
static int cmp_tile_depth(const void *a, const void *b) {
    const RTile *x = (const RTile *)a, *y = (const RTile *)b;
    if (x->d.depth != y->d.depth) return x->d.depth < y->d.depth ? 1 : -1;
    return (x->ord > y->ord) - (x->ord < y->ord);
}


static void draw_instance(GMInstance *in) {
    if (!in->visible) return;
    if (gm_has_draw_event(in->object)) gm_run_instance_event(GM_EV_DRAW, 0, in, in);
    else if (spr_any(in->sprite_index))
        gm_draw_sprite_ext(in->sprite_index, sprite_frame(in->sprite_index, in->image_index, 0), in->x, in->y,
                           in->image_xscale, in->image_yscale, in->image_angle, (unsigned)in->image_blend, in->image_alpha);
}

static void draw_view(int sx, int sy, int sw, int sh, gm_real angle, int px, int py, int pw, int ph) {
    GMIter it;
    GMInstance *in;
    int k, ti = 0;
    s_cv[0] = sx; s_cv[1] = sy; s_cv[2] = sw; s_cv[3] = sh; s_cv[4] = px; s_cv[5] = py; s_cv[6] = pw; s_cv[7] = ph;
    s_cv_angle = angle;
    s_cur_view_valid = 1;
    plat_set_view(sx, sy, sw, sh, angle, px, py, pw, ph);
    s_cull_valid = -1;
    if (gm_state.background_showcolor) plat_clear((unsigned)gm_state.background_color, 1);
    for (k = 0; k < 8; k++)
        if (!gm_state.backgrounds[k].foreground) draw_background(&gm_state.backgrounds[k], sx, sy, sw, sh);
    gm_draw_sort_instances();
    gm_iter_draw(&it);
    if (GM_RUN7) it.count = 0x7fffffff;   /* раннер читає кількість на кожному кроці (0x4c08c3): створений у Draw малюється в цьому ж кадрі */
    in = gm_iter_next(&it);
    while (in || ti < s_ntiles) {
        if (in && (ti >= s_ntiles || !(in->depth < (gm_real)s_tiles[ti].d.depth))) {
            draw_instance(in);
            in = gm_iter_next(&it);
        } else {
            ti = tile_step(ti, in);
        }
    }
    for (k = 0; k < 8; k++)
        if (gm_state.backgrounds[k].foreground) draw_background(&gm_state.backgrounds[k], sx, sy, sw, sh);
}

/* Малювання сцени (усі view). redraw=1 — screen_redraw: малює в поточну ціль (напр. поверхню),
 * незалежно від set_automatic_draw (scrSurfaceTiles запікає так підлогу в поверхню). */
static void draw_scene(int redraw) {
    int k;
    if (gm_state.views_enabled) {
        if (!redraw) { plat_set_view(0, 0, gm_state.width, gm_state.height, 0, 0, 0, gm_state.width, gm_state.height); s_cull_valid = -1; }
        if (!redraw) plat_clear((unsigned)gm_state.background_color, 1);
        for (k = 0; k < 8; k++) {
            GMViewDef *v = &gm_state.views[k];
            if (!v->visible) continue;
            s_view_current = k;
            draw_view(v->xview, v->yview, v->wview, v->hview, gm_state.view_angle[k] * s_tilt, v->xport, v->yport, v->wport, v->hport);
        }
    } else {
        s_view_current = 0;
        draw_view(0, 0, gm_state.width, gm_state.height, 0, 0, 0, gm_state.width, gm_state.height);
    }
}

static int s_in_frame;   /* виконується gm_draw_frame: кадр, який платформа покаже в кінці (screen_refresh) */

int gm_draw_frame(void) {
    if (!s_auto_draw) return 0;
    gm_cow_frame();
    plat_frame_begin();
    s_cull_valid = -1;
    plat_set_blend(5, 6);
    plat_set_fog(0, 0);
    s_in_frame = 1;
    draw_scene(0);
    s_in_frame = 0;
    if (gm_card) gm_card_overlay();
    gm_ach_overlay();
    plat_frame_end();
    return 1;
}

int gm_draw_view_current(void) { return s_view_current; }

/* ---- кольори ---- */
BI(merge_color) {
    unsigned c1 = COL(0), c2 = COL(1);
    gm_real a = NUM(2);
    int r = gm_round_int((gm_real)(c1 & 255) * (1 - a) + (gm_real)(c2 & 255) * a);
    int g = gm_round_int((gm_real)((c1 >> 8) & 255) * (1 - a) + (gm_real)((c2 >> 8) & 255) * a);
    int b = gm_round_int((gm_real)((c1 >> 16) & 255) * (1 - a) + (gm_real)((c2 >> 16) & 255) * a);
    UNUSED;
    return gm_num((gm_real)((r & 255) + ((g & 255) << 8) + ((b & 255) << 16)));
}
/* merge_color (gm_typed.h) для будь-яких аргументів; не static — GCC лишає її на місці колишньої gmn_merge_color */
gm_real gm_merge_color_full(gm_real k1, gm_real k2, gm_real a);
__attribute__((noinline, noclone)) gm_real gm_merge_color_full(gm_real k1, gm_real k2, gm_real a) {
    unsigned c1 = (unsigned)gm_round_int(k1), c2 = (unsigned)gm_round_int(k2), out = 0;
    gm_real ia = gmn_sub(1, a);
    int sh;
    /* без розгортання: одна копія циклу — 5 рядків I-кешу замість 23 */
#pragma GCC unroll 1
    for (sh = 0; sh < 24; sh += 8) {
        gm_real u = (gm_real)(int)((c1 >> sh) & 255), v = (gm_real)(int)((c2 >> sh) & 255);
        out |= (unsigned)(gm_round_int(gmn_add(gmn_mulf(ia, u), gmn_mulf(v, a))) & 255) << sh;
    }
    return (gm_real)(int)out;
}
#ifndef GM_REAL_DOUBLE
/* gm_round_int(x) для 0 ≤ x < 2^24, лише для merge_color. d = x − (int)x точне за будь-якого округлення FPU: ціла частина
 * x ≥ 1 має той самий порядок, що й x, а при x < 1 віднімається 0. Для додатних float порядок бітів — порядок чисел,
 * тож «d > 0.5 або d = 0.5 і ціле непарне» (банківське округлення) — одне порівняння цілих. */
static inline __attribute__((always_inline)) int round_pos(gm_real x) {
    int i = (int)x;
    union { gm_real f; int u; } d;
    d.f = x - (gm_real)i;
    return i + (d.u + (i & 1) > 0x3F000000);
}
gm_real gmn_merge_color(gm_real k1, gm_real k2, gm_real a) {   /* диско: 7 викликів на плитку танцполу */
    union { gm_real f; unsigned u; } b1, b2, ba;
    b1.f = k1; b2.f = k2; ba.f = a;
    if (__builtin_expect((b1.u < 0x4B800000u) & (b2.u < 0x4B800000u) & (ba.u <= 0x3F800000u), 1)) {   /* [0, 2^24), a — [0, 1] */
        int c1 = round_pos(k1), c2 = round_pos(k2), r, g, b;
        gm_real ia = gmn_sub(1, a);
        r = round_pos(gmn_add(gmn_mulf(ia, (gm_real)(c1 & 255)), gmn_mulf((gm_real)(c2 & 255), a)));
        g = round_pos(gmn_add(gmn_mulf(ia, (gm_real)((c1 >> 8) & 255)), gmn_mulf((gm_real)((c2 >> 8) & 255), a)));
        b = round_pos(gmn_add(gmn_mulf(ia, (gm_real)((c1 >> 16) & 255)), gmn_mulf((gm_real)((c2 >> 16) & 255), a)));
        return (gm_real)(r | g << 8 | b << 16);   /* складові ≤ 255·(1 − a) + 255·a — маска & 255 нічого не змінює */
    }
    return gm_merge_color_full(k1, k2, a);
}
#else
gm_real gmn_merge_color(gm_real k1, gm_real k2, gm_real a) { return gm_merge_color_full(k1, k2, a); }
#endif
BI(make_color_hsv) {
    if (GM_RUN7) return gm_num((gm_real)gm_hsv(INT(0), INT(1), INT(2)));
    {   /* записи вводу до версії 19: колишнє округлення */
    gm_real h = NUM(0) * 360 / 255, s = NUM(1) / 255, v = NUM(2) / 255;
    gm_real ch = v * s, hp, x, m, r = 0, g = 0, b = 0, t;
    UNUSED;
    hp = h / 60;
    hp = hp - 6 * R_FLOOR(hp / 6);
    t = hp - 2 * R_FLOOR(hp / 2);
    x = ch * (1 - R_FABS(t - 1));
    m = v - ch;
    switch ((int)R_FLOOR(hp)) {
    case 0: r = ch; g = x; break;
    case 1: r = x; g = ch; break;
    case 2: g = ch; b = x; break;
    case 3: g = x; b = ch; break;
    case 4: r = x; b = ch; break;
    case 5: r = ch; b = x; break;
    default: break;
    }
    return gm_num((gm_real)(gm_round_int((r + m) * 255) + (gm_round_int((g + m) * 255) << 8) +
                            (gm_round_int((b + m) * 255) << 16)));
    }
}

/* ---- стан ---- */
BI(draw_set_color) { UNUSED; s_color = COL(0); return GM_UNDEF; }
BI(draw_set_alpha) { UNUSED; s_alpha = NUM(0); return GM_UNDEF; }
BI(draw_set_font) { UNUSED; s_font = INT(0); return GM_UNDEF; }
BI(draw_set_halign) { UNUSED; s_halign = INT(0); return GM_UNDEF; }
BI(draw_set_valign) { UNUSED; s_valign = INT(0); return GM_UNDEF; }
BI(draw_set_blend_mode) {
    int m = INT(0);
    UNUSED;
    /* значення констант GM: bm_add 1, bm_max 2, bm_subtract 3 (gm7_builtins.py); фактори — за значенням,
     * як OpenGMK kernel.rs draw_set_blend_mode (там коментарі до 2 і 3 переставлені, формули — ні) */
    if (m == 1) plat_set_blend(5, 2);          /* bm_add: src_alpha, one */
    else if (m == 2) plat_set_blend(5, 4);     /* bm_max: src_alpha, inv_src_color */
    else if (m == 3) plat_set_blend(1, 4);     /* bm_subtract: zero, inv_src_color */
    else plat_set_blend(5, 6);                 /* bm_normal */
    return GM_UNDEF;
}
BI(draw_set_blend_mode_ext) { UNUSED; plat_set_blend(INT(0), INT(1)); return GM_UNDEF; }
BI(d3d_set_fog) { UNUSED; plat_set_fog(gm_truthy(argc ? argv[0] : GM_UNDEF), COL(1)); return GM_UNDEF; }
/* Нова матриця — прямокутник відсікання спрайтів (plat_cull_rect) теж новий. Без скидання PS2 відсікав спрайти за
 * прямокутником попередньої матриці: у меню масок (scrDrawMaskMenu після d3d_set_projection_ortho в objEffector)
 * маски, що мали бути на екрані, зникали — на консолі й у hm_gssim, але не на ПК (plat_gl: відсікання немає). */
BI(d3d_set_projection_ortho) {
    UNUSED;
    plat_set_projection(NUM(0), NUM(1), NUM(2), NUM(3), NUM(4) * s_tilt);
    s_cull_valid = -1;
    return GM_UNDEF;
}
BI(texture_set_interpolation) { UNUSED; plat_set_interpolation(gm_truthy(argc ? argv[0] : GM_UNDEF)); return GM_UNDEF; }
BI(set_automatic_draw) { UNUSED; s_auto_draw = gm_truthy(argc ? argv[0] : GM_UNDEF); return GM_UNDEF; }
/* screen_refresh — раннер GM 7.0 0x554a28 → 0x4a4390 (docs/GM7_RUNNER.md, розділ 10): той самий показ, що в кінці
 * кадру (vsync лише за прапорцем синхронізації, потім IDirect3DDevice8::Present), без подій Draw. Пристрій створено з
 * D3DSWAPEFFECT_COPY: задній буфер після показу зберігає вміст (scrShowDate малює текст поверх попереднього).
 * Усередині Draw автоматичного кадру (objDizzy, глибина −100000 — малюється останнім) показ відкладається до кінця
 * кадру: з COPY вміст буфера той самий, а окремий показ на vsync-дисплеї (PS2) коштував би ще один кадр. */
long gm_refresh_count;
void (*gm_present_hook)(void);
BI(screen_refresh) {
    UNUSED;
    if (s_in_frame) { gm_state.refresh_pending = 1; return GM_UNDEF; }
    gm_refresh_count++;
    if (gm_present_hook) gm_present_hook();
    return GM_UNDEF;
}
BI(screen_redraw) { UNUSED; draw_scene(1); return GM_UNDEF; }

/* ---- спрайти ---- */
/* DEVIATION(D-73): у розкладці PS над стрілкою взаємодії sprArrow — значок кнопки × (sprUpdCrossButton), як у
 * Steam «Updated»: та сама точка, що й у стрілки, кадр 0, той самий масштаб і прозорість (виміряно з відео автора).
 * Лише над стрілками взаємодії: НЕ коли стрілку малює (self) зброя — objWeapon і нащадки (дія — підняти, L1;
 * автор: у туторіалі біля зброї хрестика немає), ворог — objEnemy і нащадки (дія — удар, R1), чи екран
 * керування objShowControls. Над автовідповідачем значок є (відео).
 * І не коли об'єкт кнопки не читає, а спрацьовує сам, щойно гравець на нього зайде: ліфт objElevator і люки objManhole та
 * objSecretSewer (автор, 2026-12-19: «стрілочка до ліфту показує хрестик»). Для решти стрілок кнопку читає
 * сам об'єкт або скрипт гравця. */
static const char *const s_arrow_walk[] = { "objElevator", "objManhole", "objSecretSewer" };
#define NWALK (int)(sizeof s_arrow_walk / sizeof s_arrow_walk[0])
/* Номер sprArrow (−2 — ще не шукали): перевірка «спрайт — не стрілка» першою, одним читанням (R1.9.1, метро: arrow_icon —
 * 7.8 % objSolid Draw через промахи кешу даних на gm_pad_layout і статичних; для не-стрілки результат той самий — вихід). */
static int s_arrow_spr = -2;
static void arrow_icon_do(int spr, GMCtx *ctx, gm_real x, gm_real y, gm_real xs, gm_real ys, gm_real angle, gm_real alpha);
static void arrow_icon(int spr, GMCtx *ctx, gm_real x, gm_real y, gm_real xs, gm_real ys, gm_real angle, gm_real alpha) {
    if (spr != s_arrow_spr && s_arrow_spr != -2) return;
    arrow_icon_do(spr, ctx, x, y, xs, ys, angle, alpha);
}
static void arrow_icon_do(int spr, GMCtx *ctx, gm_real x, gm_real y, gm_real xs, gm_real ys, gm_real angle, gm_real alpha) {
    static int arrow = -2, icon = -1, o_weapon = -1, o_enemy = -1, o_controls = -1, o_walk[NWALK];
    int w, h, self, j;
    if (arrow == -2) {
        int k;
        arrow = -1;
        for (j = 0; j < NWALK; j++) o_walk[j] = -1;
        for (k = 0; k < gm_sprite_count; k++) {
            if (!gm_sprites[k].name) continue;
            if (!strcmp(gm_sprites[k].name, "sprArrow")) arrow = k;
            if (!strcmp(gm_sprites[k].name, "sprUpdCrossButton")) icon = k;
        }
        for (k = 0; k < gm_object_count; k++) {
            if (!gm_objects[k].name) continue;
            if (!strcmp(gm_objects[k].name, "objWeapon")) o_weapon = k;
            if (!strcmp(gm_objects[k].name, "objEnemy")) o_enemy = k;
            if (!strcmp(gm_objects[k].name, "objShowControls")) o_controls = k;
            for (j = 0; j < NWALK; j++) if (!strcmp(gm_objects[k].name, s_arrow_walk[j])) o_walk[j] = k;
        }
        s_arrow_spr = arrow;
    }
    if (gm_pad_layout != GM_LAYOUT_PS) return;
    if (spr != arrow || icon < 0 || !spr_ok(icon) || !plat_tex_size(GM_TEX_SPRITE, icon, 0, &w, &h)) return;
    self = (ctx && ctx->self) ? ctx->self->object : -1;
    if (self >= 0 && ((o_weapon >= 0 && gm_object_is_a(self, o_weapon)) || (o_enemy >= 0 && gm_object_is_a(self, o_enemy)) ||
                      self == o_controls))
        return;
    for (j = 0; j < NWALK; j++) if (self >= 0 && self == o_walk[j]) return;
    {
        unsigned white[4] = { 0xFFFFFFu, 0xFFFFFFu, 0xFFFFFFu, 0xFFFFFFu };
        quad(GM_TEX_SPRITE, icon, 0, 0, 0, (gm_real)w, (gm_real)h, x, y, xs, ys,
             (gm_real)gm_sprites[icon].xorig, (gm_real)gm_sprites[icon].yorig, angle, white, alpha);
    }
}

BI(draw_sprite) {
    int s = INT(0);
    unsigned w = 0xFFFFFF;
    UNUSED;
    if (spr_any(s)) gm_draw_sprite_ext(s, sprite_frame(s, NUM(1), ctx), NUM(2), NUM(3), 1, 1, 0, w, 1);
    if (spr_ok(s)) arrow_icon(s, ctx, NUM(2), NUM(3), 1, 1, 0, 1);
    return GM_UNDEF;
}
BI(draw_sprite_ext) {
    int s = INT(0);
    UNUSED;
    if (spr_any(s)) gm_draw_sprite_ext(s, sprite_frame(s, NUM(1), ctx), NUM(2), NUM(3), NUM(4), NUM(5), NUM(6), COL(7), NUM(8));
    if (spr_ok(s)) arrow_icon(s, ctx, NUM(2), NUM(3), NUM(4), NUM(5), NUM(6), NUM(8));
    return GM_UNDEF;
}
void gmn_draw_sprite_ext(GMCtx *ctx, gm_real spr, gm_real sub, gm_real x, gm_real y, gm_real xs, gm_real ys,
                         gm_real rot, gm_real col, gm_real alpha) {   /* draw_sprite_ext (gm_typed.h) */
    int s = gm_round_int(spr);
    if (!spr_ok(s) && !dyn_of(s)) return;
    gm_draw_sprite_ext(s, sprite_frame(s, sub, ctx), x, y, xs, ys, rot, (unsigned)gm_round_int(col) & 0xFFFFFFu, alpha);
    if (s < gm_sprite_count) arrow_icon(s, ctx, x, y, xs, ys, rot, alpha);
}
BI(draw_sprite_general) {   /* spr, sub, left, top, w, h, x, y, xs, ys, rot, c1..c4, alpha */
    int s = INT(0), f, tw, th;
    unsigned col[4] = { COL(11), COL(12), COL(13), COL(14) };
    UNUSED;
    if (!spr_ok(s)) return GM_UNDEF;
    f = sprite_frame(s, NUM(1), ctx);
    if (!plat_tex_size(GM_TEX_SPRITE, s, f, &tw, &th)) return GM_UNDEF;
    if (gm_cow_on) for (tw = 0; tw < 4; tw++) col[tw] = gm_cow_tint(s, col[tw]);
    quad(GM_TEX_SPRITE, s, f, NUM(2), NUM(3), NUM(4), NUM(5), NUM(6), NUM(7), NUM(8), NUM(9), 0, 0, NUM(10), col, NUM(15));
    return GM_UNDEF;
}
/* draw_sprite_tiled(_ext) за OpenGMK (kernel.rs → render.rs draw_sprite_tiled): заповнення від x mod ширина
 * (якщо > 0 — мінус ширина) до ширини КІМНАТИ, так само по y; не від view. Раніше бралась область view, і за
 * проєкції, більшої за view (заставка Dennaton: d3d_set_projection_ortho(0,0,view_wview*2,view_hview*2)),
 * розгортка sprScanlines вкривала лише чверть екрана. Цикли — do-while, як в OpenGMK (хоча б одна плитка). */
static gm_real rem_euclid(gm_real a, gm_real b) {
    gm_real r = R_FMOD(a, b);
    return r < 0 ? r + R_FABS(b) : r;
}
static void tiled(int s, int f, gm_real x, gm_real y, gm_real xs, gm_real ys, unsigned color, gm_real alpha) {
    int w, h;
    gm_real ww, hh, xx, yy, ex = (gm_real)gm_state.width, ey = (gm_real)gm_state.height, cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0;
    unsigned col[4] = { color, color, color, color };
    int cull;
    if (!spr_ok(s) || !plat_tex_size(GM_TEX_SPRITE, s, f, &w, &h)) return;
    ww = (gm_real)w * xs;
    hh = (gm_real)h * ys;
    if (ww <= 0 || hh <= 0) return;   /* OpenGMK не обробляє масштаб ≤ 0 (нескінченний цикл); у грі масштаб 1 */
    x = rem_euclid(x, ww); if (x > 0) x -= ww;
    y = rem_euclid(y, hh); if (y > 0) y -= hh;
    /* R1.9.1: плитки, які платформа гарантовано відсіче (plat_cull_rect), не будуються — цикли й накопичення xx / yy
     * ті самі. Межі плитки у світі — [xx − 0.5, xx + ww − 0.5] (quad: зсув −0.5 після масштабу), беремо із запасом 1 */
    cull = plat_cull_rect(&cx0, &cy0, &cx1, &cy1);
    yy = y;
    do {
        xx = x;
        do {
            if (!cull || !(xx + ww + 1 < cx0 || xx - 1 > cx1 || yy + hh + 1 < cy0 || yy - 1 > cy1))
                quad(GM_TEX_SPRITE, s, f, 0, 0, (gm_real)w, (gm_real)h, xx, yy, xs, ys, 0, 0, 0, col, alpha);
            xx += ww;
        } while (xx < ex);
        yy += hh;
    } while (yy < ey);
}
BI(draw_sprite_tiled) { int s = INT(0); UNUSED; if (spr_ok(s)) tiled(s, sprite_frame(s, NUM(1), ctx), NUM(2), NUM(3), 1, 1, 0xFFFFFF, 1); return GM_UNDEF; }
BI(draw_sprite_tiled_ext) { int s = INT(0); UNUSED; if (spr_ok(s)) tiled(s, sprite_frame(s, NUM(1), ctx), NUM(2), NUM(3), NUM(4), NUM(5), COL(6), NUM(7)); return GM_UNDEF; }

/* ---- примітиви ---- */
static void colored_quad(gm_real x1, gm_real y1, gm_real x2, gm_real y2, unsigned c1, unsigned c2, unsigned c3, unsigned c4, gm_real a) {
    GMVert t[6];
    GMVert q[4];
    int k;
    gm_real xs[4] = { x1, x2, x2, x1 }, ys[4] = { y1, y1, y2, y2 };
    unsigned cs[4] = { c1, c2, c3, c4 };
    for (k = 0; k < 4; k++) { q[k].x = xs[k]; q[k].y = ys[k]; q[k].u = q[k].v = 0; q[k].color = cs[k]; q[k].alpha = a; }
    t[0] = q[0]; t[1] = q[1]; t[2] = q[2]; t[3] = q[0]; t[4] = q[2]; t[5] = q[3];
    plat_draw_color_tris(t, 6);
}
static void outline(gm_real x1, gm_real y1, gm_real x2, gm_real y2, unsigned c1, unsigned c2, unsigned c3, unsigned c4, gm_real a) {
    GMVert l[8];
    gm_real xs[5] = { x1, x2, x2, x1, x1 }, ys[5] = { y1, y1, y2, y2, y1 };
    unsigned cs[5] = { c1, c2, c3, c4, c1 };
    int k;
    for (k = 0; k < 4; k++) {
        l[2 * k].x = xs[k]; l[2 * k].y = ys[k]; l[2 * k].color = cs[k];
        l[2 * k + 1].x = xs[k + 1]; l[2 * k + 1].y = ys[k + 1]; l[2 * k + 1].color = cs[k + 1];
        l[2 * k].alpha = l[2 * k + 1].alpha = a;
        l[2 * k].u = l[2 * k].v = l[2 * k + 1].u = l[2 * k + 1].v = 0;
    }
    plat_draw_lines(l, 8);
}
/* Раннер додає до цілого правого / нижнього краю 0.01, щоб прямокутник накрив і останній піксель. Координати GS — з кроком
 * 1/16 пікселя, і 0.01 там губиться: рядок лишався непокритим (rmScoreDetails: під «GRADE:» визирав низ сонця, радіус 63
 * від room_height*0.6 = 216.6 проти краю 216). Тому plat_gs.c ставить сюди 1/16: за масштабу ≥ 1 це щонайменше крок GS,
 * а до наступного пікселя не дістає. Контур (outline) — лінії, їм лишається 0.01. */
gm_real gm_rect_fill_eps = (gm_real)0.01;
static void rect_norm(gm_real *x1, gm_real *y1, gm_real *x2, gm_real *y2, gm_real eps) {
    gm_real t;
    if (*x2 < *x1) { t = *x1; *x1 = *x2; *x2 = t; }
    if (*y2 < *y1) { t = *y1; *y1 = *y2; *y2 = t; }
    if (*x2 == R_FLOOR(*x2)) *x2 += eps;
    if (*y2 == R_FLOOR(*y2)) *y2 += eps;
}
BI(draw_rectangle) {
    gm_real x1 = NUM(0), y1 = NUM(1), x2 = NUM(2), y2 = NUM(3);
    int outl = argc > 4 && gm_truthy(argv[4]);
    UNUSED;
    rect_norm(&x1, &y1, &x2, &y2, outl ? (gm_real)0.01 : gm_rect_fill_eps);
    if (outl) outline(x1, y1, x2, y2, s_color, s_color, s_color, s_color, s_alpha);
    else colored_quad(x1, y1, x2, y2, s_color, s_color, s_color, s_color, s_alpha);
    return GM_UNDEF;
}
BI(draw_rectangle_color) {
    gm_real x1 = NUM(0), y1 = NUM(1), x2 = NUM(2), y2 = NUM(3);
    int outl = argc > 8 && gm_truthy(argv[8]);
    UNUSED;
    rect_norm(&x1, &y1, &x2, &y2, outl ? (gm_real)0.01 : gm_rect_fill_eps);
    if (outl) outline(x1, y1, x2, y2, COL(4), COL(5), COL(6), COL(7), s_alpha);
    else colored_quad(x1, y1, x2, y2, COL(4), COL(5), COL(6), COL(7), s_alpha);
    return GM_UNDEF;
}
static void ellipse(gm_real x, gm_real y, gm_real rx, gm_real ry, unsigned c1, unsigned c2, int outl) {
    GMVert f[24 + 2], l[24 * 2];
    int i;
    const int prec = 24;
    /* cos/sin сталих кутів i·2π/24 — таблиця з тим самим виразом і тими самими функціями (значення
     * побайтно ті самі): на EE cosf/sinf програмні, а кіл у кадрі туторіалу ~40 (освітлення objTutorialLight) */
    static gm_real s_cos[25], s_sin[25];
    static int s_init;
    if (!s_init) {
        for (i = 0; i <= prec; i++) {
            gm_real a = (gm_real)i * 2 * (gm_real)3.14159265358979 / prec;
            s_cos[i] = R_COS(a); s_sin[i] = R_SIN(a);
        }
        s_init = 1;
    }
    for (i = 0; i < prec; i++) {
        GMVert p0, p1, cc;
        p0.x = x + rx * s_cos[i]; p0.y = y + ry * s_sin[i]; p0.color = c2;
        p1.x = x + rx * s_cos[i + 1]; p1.y = y + ry * s_sin[i + 1]; p1.color = c2;
        cc.x = x; cc.y = y; cc.color = c1;
        p0.u = p0.v = p1.u = p1.v = cc.u = cc.v = 0;
        p0.alpha = p1.alpha = cc.alpha = s_alpha;
        /* віяло: f[0] — центр, f[1 + i] — точка i обводу (p1 трикутника i — той самий вираз, що p0 трикутника i + 1) */
        f[0] = cc; f[1 + i] = p0; f[2 + i] = p1;
        l[2 * i] = p0; l[2 * i + 1] = p1;
    }
    if (outl) plat_draw_lines(l, prec * 2);
    else plat_draw_color_fan(f, prec + 2);   /* трикутники (центр, p_i, p_{i+1}) у тому самому порядку, що й раніше */
}
BI(draw_circle) { UNUSED; ellipse(NUM(0), NUM(1), NUM(2), NUM(2), s_color, s_color, argc > 3 && gm_truthy(argv[3])); return GM_UNDEF; }
BI(draw_circle_color) { UNUSED; ellipse(NUM(0), NUM(1), NUM(2), NUM(2), COL(3), COL(4), argc > 5 && gm_truthy(argv[5])); return GM_UNDEF; }
BI(draw_triangle_color) {
    GMVert t[3];
    int k;
    UNUSED;
    for (k = 0; k < 3; k++) { t[k].x = NUM(2 * k); t[k].y = NUM(2 * k + 1); t[k].color = COL(6 + k); t[k].alpha = s_alpha; t[k].u = t[k].v = 0; }
    if (argc > 9 && gm_truthy(argv[9])) {
        GMVert l[6] = { t[0], t[1], t[1], t[2], t[2], t[0] };
        plat_draw_lines(l, 6);
    } else plat_draw_color_tris(t, 3);
    return GM_UNDEF;
}
static void thick_line(gm_real x1, gm_real y1, gm_real x2, gm_real y2, gm_real w, unsigned c1, unsigned c2) {
    gm_real dx = x2 - x1, dy = y2 - y1, len = R_SQRT(dx * dx + dy * dy), nx, ny;
    GMVert q[4], t[6];
    int k;
    if (len <= 0) return;
    nx = -dy / len * w / 2;
    ny = dx / len * w / 2;
    q[0].x = x1 + nx; q[0].y = y1 + ny; q[0].color = c1;
    q[1].x = x2 + nx; q[1].y = y2 + ny; q[1].color = c2;
    q[2].x = x2 - nx; q[2].y = y2 - ny; q[2].color = c2;
    q[3].x = x1 - nx; q[3].y = y1 - ny; q[3].color = c1;
    for (k = 0; k < 4; k++) { q[k].alpha = s_alpha; q[k].u = q[k].v = 0; }
    t[0] = q[0]; t[1] = q[1]; t[2] = q[2]; t[3] = q[0]; t[4] = q[2]; t[5] = q[3];
    plat_draw_color_tris(t, 6);
}
BI(draw_line_width_color) { UNUSED; thick_line(NUM(0), NUM(1), NUM(2), NUM(3), NUM(4), COL(5), COL(6)); return GM_UNDEF; }
BI(draw_line_color) { UNUSED; thick_line(NUM(0), NUM(1), NUM(2), NUM(3), 1, COL(4), COL(5)); return GM_UNDEF; }
BI(draw_clear) { UNUSED; plat_clear(COL(0), 1); return GM_UNDEF; }
BI(draw_clear_alpha) { UNUSED; plat_clear(COL(0), NUM(1)); return GM_UNDEF; }

/* ---- текст ---- */
static const GMFontDef *font(void) {
    if (s_font < 0 || s_font >= gm_font_count || !gm_fonts[s_font].name) return 0;   /* [?R4] шрифт за замовчуванням */
    return &gm_fonts[s_font];
}
/* Висота рядка — найбільша висота гліфа шрифту. Дані шрифтів сталі, тож значення рахується раз на шрифт: раніше
 * перебір до 256 гліфів ішов у кожному draw_text (двічі — ще в text_size); objLevelComplete малює напис по літері
 * з обведенням (5 викликів на літеру) — у профілі Overdose на консолі цей рядок давав ≈ 0.4 мс на кадр. */
static int font_line_height(const GMFontDef *f) {
    static short s_lh[64];   /* 0 — ще не пораховано; значення + 1 */
    int c, h = 0, i = (int)(f - gm_fonts);
    if (i >= 0 && i < 64 && s_lh[i]) return s_lh[i] - 1;
    for (c = f->first; c <= f->last && c < 256; c++) if (f->glyphs[c][3] > h) h = f->glyphs[c][3];
    if (i >= 0 && i < 64) s_lh[i] = (short)(h + 1);
    return h;
}
/* DEVIATION(D-73): гліфи кнопок у текстах Updated (коди 1–31 у рядках gm_strings_ps) — спрайти sprUpdGlyph<код>
 * (гліфи шрифту порту з копії гри, pack_data.py). Ширина = ширина гліфа (= xadvance порту); малюються без
 * тонування кольором тексту (так на скріншотах PS-версії), з масштабом і поворотом рядка. */
static int text_glyph(unsigned char c) {
    static int tab[32], ready;
    if (c == 0 || c >= 32 || c == '\r' || c == '\n') return -1;
    if (!ready) {
        int k, g;
        char nm[24];
        for (g = 0; g < 32; g++) tab[g] = -1;
        for (g = 1; g < 32; g++) {
            snprintf(nm, sizeof nm, "sprUpdGlyph%d", g);
            for (k = 0; k < gm_sprite_count; k++)
                if (gm_sprites[k].name && gm_sprites[k].frames > 0 && !strcmp(gm_sprites[k].name, nm)) { tab[g] = k; break; }
        }
        ready = 1;
    }
    return tab[c];
}

#ifndef _EE
/* Лише ПК (hm_gssim --text-log, tools/loc/screens.py): кожен рядок тексту — left, top у пікселях шрифту, решта — як у draw_text_transformed;
 * lost — знаків, яких у шрифті немає */
void (*gm_text_hook)(int font, const char *line, int n, int lost, int left, int top, gm_real x, gm_real y, gm_real xs, gm_real ys, gm_real sn, gm_real cs) = 0;
static int s_text_lost;
#endif
/* Наступний рядок: повертає довжину, *adv — ширина в пікселях; *next — початок наступного */
static int next_line(const GMFontDef *f, const char *s, char *out, int cap, int *width, const char **next) {
    int n = 0, w = 0;
    while (*s) {
        unsigned char c = (unsigned char)*s;
        if (c == '#' || c == '\r' || c == '\n') {
            if (c == '\r' && s[1] == '\n') s++;
            s++;
            break;
        }
        if (c == '\\' && s[1] == '#') { c = '#'; s++; }
        if (text_glyph(c) >= 0) {
            if (n < cap - 1) out[n++] = (char)c;
            w += gm_sprites[text_glyph(c)].width;
            s++;
            continue;
        }
#ifndef _EE
        if (c < f->first || c > f->last) s_text_lost++;
#endif
        if (c < f->first || c > f->last) c = (' ' >= f->first && ' ' <= f->last) ? ' ' : (unsigned char)f->first;
        if (n < cap - 1) out[n++] = (char)c;
        w += f->glyphs[c][4];
        s++;
    }
    out[n] = 0;
    *width = w;
    *next = s;
    return n;
}
/* text_size і (якщо buf1 ≠ 0) результат першого next_line — у buf1, *n1, *lw1, *nx1 (*n1 = −1 — порожній рядок).
 * R1.9.6 п.5: draw_text_ext бере перший рядок звідси, а не розбирає його вдруге (той самий next_line на тих самих
 * аргументах — той самий результат). objScore: 10 викликів draw_text_transformed на кадр на інстанс. */
static void text_size_l1(const GMFontDef *f, const char *s, int *w, int *h, char *buf1, int cap1, int *n1, int *lw1,
                         const char **nx1) {
    char buf[1024];
    int lw, mw = 0, lines = 0;
    const char *nx;
    *n1 = -1;
    if (!*s) { *w = 0; *h = 0; return; }
    while (*s || lines == 0) {
        if (lines == 0 && buf1) { *n1 = next_line(f, s, buf1, cap1, &lw, &nx); *lw1 = lw; *nx1 = nx; }
        else next_line(f, s, buf, sizeof buf, &lw, &nx);
        if (lw > mw) mw = lw;
        lines++;
        if (!*nx) break;
        s = nx;
    }
    *w = mw;
    *h = lines * font_line_height(f);
}
static void text_size(const GMFontDef *f, const char *s, int *w, int *h) {
    int n1, lw1;
    const char *nx1;
    text_size_l1(f, s, w, h, 0, 0, &n1, &lw1, &nx1);
}
static void draw_text_ext(gm_real x, gm_real y, const char *s, gm_real xs, gm_real ys, gm_real angle,
                          const unsigned *cols, gm_real alpha) {
    const GMFontDef *f = font();
    char buf[1024];
    int lw, tw, th, cy, lh, n, i, n1, lw1;
    const char *nx, *nx1;
    gm_real sn, cs;
    sincos_deg(angle, &sn, &cs);
    if (!f) return;
    lh = font_line_height(f);
    /* --opt-off 8192 — перший рядок розбирається вдруге, як раніше */
    if (gm_rt_opt_off & 8192u) { text_size(f, s, &tw, &th); n1 = -1; lw1 = 0; nx1 = 0; }
    else text_size_l1(f, s, &tw, &th, buf, sizeof buf, &n1, &lw1, &nx1);
    cy = s_valign == 1 ? -(th / 2) : s_valign == 2 ? -th : 0;
    while (*s) {
        int left, cx;
        if (n1 >= 0) { n = n1; lw = lw1; nx = nx1; n1 = -1; }   /* перший рядок — уже в buf */
        else n = next_line(f, s, buf, sizeof buf, &lw, &nx);
        left = s_halign == 1 ? -(lw / 2) : s_halign == 2 ? -lw : 0;
        cx = left;
#ifndef _EE
        if (gm_text_hook) {
            char again[sizeof buf];
            const char *q;
            int w;
            s_text_lost = 0;
            next_line(f, s, again, sizeof again, &w, &q);   /* лише щоб порахувати пропуски саме цього рядка */
            gm_text_hook(s_font, buf, n, s_text_lost, left, cy, x, y, xs, ys, sn, cs);
        }
#endif
        for (i = 0; i < n; i++) {
            unsigned char c = (unsigned char)buf[i];
            const short *g;
            int gs = text_glyph(c);
            if (gs >= 0) {
                gm_real xd = (gm_real)cx, yd = (gm_real)cy;
                gm_real rx = xd * xs * cs + yd * ys * sn, ry = yd * ys * cs - xd * xs * sn;
                unsigned white[4] = { 0xFFFFFFu, 0xFFFFFFu, 0xFFFFFFu, 0xFFFFFFu };
                if (gm_rt_opt_off & 8388608u)
                    quad(GM_TEX_SPRITE, gs, 0, 0, 0, (gm_real)gm_sprites[gs].width, (gm_real)gm_sprites[gs].height,
                         x + rx, y + ry, xs, ys, (gm_real)gm_sprites[gs].xorig, (gm_real)gm_sprites[gs].yorig, angle, white, alpha);
                else
                    quad_sc(GM_TEX_SPRITE, gs, 0, 0, 0, (gm_real)gm_sprites[gs].width, (gm_real)gm_sprites[gs].height,
                            x + rx, y + ry, xs, ys, (gm_real)gm_sprites[gs].xorig, (gm_real)gm_sprites[gs].yorig, sn, cs, white, alpha);
                cx += gm_sprites[gs].width;
                continue;
            }
            g = f->glyphs[c];
            gm_real xd = (gm_real)(g[5] + cx), yd = (gm_real)cy;
            gm_real rx = xd * xs * cs + yd * ys * sn, ry = yd * ys * cs - xd * xs * sn;
            unsigned col[4];
            if (cols) {
                gm_real t0 = lw ? (gm_real)(cx - left) / (gm_real)lw : 0;
                gm_real t1 = lw ? (gm_real)(cx - left + g[4]) / (gm_real)lw : 0;
#define LERPC(c1, c2, t) ((unsigned)(((int)((gm_real)((c1) & 255) * (1 - (t)) + (gm_real)((c2) & 255) * (t)) & 0xff) + \
                          ((int)((gm_real)((c1) & 0xff00) * (1 - (t)) + (gm_real)((c2) & 0xff00) * (t)) & 0xff00) + \
                          ((int)((gm_real)((c1) & 0xff0000) * (1 - (t)) + (gm_real)((c2) & 0xff0000) * (t)) & 0xff0000)))
                col[0] = LERPC(cols[0], cols[1], t0);
                col[1] = LERPC(cols[0], cols[1], t1);
                col[2] = LERPC(cols[3], cols[2], t1);
                col[3] = LERPC(cols[3], cols[2], t0);
            } else {
                col[0] = col[1] = col[2] = col[3] = s_color;
            }
            if (g[2] > 0 && g[3] > 0)
            {
                if (gm_rt_opt_off & 8388608u)   /* --opt-off 8388608 — sin / cos на кожен гліф, як раніше */
                    quad(GM_TEX_FONT, s_font, 0, (gm_real)g[0], (gm_real)g[1], (gm_real)g[2], (gm_real)g[3],
                         x + rx, y + ry, xs, ys, 0, 0, angle, col, alpha);
                else
                    quad_sc(GM_TEX_FONT, s_font, 0, (gm_real)g[0], (gm_real)g[1], (gm_real)g[2], (gm_real)g[3],
                            x + rx, y + ry, xs, ys, 0, 0, sn, cs, col, alpha);
            }
            cx += g[4];
        }
        cy += lh;
        s = nx;
    }
}
BI(draw_text) { UNUSED; draw_text_ext(NUM(0), NUM(1), STR(2), 1, 1, 0, 0, s_alpha); return GM_UNDEF; }
BI(draw_text_transformed) { UNUSED; draw_text_ext(NUM(0), NUM(1), STR(2), NUM(3), NUM(4), NUM(5), 0, s_alpha); return GM_UNDEF; }
BI(draw_text_color) {
    unsigned cols[4] = { COL(3), COL(4), COL(5), COL(6) };
    UNUSED;
    draw_text_ext(NUM(0), NUM(1), STR(2), 1, 1, 0, cols, NUM(7));
    return GM_UNDEF;
}
/* раннер 0x54ba0c, 0x54bad4: найменше значення — 1 (порожній рядок); кінцевий «#» рядка не додає. Два окремі виклики text_size
 * — навмисно: зі спільним GCC вбудовує її в гарячу draw_text_ext, і зсуваються 74 гарячі функції (2026-12-28). */
static HM_TAIL GMValue text_dim(int d) { return gm_num((gm_real)(d < 1 && GM_RUN7 ? 1 : d)); }
BI(string_width) { const GMFontDef *f = font(); int w = 0, h = 0; UNUSED; if (f) text_size(f, STR(0), &w, &h); return text_dim(w); }
BI(string_height) { const GMFontDef *f = font(); int w = 0, h = 0; UNUSED; if (f) text_size(f, STR(0), &w, &h); return text_dim(h); }

/* ---- поверхні ---- */
BI(surface_create) { UNUSED; s_cull_valid = -1; return gm_num((gm_real)plat_surface_create(INT(0), INT(1))); }
BI(surface_free) { UNUSED; s_cull_valid = -1; plat_surface_free(INT(0)); return GM_UNDEF; }
BI(surface_exists) { UNUSED; return gm_num((gm_real)plat_surface_exists(INT(0))); }
BI(surface_get_width) { int w = 0, h = 0; UNUSED; plat_surface_size(INT(0), &w, &h); return gm_num((gm_real)w); }
BI(surface_get_height) { int w = 0, h = 0; UNUSED; plat_surface_size(INT(0), &w, &h); return gm_num((gm_real)h); }
BI(surface_get_texture) { UNUSED; return gm_num((gm_real)(100000 + INT(0))); }   /* дескриптор текстури поверхні */
BI(surface_set_target) {
    int id = INT(0), w, h;
    UNUSED;
    if (!plat_surface_size(id, &w, &h)) return GM_UNDEF;
    s_target = id;
    plat_surface_target(id);
    plat_set_view(0, 0, w, h, 0, 0, 0, w, h);
    s_cull_valid = -1;
    return GM_UNDEF;
}
/* Раннер (0x4a2ba8) після скидання ставить порт і проєкцію на все вікно, (0, 0, 1200, 768) без нахилу, а не камеру. У грі від цього залежить
 * одне місце — напис objDateRewind, що проявляється 100 показів у Create (rmRewind): з камерою попередньої кімнати він був поза екраном.
 * Усередині кадру лишається камера: там ціль скидають лише скрипти підлоги, і решта кадру в раннері з'їхала б (objEffectorHouse Draw). */
static HM_TAIL void window_view(void) {
    int w = gm_state.views[0].wport, h = gm_state.views[0].hport;
    plat_set_view(0, 0, w, h, 0, 0, 0, w, h);
}
BI(surface_reset_target) {
    UNUSED;
    s_target = -1;
    plat_surface_target(-1);
    if (!s_in_frame && gm_state.views_enabled) window_view();
    else if (s_cur_view_valid) plat_set_view(s_cv[0], s_cv[1], s_cv[2], s_cv[3], s_cv_angle, s_cv[4], s_cv[5], s_cv[6], s_cv[7]);
    s_cull_valid = -1;
    return GM_UNDEF;
}
static void draw_surf(int id, gm_real l, gm_real t, gm_real w, gm_real h, gm_real x, gm_real y, gm_real xs, gm_real ys,
                      gm_real rot, unsigned color, gm_real alpha, int part) {
    int sw, sh;
    unsigned col[4] = { color, color, color, color };
    if (!plat_surface_size(id, &sw, &sh)) return;
    if (!part) { l = 0; t = 0; w = (gm_real)sw; h = (gm_real)sh; }
    quad(GM_TEX_SURFACE, id, 0, l, t, w, h, x, y, xs, ys, 0, 0, rot, col, alpha);
}
/* sprite_create_from_surface(id, x, y, w, h, precise, transparent, smooth, preload, xorig, yorig) — сигнатура GM 7.0
 * (раннер 0x56d958): ділянка — Round, логічні — arg ≥ 0.5 (transparent — колірний ключ, 0x48c70c); precise / smooth /
 * preload для малювання не потрібні (у HM smooth = 0, а маска знімка ніде не перевіряється). */
BI(sprite_create_from_surface) {
    int k, p;
    UNUSED;
    for (k = 0; k < MAX_DYNSPR && s_dynspr[k].id; k++) {}
    if (k == MAX_DYNSPR) { gm_runtime_error("sprite_create_from_surface: too many sprites"); return gm_num(-1); }
    p = plat_dyn_from_surface(INT(0), INT(1), INT(2), INT(3), INT(4), NUM(6) >= (gm_real)GMLIT(0.5));
    if (p < 0) return gm_num(-1);
    s_dynspr[k].id = gm_sprite_count + s_dyn_next++;
    s_dynspr[k].plat = p;
    s_dynspr[k].w = INT(3);
    s_dynspr[k].h = INT(4);
    s_dynspr[k].xorig = INT(9);
    s_dynspr[k].yorig = INT(10);
    return gm_num((gm_real)s_dynspr[k].id);
}
/* Фон паузи: screen_save("pause.bmp") і одразу sprite_add("pause.bmp", …) (scrXboxEffectorPause та ін.). Раннер пише файл
 * вікна (порт view 1200×768) і читає його спрайтом; тут кадр лишається на боці платформи, а файл — лише ім'я (гра
 * перевіряє file_exists і видаляє його). sprite_add інших файлів у HM немає. Якщо знімка нема (брак VRAM), спрайт
 * усе одно існує, тільки порожній: objPause повертає в гру лише за sprite_exists(global.sprite). */
static char s_shot_name[64];
static int s_shot_plat = -1, s_shot_w, s_shot_h, s_shot_id;   /* s_shot_id — спрайт, якому віддано знімок */
int gm_pause_surf_max = 0;                                    /* hm_pause_surf: більші поверхні — програмні; 0 — підміни немає */
static int s_pause_surf = -1;   /* −2 — паузу вже покинуто через Restart: не створювати до наступної */
HM_TAIL void gm_screen_shot_drop(void) {
    DynSpr *d = s_shot_id ? dyn_of(s_shot_id) : 0;
    if (d) memset(d, 0, sizeof *d);
    if (s_shot_plat >= 0) plat_dyn_free(s_shot_plat);
    s_shot_plat = -1; s_shot_id = 0;
    if (s_pause_surf >= 0) plat_surface_free(s_pause_surf);
    s_pause_surf = -1;
}
BI(screen_save) {
    const char *n = STR(0);
    UNUSED;
    gm_screen_shot_drop();
    snprintf(s_shot_name, sizeof s_shot_name, "%s", n);
    s_shot_w = gm_state.views_enabled && gm_state.views[0].wport > 0 ? gm_state.views[0].wport : gm_state.width;
    s_shot_h = gm_state.views_enabled && gm_state.views[0].hport > 0 ? gm_state.views[0].hport : gm_state.height;
    s_shot_plat = plat_dyn_from_screen(s_shot_w, s_shot_h);
    gm_vfs_put(n, "", 0);
    return GM_UNDEF;
}
BI(sprite_add) {   /* fname, imgnumb, precise, transparent, smooth, preload, xorig, yorig (GM 7.0, 0x56daf0) */
    int k;
    UNUSED;
    if (strcmp(STR(0), s_shot_name) || s_shot_id) { gm_runtime_error("sprite_add: only the last screen_save file is supported"); return gm_num(-1); }
    for (k = 0; k < MAX_DYNSPR && s_dynspr[k].id; k++) {}
    if (k == MAX_DYNSPR) { gm_runtime_error("sprite_add: too many sprites"); return gm_num(-1); }
    s_dynspr[k].id = s_shot_id = gm_sprite_count + s_dyn_next++;
    s_dynspr[k].plat = s_shot_plat;
    s_dynspr[k].w = s_shot_w;
    s_dynspr[k].h = s_shot_h;
    s_dynspr[k].xorig = INT(6);
    s_dynspr[k].yorig = INT(7);
    return gm_num((gm_real)s_shot_id);
}
/* Меню паузи (накладка hud_anchor.py): objPause і objPuzzle щокадру очищають global.surf1 і малюють у неї текст. На рівнях
 * це буває поверхня на всю кімнату (scrFreeSurfaces) — програмна, 22 мс EE на кадр (rmHotelSuite, 30 fps). Тоді — власна
 * поверхня розміром кімнати паузи 400×256 (рендер-ціль GS). Вміст global.surf1 на рівнях ніхто не читає, не
 * перемалювавши (освітлення rmDream*, rmTutorial, rmSequence12c — щокадру). */
/* DEVIATION(D-93): hm_surf_fx(k, гладко, y0, y1) — програмні поверхні, створені далі, зберігати в k разів меншими (PS2: soft_fx.c);
 * y0…y1 — рядки, які видно; k = 1 — як звичайно. Стан гри не залежить: розмір поверхні для гри той самий. */
int gm_surf_fx[4] HM_BSS_TAIL = { 1, 0, 0, 0 };
HM_TAIL BI(hm_surf_fx) {
    int k;
    UNUSED;
    for (k = 0; k < 4; k++) gm_surf_fx[k] = INT(k);
    return GM_UNDEF;
}
BI(hm_pause_surf) {
    int id = INT(0), w, h;
    UNUSED;
    if (!gm_pause_surf_max || s_pause_surf == -2 || !plat_surface_size(id, &w, &h) || w * h <= gm_pause_surf_max) return gm_num((gm_real)id);
    if (s_pause_surf < 0 || !plat_surface_exists(s_pause_surf)) s_pause_surf = plat_surface_create(gm_state.width, gm_state.height);
    return gm_num((gm_real)(s_pause_surf >= 0 ? s_pause_surf : id));
}
HM_TAIL void gm_dyn_sprites_drop(void) {   /* усі спрайти, створені під час гри (Restart у меню паузи) */
    int k;
    gm_screen_shot_drop();
    s_pause_surf = -2;   /* objPause ще домалює цей кадр — інакше поверхня лишилась би у VRAM на весь рівень */
    for (k = 0; k < MAX_DYNSPR; k++) {
        if (!s_dynspr[k].id) continue;
        plat_dyn_free(s_dynspr[k].plat);
        memset(&s_dynspr[k], 0, sizeof s_dynspr[k]);
    }
}
BI(sprite_delete) {   /* у HM — лише динамічні (знімок поверхні, кадр паузи) */
    DynSpr *d = dyn_of(INT(0));
    UNUSED;
    if (!d) return GM_UNDEF;
    if (d->id == s_shot_id) { gm_screen_shot_drop(); return GM_UNDEF; }
    plat_dyn_free(d->plat);
    memset(d, 0, sizeof *d);
    return GM_UNDEF;
}
BI(draw_surface) { UNUSED; draw_surf(INT(0), 0, 0, 0, 0, NUM(1), NUM(2), 1, 1, 0, 0xFFFFFF, 1, 0); return GM_UNDEF; }
BI(draw_surface_ext) { UNUSED; draw_surf(INT(0), 0, 0, 0, 0, NUM(1), NUM(2), NUM(3), NUM(4), NUM(5), COL(6), NUM(7), 0); return GM_UNDEF; }
BI(draw_surface_part_ext) {   /* id, left, top, w, h, x, y, xs, ys, color, alpha */
    UNUSED;
    draw_surf(INT(0), NUM(1), NUM(2), NUM(3), NUM(4), NUM(5), NUM(6), NUM(7), NUM(8), 0, COL(9), NUM(10), 1);
    return GM_UNDEF;
}

/* ---- примітиви з текстурою (draw_primitive_begin_texture / draw_vertex_texture / draw_primitive_end) ---- */
static int s_prim_kind, s_prim_tex, s_nprim;
static GMVert s_prim[1024];
BI(draw_primitive_begin_texture) { UNUSED; s_prim_kind = INT(0); s_prim_tex = INT(1); s_nprim = 0; return GM_UNDEF; }
BI(draw_vertex_texture) {
    int sw = 1, sh = 1;
    UNUSED;
    if (s_nprim >= 1024) return GM_UNDEF;
    if (s_prim_tex >= 100000) plat_surface_size(s_prim_tex - 100000, &sw, &sh);
    s_prim[s_nprim].x = NUM(0);
    s_prim[s_nprim].y = NUM(1);
    s_prim[s_nprim].u = NUM(2) * (gm_real)sw;   /* у GM — 0..1 */
    s_prim[s_nprim].v = NUM(3) * (gm_real)sh;
    s_prim[s_nprim].color = s_color;
    s_prim[s_nprim].alpha = s_alpha;
    s_nprim++;
    return GM_UNDEF;
}
BI(draw_primitive_end) {
    GMVert t[3 * 64];   /* порціями по 64 трикутники (~4.5 КБ на стеку замість 72 КБ при стеку PS2 128 КБ) */
    int n = 0, k;
    UNUSED;
    if (s_prim_tex < 100000) return GM_UNDEF;   /* [?R4] лише текстури поверхонь */
    if (s_prim_kind == 5) {
        for (k = 2; k < s_nprim; k++) {
            t[n++] = s_prim[k - 2]; t[n++] = s_prim[k - 1]; t[n++] = s_prim[k];
            if (n == 3 * 64) { plat_draw_tex_tris(GM_TEX_SURFACE, s_prim_tex - 100000, 0, t, n); n = 0; }
        }
    } else if (s_prim_kind == 6) {
        for (k = 2; k < s_nprim; k++) {
            t[n++] = s_prim[0]; t[n++] = s_prim[k - 1]; t[n++] = s_prim[k];
            if (n == 3 * 64) { plat_draw_tex_tris(GM_TEX_SURFACE, s_prim_tex - 100000, 0, t, n); n = 0; }
        }
    } else if (s_prim_kind == 4) {
        for (k = 0; k + 2 < s_nprim; k += 3) {
            t[n++] = s_prim[k]; t[n++] = s_prim[k + 1]; t[n++] = s_prim[k + 2];
            if (n == 3 * 64) { plat_draw_tex_tris(GM_TEX_SURFACE, s_prim_tex - 100000, 0, t, n); n = 0; }
        }
    }
    if (n) plat_draw_tex_tris(GM_TEX_SURFACE, s_prim_tex - 100000, 0, t, n);
    return GM_UNDEF;
}

/* ---- тайли ---- */
BI(tile_layer_hide) { int d = INT(0), k; UNUSED; for (k = 0; k < s_ntiles; k++) if (s_tiles[k].d.depth == d) s_tiles[k].visible = 0; s_tile_gen++; return GM_UNDEF; }
BI(tile_layer_show) { int d = INT(0), k; UNUSED; for (k = 0; k < s_ntiles; k++) if (s_tiles[k].d.depth == d) s_tiles[k].visible = 1; s_tile_gen++; return GM_UNDEF; }
BI(tile_layer_find) {
    int d = INT(0), k;
    gm_real x = NUM(1), y = NUM(2);
    UNUSED;
    for (k = 0; k < s_ntiles; k++) {
        const GMTileDef *t = &s_tiles[k].d;
        if (s_tiles[k].alive && t->depth == d && x >= (gm_real)t->x && x < (gm_real)(t->x + t->width) &&
            y >= (gm_real)t->y && y < (gm_real)(t->y + t->height)) return gm_num((gm_real)t->id);
    }
    return gm_num(-1);
}
BI(tile_exists) { int id = INT(0), k; UNUSED; for (k = 0; k < s_ntiles; k++) if (s_tiles[k].alive && s_tiles[k].d.id == id) return gm_num(1); return gm_num(0); }
BI(tile_delete) { int id = INT(0), k; UNUSED; for (k = 0; k < s_ntiles; k++) if (s_tiles[k].d.id == id) s_tiles[k].alive = 0; s_tile_gen++; return GM_UNDEF; }

/* ---- дисплей ---- */
/* DEVIATION(D-48): розмір дисплея — розмір порту view (1200×768 у HM), а не монітора ПК */
BI(display_get_width) { UNUSED; return gm_num((gm_real)(gm_state.views_enabled ? gm_state.views[0].wport : gm_state.width)); }
BI(display_get_height) { UNUSED; return gm_num((gm_real)(gm_state.views_enabled ? gm_state.views[0].hport : gm_state.height)); }

/* ---- інтерфейс біля видимого краю (DEVIATION(D-80), накладка tools/gmlc/hud_anchor.py) ----
 * Режим екрана PS2, що обрізає край картинки, дає gm_hud_crop (пікселі світу, обрізані зліва / згори / справа / знизу).
 * hm_anchor зсуває проєкцію наступних малювань рівно на обрізане: відступ від видимого краю — як в оригіналі від краю
 * view; масштаб 1, зсув цілий. Без обрізання (решта режимів, ПК) — нічого. HM_TAIL: код не зсуває решту. */
int (*gm_hud_crop)(int m[4]) HM_BSS_TAIL = 0;   /* 0 — обрізання немає */
void (*gm_hud_xform)(gm_real dx, gm_real dy, gm_real k, gm_real cx, gm_real cy) HM_BSS_TAIL = 0;
static HM_TAIL int hud_on(int m[4]) { return gm_hud_crop && gm_hud_xform && gm_hud_crop(m); }
static HM_TAIL void hud_apply(int dx, int dy, gm_real k, gm_real cx, gm_real cy) {
    gm_hud_xform((gm_real)dx, (gm_real)dy, k, cx, cy);
    s_cull_valid = -1;
}
#define BIT(n) HM_TAIL GMValue gmb_##n(GMCtx *ctx, int argc, const GMValue *argv)
/* DEVIATION(D-78): у 240p (обрізано 7 / 8) перші й останні ≈ 8 рядків ховає рамка ТВ. Край для плашок бою та стрілки захоплення — не
 * ближчий, ніж у режимі 2× (16 / 15 пікселів view): там 448 із 480 рядків, решта — поля (автор, 2026-12-21 і 2026-12-22) */
static HM_TAIL void tv_safe(int m[4]) {
    if (m[1] < 16) m[1] = 16;
    if (m[3] < 15) m[3] = 15;
}
/* v = ±2 — плашки бою (рахунок, патрони, підказка): від межі tv_safe і в масштабі «видима ширина / ширина view» (320 / 399 = 0.8) відносно
 * свого краю. DEVIATION(D-80): автор, 2026-12-22 — «трохи зменшити плашки»: на обрізаному екрані вони займали на чверть більшу частку,
 * ніж в оригіналі; тепер — ту саму. */
BIT(hm_anchor) {
    int m[4], h = INT(0), v = INT(1), on = hud_on(m);
    gm_real k = 1, w = (gm_real)gm_state.views[0].wview;
    UNUSED;
    if (!on) return GM_UNDEF;
    if (v > 1 || v < -1) { tv_safe(m); k = (gm_real)(gm_state.views[0].wview - m[0] - m[2]) / w; }
    hud_apply(h < 0 ? m[0] : h > 0 ? -m[2] : 0, v < 0 ? m[1] : v > 0 ? -m[3] : 0, k,
              h < 0 ? 0 : h > 0 ? w : w * (gm_real)GMLIT(0.5), v < 0 ? 0 : (gm_real)gm_state.views[0].hview);
    return GM_UNDEF;
}
/* Портрет у діалозі: як hm_anchor(1, 1) — стоїть на нижній смузі. DEVIATION(D-80): телефон (64×192, решта — до 120) заходить на смугу з
 * текстом: у грі екран на 80 пікселів ширший, і текст до нього не дістає, а тут рядки лягали поверх слухавки. Тому він вищий на 24:
 * низ слухавки (127.5 + 88) — над літерами першого рядка (196.5 + 5.5, у репліки з трьох рядків — на 9 вище). Край обрізає лише антену. */
BIT(hm_anchor_face) {
    int m[4], spr = INT(0);
    UNUSED;
    if (hud_on(m)) hud_apply(-m[2], -m[3] - (spr_ok(spr) && gm_sprites[spr].height > 150 ? 24 : 0), 1, 0, 0);
    return GM_UNDEF;
}
/* Написи, які не вміщуються у видиму ширину (vis), — рішення за видом:
 *  репліки — перенос по словах (hm_line), назви частин — щільніші літери (hm_tight), рядки титрів — перенос
 *  (hm_fit_text); решта — масштаб (hm_fit_scale): назва меню й назви глав, яким інакше не вміститися (рішення автора
 *  2026-12-19 щодо назви меню), і написи, що їх гра й так масштабує. */
static HM_TAIL int hud_vis(const int m[4]) { return gm_state.views[0].wview - m[0] - m[2]; }
static HM_TAIL int hud_width(const char *s) {
    const GMFontDef *f = font();
    int w = 0, h = 0;
    if (f) text_size(f, s, &w, &h);
    return w;
}
/* Напис s поточним шрифтом, лівий край — x світу: від видимого лівого краю, як hm_anchor(-1, 0), але не далі, ніж
 * щоб правий край лишився за 4 пікселі до видимого (меню масок: «Unavailable» — 183 пікселі, решта — до 130). */
BIT(hm_anchor_fit) {
    int m[4], d, mx;
    UNUSED;
    if (!hud_on(m)) return GM_UNDEF;
    d = m[0];
    mx = gm_state.views[0].wview - m[2] - 4 - INT(0) - hud_width(STR(1));
    if (d > mx) d = mx > 0 ? mx : 0;
    hud_apply(d, 0, 1, 0, 0);
    return GM_UNDEF;
}
/* Перенос по словах: рядки (межі «#» лишаються) не ширші за mx. → кількість рядків; out — не коротший за strlen(s) + 1 */
static HM_TAIL int hud_wrap(char *out, const char *s, int mx) {
    char *line = out, *space = 0, *p = out;
    int n = 1;
    for (;; s++) {
        if (*s == ' ' || *s == '#' || !*s) {
            *p = 0;
            if (space && hud_width(line) > mx) { *space = '#'; line = space + 1; n++; }
            space = *s == ' ' ? p : 0;
            if (*s == '#') { line = p + 1; n++; }
        }
        *p++ = *s;
        if (!*s) return n;
    }
}
#define HUD_TALK_PAD 20   /* видима ширина − відступ гри 15 зліва − 5 справа = 300 */
static HM_TAIL int hud_talk_wide(const int m[4], const char *a, const char *b) {
    int lim = hud_vis(m) - HUD_TALK_PAD;
    return hud_width(a) > lim || hud_width(b) > lim;
}
static HM_TAIL char *hud_talk(const int m[4], const char *a, const char *b, int *lines) {
    size_t na = strlen(a), nb = strlen(b), n = nb ? na + nb + 1 : na;   /* рівно strlen: збирач рядків (gm_str_gc_end) крокує за ним */
    char *t = gm_str_alloc(n), *o = gm_str_alloc(n);
    if (!t || !o) return 0;
    memcpy(t, a, na + 1);
    if (nb) { t[na] = ' '; memcpy(t + na + 1, b, nb + 1); }
    *lines = hud_wrap(o, t, hud_vis(m) - HUD_TALK_PAD);
    return o;
}
/* Репліка (два рядки від x = 15.5, від низу 57 і 39): лівий нижній край. join = 1 — рядки одного речення: якщо котрийсь
 * не вміщується, hm_line переносить їх разом (до 3 рядків), блок — на 9 пікселів вище (середина та сама). join = 0 —
 * питання, які обирають окремо: надто довге — масштаб. */
BIT(hm_anchor_text) {
    const char *a = STR(0), *b = STR(1);
    int m[4], w, n = 0, vis;
    UNUSED;
    if (!hud_on(m)) return GM_UNDEF;
    vis = hud_vis(m);
    if (INT(2)) {
        if (hud_talk_wide(m, a, b)) hud_talk(m, a, b, &n);
        hud_apply(m[0], -m[3] - (n > 2 ? 9 : 0), 1, 0, 0);
        return GM_UNDEF;
    }
    w = hud_width(a);
    n = hud_width(b);
    if (n > w) w = n;
    if (w + 20 <= vis) hud_apply(m[0], -m[3], 1, 0, 0);
    else if (w + 8 <= vis) hud_apply(m[0] + (vis - w) / 2 - 15, -m[3], 1, 0, 0);
    else hud_apply(m[0] - 11, -m[3], (gm_real)(vis - 8) / (gm_real)w, 15, (gm_real)(gm_state.views[0].hview - 39));
    return GM_UNDEF;
}
/* Рядок n (1 / 2) репліки з рядків a, b: перенесений текст — увесь у першому, другий порожній */
BIT(hm_line) {
    int m[4], n, k = INT(0) == 2 ? 2 : 1;
    GMValue v;
    UNUSED;
    if (!hud_on(m) || !hud_talk_wide(m, STR(1), STR(2))) return argv[k];
    v.r = 0;
    v.s = k == 1 ? hud_talk(m, STR(1), STR(2), &n) : "";
    return v.s ? v : argv[k];
}
/* Наступні малювання — з масштабом, за якого напис шириною w вміщується в безпечну зону ТВ (90 %: по 16 пікселів світу з
 * боків), відносно (cx, cy); вміщується з полями 8 — масштаб 1. v — як у hm_anchor (зсув до низу / верху). */
BIT(hm_fit_scale) {
    int m[4], v = INT(3), vis;
    gm_real k = 1;
    UNUSED;
    if (!hud_on(m)) {   /* D-101: увесь view, але переклад ширший і за нього («(УТРИМУЙТЕ ПІД ЧАС КАТСЦЕНИ)» — 441) */
        if (!gm_lang || gm_lang_own || !gm_hud_xform || NUM(0) <= (gm_real)(gm_state.views[0].wview - 8)) return GM_UNDEF;
        m[0] = m[1] = m[2] = m[3] = 0;
    }
    vis = hud_vis(m);
    if (NUM(0) > (gm_real)(vis - 16)) k = (gm_real)(vis - 32) / NUM(0);   /* назва меню 362 → 0.795 */
    hud_apply(0, v < 0 ? m[1] : v > 0 ? -m[3] : 0, k, NUM(1), NUM(2));
    return GM_UNDEF;
}
/* D-93: довгий список титрів (90 рядків, 1200 літер) — двічі на кадр. hm_text_lines(x, y, s) — те саме, що draw_text(x, y, s), але рядки
 * далі ніж TEXT_FAR від видимого пропускаються цілком, а не по літері; hm_text_height(s) — те саме, що string_height(s), без ширин.
 * Рядки — лише через '#'; інші роздільники або '\\#' — звичайний шлях. Малює й міряє через gmb_*: новий виклик статичних draw_text_ext /
 * text_size змусив GCC розкласти їх інакше, і гарячий код зсувався (nmcmp: 82 функції). */
#define TEXT_FAR 32
static HM_TAIL int text_plain(const char *s) { return !strpbrk(s, "\\\r\n"); }
BIT(hm_text_lines) {
    const GMFontDef *f = font();
    const char *s = STR(2), *e;
    gm_real y = NUM(1);
    char buf[256];
    int lh, cy = 0, va = s_valign, th;
    GMValue a[3] = { argv[0], argv[1], { 0, buf } };   /* x, y рядка, рядок */
    if (!f) return GM_UNDEF;
    if (s_cull_valid < 0) s_cull_valid = plat_cull_rect(&s_cx0, &s_cy0, &s_cx1, &s_cy1);
    if (s_cull_valid != 1 || !text_plain(s)) return gmb_draw_text(ctx, argc, argv);
    lh = font_line_height(f);
    if (va) { th = (int)gmb_string_height(ctx, 1, argv + 2).r; cy = va == 1 ? -(th / 2) : -th; }
    s_valign = 0;
    for (; *s; s = *e ? e + 1 : e, cy += lh) {
        gm_real ly = y + (gm_real)cy;
        size_t n;
        e = strchr(s, '#');
        if (!e) e = s + strlen(s);
        n = (size_t)(e - s);
        if (!n || ly + (gm_real)(lh + TEXT_FAR) < s_cy0 || ly - (gm_real)TEXT_FAR > s_cy1) continue;
        if (n >= sizeof buf) n = sizeof buf - 1;
        memcpy(buf, s, n);
        buf[n] = 0;
        a[1] = gm_num(ly);
        gmb_draw_text(ctx, 3, a);
    }
    s_valign = va;
    return GM_UNDEF;
}
BIT(hm_text_height) {
    const GMFontDef *f = font();
    const char *s = STR(0);
    int n = 1;
    if (!f || !*s || !text_plain(s)) return gmb_string_height(ctx, argc, argv);
    for (; (s = strchr(s, '#')) != 0 && s[1]; s++) n++;   /* '#' наприкінці нового рядка не дає (text_size) */
    return gm_num((gm_real)(n * font_line_height(f)));
}
/* Малювання поверх гри (card.c: значок збереження, повідомлення): view 399×255 на весь порт 1200×768, як у рівнях, звичайне змішування. */
HM_TAIL void gm_draw_over(int on) {
    static struct { unsigned color; gm_real alpha; int font, halign, valign, view; } o HM_BSS_TAIL;
    if (on) {
        o.view = on == 1;
        o.color = s_color; o.alpha = s_alpha; o.font = s_font; o.halign = s_halign; o.valign = s_valign;
        s_alpha = 1;
        if (!o.view) return;
        plat_set_view(0, 0, 399, 255, 0, 0, 0, 1200, 768);
        plat_set_blend(5, 6);
        plat_set_fog(0, 0);
    } else {
        s_color = o.color; s_alpha = o.alpha; s_font = o.font; s_halign = o.halign; s_valign = o.valign;
        if (!o.view) return;
        if (s_cur_view_valid) plat_set_view(s_cv[0], s_cv[1], s_cv[2], s_cv[3], s_cv_angle, s_cv[4], s_cv[5], s_cv[6], s_cv[7]);
    }
    s_cull_valid = -1;
}
/* На скільки пікселів зменшити крок літер (напис із n літер шириною w малюється по літері), щоб лишились поля 8 */
static HM_TAIL int tight_step(int w, int n) {
    int m[4], over;
    if (!hud_on(m) || n < 2) return 0;
    over = w - (hud_vis(m) - 16);
    return over > 0 ? (over + n - 2) / (n - 1) : 0;
}
BIT(hm_tight) { UNUSED; return gm_num((gm_real)tight_step(INT(0), INT(1))); }
/* DEVIATION(D-101): назва частини у два рядки — «ЧАСТИНА#ДРУГА» (402 пікселі в один рядок не вміщуються; рішення автора 2026-12-29). Гра малює її
 * по літері від лівого краю, тож '#' сам рядка не починає. Англійські назви без '#': обидві функції повертають те, що було.
 *  hm_row_x(s, i, x, cx) — x літери i напису s: на початку рядка — лівий край рядка, відцентрованого відносно cx, далі — той самий x;
 *  hm_row_y(s, i)        — зсув її рядка по вертикалі (крок — висота рядка шрифту, як у draw_text); рядок один — 0. */
static HM_TAIL int row_at(const char *s, int i, int *a, int *n, int *rows) {   /* → номер рядка з літерою i; a, n — його початок і довжина */
    int k, r = 0, from = 0;
    *rows = 1; *a = 0; *n = 0;
    for (k = 0; s[k]; k++) if (s[k] == '#') ++*rows;
    for (k = 0; s[k] && k < i; k++) if (s[k] == '#') { r++; from = k + 1; }
    *a = from;
    while (s[from + *n] && s[from + *n] != '#') ++*n;
    return r;
}
BIT(hm_row_x) {
    const char *s = STR(0);
    char b[128];
    int i = INT(1), a, n, rows;
    UNUSED;
    row_at(s, i, &a, &n, &rows);
    if (rows < 2 || i != a || n >= (int)sizeof b) return gm_num(NUM(2));
    memcpy(b, s + a, (size_t)n);
    b[n] = 0;
    n = n > 1 ? tight_step(hud_width(s), (int)strlen(s)) * (n - 1) : 0;   /* крок літер — той самий, що дає hm_tight усьому напису */
    return gm_num(NUM(3) - (gm_real)(hud_width(b) - n) * (gm_real)GMLIT(0.5));
}
BIT(hm_row_y) {
    int a, n, rows, r = row_at(STR(0), INT(1), &a, &n, &rows), h;
    GMValue one = { 0, "I" };
    UNUSED;
    if (rows < 2) return gm_num((gm_real)0);
    h = (int)gmb_string_height(ctx, 1, &one).r;   /* не font_line_height: ще один її виклик — і GCC зсуває 73 гарячі функції (nmcmp) */
    return gm_num((gm_real)(r * h - rows * h / 2 + h / 2));   /* літера малюється з valign = center: верх на h / 2 вище */
}
BIT(hm_fit_text) {
    int m[4];
    GMValue v;
    char *o;
    UNUSED;
    if (!hud_on(m) || hud_width(STR(0)) <= hud_vis(m) - 16) return argv[0];
    o = gm_str_alloc(strlen(STR(0)));
    if (!o) return argv[0];
    hud_wrap(o, STR(0), hud_vis(m) - 16);
    v.r = 0;
    v.s = o;
    return v;
}
/* DEVIATION(D-80, D-105): велика назва бонусу (objScoreDetails) — правий край на x, правий низ, як hm_anchor(1, 1); ширша за видиме (w — разом із
 * шарами; «PRESSURE PICKUP» — 403 пікселі, перекладом — до 660) — зменшена відносно (x, y): гра й так малює її зі змінним масштабом */
BIT(hm_anchor_right) {
    int m[4], room;
    gm_real k = 1;
    UNUSED;
    if (!hud_on(m)) {
        if (!gm_lang || gm_lang_own || !gm_hud_xform) return GM_UNDEF;
        m[0] = m[1] = m[2] = m[3] = 0;
    }
    room = INT(0) - m[0] - m[2] - 8;
    if (NUM(2) > (gm_real)room) k = (gm_real)room / NUM(2);
    hud_apply(-m[2], -m[3], k, NUM(0), NUM(1));
    return GM_UNDEF;
}
BIT(hm_rows) { int m[4]; UNUSED; return argv[hud_on(m) && m[1] + m[3] > 0 ? 1 : 0]; }

/* Огляд з кнопкою (D-87, накладка updated.py: _look): hm_look_x / hm_look_y(зсув, factor) → зсув · factor. В Updated найбільший зсув
 * (32767 · 0.006 = 196.6 і 32767 · 0.004 = 131.1) — майже половина view (199.5 і 127.5): гравець стоїть на самому краю екрана. DEVIATION(D-87):
 * режим, що обрізає край (D-80, ціле 2×), ховав би його зовсім, тому зсув обмежено. Угору й униз — тією самою часткою видимого:
 * 131.1 · 224 / 255 = 115.1. Убік — половина видимого + 5 = 165 (автор, 2026-12-20: «по бокам трохи збільши»): камера спиняється за 4–5
 * пікселів до точки (крок — 0.1 відстані, view ціле), тож центр гравця — рівно на видимому краю. Без обрізання — числа порту.
 * З маскою 7 (factor 2) гравець і в порту за краєм — не обмежується.
 * Камера — стан гри, тож обрізане входить у запис вводу (рядок V). */
int gm_look_crop[2] HM_BSS_TAIL = { -1, -1 };   /* -1 — питати платформу; інакше — із запису, що відтворюється (input_record.c) */
int gm_look_side HM_BSS_TAIL = GM_LOOK_SIDE;    /* GM_LOOK_SIDE_OLD — запис до 2026-12-20 (play10, play11): і вбік — частка видимого */
HM_TAIL int gm_look_crop_now(int axis) {
    int m[4];
    return gm_look_crop[axis] >= 0 ? gm_look_crop[axis] : gm_hud_crop && gm_hud_crop(m) ? m[axis] + m[axis + 2] : 0;
}
static HM_TAIL GMValue look(int axis, gm_real max, gm_real v, gm_real factor) {
    gm_real size = (gm_real)(axis ? gm_state.views[0].hview : gm_state.views[0].wview), crop = (gm_real)gm_look_crop_now(axis);
    if (factor == 1 && crop > 0 && crop < size) {
        gm_real part = max * (size - crop) / size, side = (size - crop) * 0.5f + (gm_real)gm_look_side;
        max = axis || gm_look_side == GM_LOOK_SIDE_OLD ? part : side < max ? side : max;
        if (v > max) v = max; else if (v < -max) v = -max;
    }
    return gm_num(v * factor);
}
/* Puzzle (накладка hud_anchor.py: puzzle_*). 1 — комірки у два рядки: DEVIATION(D-80): рядок із 16 комірок (x = 30…370) ширший за видимі 320
 * пікселів, і крайні не видно — фразу не зібрати. «I WAS BORN» / «IN THE USA» — по 8 літер, масштаб 1. Комірки й курсор — стан гри, тож
 * обрізання — те, що записано разом із вводом (gm_look_crop_now), а записи до версії 11 — з одним рядком. */
BIT(hm_puzzle_rows) { UNUSED; return gm_num(gm_pad_layout == GM_LAYOUT_PS && gm_upd_clear && gm_look_crop_now(0) > 0 ? (gm_real)1 : (gm_real)0); }
BIT(hm_look_x) { UNUSED; return look(0, 32767.0f * 0.006f, NUM(0), NUM(1)); }
BIT(hm_look_y) { UNUSED; return look(1, 32767.0f * 0.004f, NUM(0), NUM(1)); }

/* Стрілка на краю екрана до захопленої цілі (D-87, накладка updated.py: AIM_*; реверс — docs/UPDATED_PORT.md, «Огляд і захоплення цілі»).
 * hm_lock_arrow(x, y): ціль за межами екрана — sprOffscreenLock порту в точці, де лінія від неї до центра перетинає край, вістрям назовні
 * (кут = напрямок − 90: спрайт дивиться вгору), у проєкції view без повороту. DEVIATION(D-80): край — видимий, а не край view, якщо
 * режим екрана його обрізає. */
static HM_TAIL int spr_named(const char *name) {
    int k;
    for (k = 0; k < gm_sprite_count; k++) if (gm_sprites[k].name && !strcmp(gm_sprites[k].name, name)) return k;
    return -1;
}
static int s_lock_spr HM_BSS_TAIL = -2;
BIT(hm_lock_arrow) {
    const GMViewDef *v = &gm_state.views[0];
    int m[4];
    float cx, cy, hw, hh, dx = (float)NUM(0), dy = (float)NUM(1), kx, ky;
    UNUSED;
    if (s_lock_spr == -2) s_lock_spr = spr_named("sprUpdOffscreenLock");
    if (!gm_hud_crop || !gm_hud_crop(m)) m[0] = m[1] = m[2] = m[3] = 0;
    else tv_safe(m);   /* DEVIATION(D-78) */
    hw = (float)(v->wview - m[0] - m[2]) * 0.5f;
    hh = (float)(v->hview - m[1] - m[3]) * 0.5f;
    cx = (float)(v->xview + m[0]) + hw;
    cy = (float)(v->yview + m[1]) + hh;
    dx -= cx; dy -= cy;
    kx = fabsf(dx) / hw; ky = fabsf(dy) / hh;
    if (ky > kx) kx = ky;
    if (kx <= 1.0f || !spr_ok(s_lock_spr)) return GM_UNDEF;   /* на екрані */
    plat_set_projection((gm_real)v->xview, (gm_real)v->yview, (gm_real)v->wview, (gm_real)v->hview, 0);
    s_cull_valid = -1;
    gm_draw_sprite_ext(s_lock_spr, 0, (gm_real)(cx + dx / kx), (gm_real)(cy + dy / kx), 1, 1,
                       gm_point_direction(0, 0, (gm_real)dx, (gm_real)dy) - 90, 0xFFFFFFu, 1);
    plat_set_projection((gm_real)v->xview, (gm_real)v->yview, (gm_real)v->wview, (gm_real)v->hview, gm_state.view_angle[0] * s_tilt);
    s_cull_valid = -1;
    return GM_UNDEF;
}

/* DEVIATION(D-94): заставка Abstraction Games після Devolver — друга фаза objDevolver (накладка updated.py: LOGO_EVENTS). Лише в розкладці PS
 * і коли її ввімкнула платформа (gm_upd_logo): вона додає 128 кадрів, тож записи без рядка L та запуски з --goto йдуть без неї. */
int gm_upd_logo HM_BSS_TAIL = 0;
static int s_logo HM_BSS_TAIL = -1;   /* спрайт другої фази; -1 — перша */
BIT(hm_logo_sprite) { UNUSED; return s_logo >= 0 ? gm_num((gm_real)s_logo) : argv[0]; }
BIT(hm_logo_next) {
    int k = s_logo < 0 && gm_upd_logo && gm_pad_layout == GM_LAYOUT_PS ? spr_named("sprUpdAbstraction") : -1;
    UNUSED;
    s_logo = spr_ok(k) ? k : -1;   /* спрайта немає (дані без WAD порту) — одразу далі */
    return gm_num((gm_real)(s_logo >= 0));
}
