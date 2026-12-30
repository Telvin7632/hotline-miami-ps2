/*
 * cowmask.c — маска 26, Рассел («Raging Bull»): у Steam-версії її немає, у порту — лише на PlayStation (D-99, реверс HotlineGL.exe:
 * docs/UPDATED_PORT.md, «Маска 26»). Поки вона на гравцеві, спрайти й плитки чорно-білі (шейдер CowMaskFP порту), кров та інтерфейс —
 * кольорові, а замість рядків розгортки — шум.
 *
 * Шейдера в GS немає, але в цьому режимі кожен спрайт або завжди сірий, або завжди кольоровий. Тож крива застосовується до палітри, коли
 * текстура розпаковується (gm_cow_pixels), а плитки беруть готові сірі копії фонів (pack_data.py). Кадр від цього не дорожчий.
 * DEVIATION(D-99): шейдер рахує криву від (текстура × колір вершини), тут — крива текстури × крива кольору. Для білого й чорного
 * кольору та для білих текселів (кулі, іскри) це те саме; для решти сірий відтінок трохи інший.
 */
#include <string.h>

#include "gm_platform.h"
#include "hm_tail.h"
#include "rt.h"

#define MASK_COW 26
int gm_cow_on HM_BSS_TAIL = 0;

/* Кольорові спрайти exe — перелік порту (0x41c290): кров, обличчя, літери, інтерфейс */
static const short s_color_spr[][2] = {
    { 74, 74 }, { 80, 82 }, { 86, 86 }, { 90, 90 }, { 105, 106 }, { 165, 166 }, { 172, 172 }, { 183, 184 }, { 200, 200 }, { 218, 218 },
    { 268, 268 }, { 300, 300 }, { 391, 391 }, { 420, 420 }, { 435, 435 }, { 448, 448 }, { 548, 548 }, { 557, 558 }, { 563, 563 },
    { 656, 656 }, { 665, 665 }, { 695, 695 }, { 732, 732 }, { 741, 741 }, { 823, 823 }, { 850, 850 }, { 970, 970 }, { 979, 980 },
    { 982, 982 }, { 1121, 1121 }, { 1139, 1139 }, { 1176, 1176 }, { 1214, 1214 }, { 1216, 1216 }, { 1236, 1236 }, { 1250, 1250 },
    { 1253, 1253 }, { 1255, 1255 }, { 1265, 1270 }, { 1276, 1276 }, { 1306, 1306 }, { 1310, 1319 }, { 1342, 1369 }, { 1371, 1371 },
    { 1384, 1384 }, { 1397, 1398 }, { 1452, 1452 },
};
static HM_TAIL int find_spr(const char *name) {
    int k;
    for (k = gm_sprite_count - 1; k >= 0; k--) if (gm_sprites[k].name && !strcmp(gm_sprites[k].name, name)) return k;
    return -1;
}
/* спрайти накладки (sprUpd…) — значки, стрілка, шум — кольорові, як у порту; крім самої маски */
static HM_TAIL int is_grey(int spr) {
    unsigned k;
    if (spr < 0 || spr >= gm_sprite_count || !gm_sprites[spr].name) return 0;
    if (!strncmp(gm_sprites[spr].name, "sprUpd", 6)) return !strcmp(gm_sprites[spr].name, "sprUpdCowMask");
    for (k = 0; k < sizeof s_color_spr / sizeof s_color_spr[0]; k++) if (spr >= s_color_spr[k][0] && spr <= s_color_spr[k][1]) return 0;
    return 1;
}
/* t = 0.3 r + 0.59 g + 0.11 b; 0.15 t / (0.15 − t + 1); те саме — overlay_assets.py: cow_level (копії фонів) */
static HM_TAIL unsigned level(unsigned c) {
    unsigned t = 30u * (c & 255u) + 59u * ((c >> 8) & 255u) + 11u * ((c >> 16) & 255u);   /* t · 25500 */
    unsigned d = 29325u - t, w = (153u * t + 2u * d) / (4u * d);                          /* · 255 із заокругленням, у цілих */
    return w | w << 8 | w << 16;
}
/* розпакована палітра (T8) або пікселі (CT32) спрайта, 0xAABBGGRR; альфа не змінюється */
HM_TAIL void gm_cow_pixels(int kind, int spr, unsigned *px, unsigned long n) {
    unsigned long k;
    if (!gm_cow_on || kind != GM_TEX_SPRITE || !is_grey(spr)) return;
    for (k = 0; k < n; k++) px[k] = (px[k] & 0xFF000000u) | level(px[k]);
}
HM_TAIL unsigned gm_cow_tint(int spr, unsigned color) {
    color &= 0xFFFFFFu;
    return !gm_cow_on || color == 0xFFFFFFu || !color || !is_grey(spr) ? color : level(color);
}
/* злитий шлях спрайта платформи (gm_sprite_fast) — з кольором режиму; підставляється лише на час режиму */
static int (*s_fast)(int, int, const GMSpriteQuad *) HM_BSS_TAIL;
static HM_TAIL int fast_cow(int spr, int frame, const GMSpriteQuad *q) {
    GMSpriteQuad c;
    if (q->color == 0xFFFFFFu || !q->color) return s_fast(spr, frame, q);
    c = *q;
    c.color = gm_cow_tint(spr, q->color);
    return s_fast(spr, frame, &c);
}

static int s_g_index HM_BSS_TAIL = 0, s_g_on HM_BSS_TAIL = 0;   /* global.maskindex, global.maskon; 0 — ще не шукали */
static HM_TAIL int global_var(const char *name) {
    int k;
    for (k = GM_GLOBAL_BUILTIN_COUNT; k < GM_GLOBAL_VAR_COUNT; k++) if (gm_global_var_names[k] && !strcmp(gm_global_var_names[k], name)) return k;
    return -1;
}
static HM_TAIL int cow_now(void) {
    if (!s_g_index) { s_g_index = global_var("maskindex"); s_g_on = global_var("maskon"); }
    return s_g_index > 0 && s_g_on > 0 && gm_global_is_set(s_g_index) && gm_global_is_set(s_g_on) && gm_gget(s_g_index).r == MASK_COW && gm_truthy(gm_gget(s_g_on));
}
/* колір плитки в режимі: сірий, з глибиною > 0 — ще й інверсія (overlay_assets.py: cow_background). Плиток багато, кольорів мало */
HM_TAIL unsigned gm_cow_tile(unsigned c, int invert) {
    static struct { unsigned c, w; } memo[256] HM_BSS_TAIL;
    unsigned h = ((c & 0xFFFFFFu) * 2654435761u) >> 24, w;
    if (memo[h].c != (c | 0xFF000000u)) { memo[h].c = c | 0xFF000000u; memo[h].w = level(c); }
    w = memo[h].w;
    if (invert && (w & 255u) < 128u) w ^= 0xFFFFFFu;
    return (c & 0xFF000000u) | w;
}
static HM_TAIL int set_mode(int on) {
    if (on == gm_cow_on) return 0;
    gm_cow_on = on;
    if (on) { if (gm_sprite_fast) { s_fast = gm_sprite_fast; gm_sprite_fast = fast_cow; } }
    else if (gm_sprite_fast == fast_cow) gm_sprite_fast = s_fast;
    gm_draw_tiles_cow();
    plat_textures_reload();
    return 1;
}
/* Підлога. Порт малює плитки щокадру (tile_layer_*, screen_redraw у ньому порожні), а тут, як в exe, вони один раз лягають на
 * global.surf3 (scrSurfaceTiles) разом із написами й кров'ю. Тож зміна режиму міняє на поверхні лише пікселі, які досі дорівнюють
 * пікселю плитки в цьому місці; намальоване зверху лишається. */
static int s_bake_room HM_BSS_TAIL = -1, s_bake_on HM_BSS_TAIL = 0, s_g_surf HM_BSS_TAIL = 0;
static HM_TAIL void floor_swap(int x, int y, int w, int h, unsigned *from, unsigned *to) {
    if (gm_cow_on) gm_draw_floor(x, y, w, h, from, to); else gm_draw_floor(x, y, w, h, to, from);
}
/* Перед кадром: маску одягнено чи знято — розпаковані спрайти вже не ті */
HM_TAIL void gm_cow_frame(void) {
    if (!set_mode(cow_now())) return;
    if (!s_g_surf) s_g_surf = global_var("surf3");
    if (s_bake_room != gm_state.room || s_bake_on == gm_cow_on || s_g_surf < 0 || !gm_global_is_set(s_g_surf)) return;
    plat_surface_recolor(gm_round_int(gm_gget(s_g_surf).r), floor_swap);
    s_bake_on = gm_cow_on;
}

#define BI(name) HM_TAIL GMValue gmb_##name(GMCtx *ctx, int argc, const GMValue *argv)
#define UNUSED (void)ctx, (void)argc, (void)argv
GMValue gmb_draw_set_blend_mode(GMCtx *, int, const GMValue *);
GMValue gmb_d3d_set_projection_ortho(GMCtx *, int, const GMValue *);
GMValue gmb_draw_sprite_tiled_ext(GMCtx *, int, const GMValue *);

/* Скільки масок у грі: 27 — з Расселом; 26 — розкладка exe, запис вводу до версії 15 або збірка без файлів порту */
BI(hm_mask_count) {
    int k = find_spr("sprMasksBig");
    UNUSED;
    return gm_num(gm_pad_layout == GM_LAYOUT_PS && gm_upd_rest && k >= 0 && gm_sprites[k].frames > MASK_COW ? (gm_real)27 : (gm_real)26);
}
BI(hm_cow_mask) { UNUSED; return gm_num((gm_real)find_spr("sprUpdCowMask")); }
BI(hm_cow) { UNUSED; return gm_num((gm_real)cow_now()); }

/* scrSurfaceTiles починає запікати підлогу кімнати: плитки — вже в теперішньому режимі */
BI(hm_cow_bake) {
    UNUSED;
    set_mode(cow_now());
    s_bake_room = gm_state.room;
    s_bake_on = gm_cow_on;
    return GM_UNDEF;
}

/* Шум (0x8c1730): sprCowNoise, що чотири кадри — інший кадр і випадкове місце, на весь view; прозорість 0.055 */
static gm_real s_noise HM_BSS_TAIL = 0, s_nx HM_BSS_TAIL = 0, s_ny HM_BSS_TAIL = 0;
BI(hm_cow_noise) {
    gm_real w = (gm_real)gm_state.views[0].wview, h = (gm_real)gm_state.views[0].hview;
    GMValue a[8];
    int was = (int)s_noise;
    UNUSED;
    s_noise += (gm_real)GMLIT(0.25);
    if ((int)s_noise != was) { s_nx = gm_random(w); s_ny = gm_random(h); }
    if (s_noise >= 1024) s_noise -= 1024;
    a[0] = gm_num(0);
    gmb_draw_set_blend_mode(ctx, 1, a);
    a[0] = a[1] = a[4] = gm_num(0); a[2] = gm_num(w); a[3] = gm_num(h);
    gmb_d3d_set_projection_ortho(ctx, 5, a);
    a[0] = gm_num((gm_real)find_spr("sprUpdCowNoise")); a[1] = gm_num((gm_real)(int)s_noise);
    a[2] = gm_num(s_nx); a[3] = gm_num(s_ny); a[4] = gm_num(w / 400); a[5] = gm_num(1);
    a[6] = gm_num((gm_real)0xFFFFFF); a[7] = gm_num((gm_real)GMLIT(0.055));
    gmb_draw_sprite_tiled_ext(ctx, 8, a);
    a[0] = gm_num(0);
    gmb_draw_set_blend_mode(ctx, 1, a);
    return GM_UNDEF;
}
