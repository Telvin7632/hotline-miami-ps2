/*
 * plat_null.c — «нульова» графічна платформа для headless-запуску: нічого не малює,
 * але події Draw виконуються (у грі вони змінюють стан: reload/light гравця тощо).
 * Розміри текстур беруться з метаданих, поверхні — облік без пікселів.
 */
#include "input_record.h"
#include "gm_platform.h"
#include "rt.h"

#define MAX_SURF 1024   /* меню гри лишає по 3 поверхні за вхід (objTitle); на PS2 нічийні звільняє D-72 */
static int s_sw[MAX_SURF], s_sh[MAX_SURF], s_used[MAX_SURF];
#define MAX_DYN 64   /* динамічні спрайти (D-65): лише розміри */
static int s_dyn_w[MAX_DYN], s_dyn_h[MAX_DYN], s_dyn_used[MAX_DYN];

int plat_tex_size(int kind, int index, int frame, int *w, int *h) {
    (void)frame;
    if (kind == GM_TEX_SPRITE && index >= 0 && index < gm_sprite_count && gm_sprites[index].name) {
        *w = gm_sprites[index].width; *h = gm_sprites[index].height; return 1;
    }
    if (kind == GM_TEX_BACKGROUND && index >= 0) index %= gm_background_count;   /* копії для маски Рассела */
    if (kind == GM_TEX_BACKGROUND && index >= 0 && gm_backgrounds[index].name) {
        *w = gm_backgrounds[index].width; *h = gm_backgrounds[index].height; return 1;
    }
    if (kind == GM_TEX_FONT && index >= 0 && index < gm_font_count && gm_fonts[index].name) {
        *w = gm_fonts[index].tex_w; *h = gm_fonts[index].tex_h; return 1;
    }
    if (kind == GM_TEX_SURFACE) return plat_surface_size(index, w, h);
    if (kind == GM_TEX_DYN && index >= 0 && index < MAX_DYN && s_dyn_used[index]) { *w = s_dyn_w[index]; *h = s_dyn_h[index]; return 1; }
    return 0;
}
int plat_draw_quad(int kind, int index, int frame, const GMVert *q) { (void)kind; (void)index; (void)frame; (void)q; return 0; }
int plat_cull_rect(gm_real *x0, gm_real *y0, gm_real *x1, gm_real *y1) { (void)x0; (void)y0; (void)x1; (void)y1; return 0; }
void plat_draw_tex_tris(int kind, int index, int frame, const GMVert *v, int n) { (void)kind; (void)index; (void)frame; (void)v; (void)n; }
void plat_draw_color_tris(const GMVert *v, int n) { (void)v; (void)n; }
/* Віяло — тими самими трикутниками через plat_draw_color_tris (gm_platform.h) */
void plat_draw_color_fan(const GMVert *v, int n) {
    GMVert t[3 * 64];
    int i, m = 0;
    for (i = 1; i + 1 < n; i++) {
        t[m++] = v[0]; t[m++] = v[i]; t[m++] = v[i + 1];
        if (m == 3 * 64) { plat_draw_color_tris(t, m); m = 0; }
    }
    if (m) plat_draw_color_tris(t, m);
}

void plat_draw_lines(const GMVert *v, int n) { (void)v; (void)n; }
void plat_set_view(int sx, int sy, int sw, int sh, gm_real a, int px, int py, int pw, int ph) {
    (void)sx; (void)sy; (void)sw; (void)sh; (void)a; (void)px; (void)py; (void)pw; (void)ph;
}
void plat_set_projection(gm_real x, gm_real y, gm_real w, gm_real h, gm_real a) { (void)x; (void)y; (void)w; (void)h; (void)a; }
void plat_clear(unsigned c, gm_real a) { (void)c; (void)a; }
void plat_set_blend(int s, int d) { (void)s; (void)d; }
void plat_set_fog(int e, unsigned c) { (void)e; (void)c; }
void plat_set_interpolation(int on) { (void)on; }
int plat_surface_create(int w, int h) {
    int k;
    for (k = 0; k < MAX_SURF; k++) if (!s_used[k]) { s_used[k] = 1; s_sw[k] = w; s_sh[k] = h; return k; }
    return -1;
}
void plat_surface_free(int id) { if (id >= 0 && id < MAX_SURF) s_used[id] = 0; }
int plat_surface_exists(int id) { return id >= 0 && id < MAX_SURF && s_used[id]; }
void plat_surface_target(int id) { (void)id; }
int plat_surface_size(int id, int *w, int *h) {
    if (!plat_surface_exists(id)) return 0;
    *w = s_sw[id]; *h = s_sh[id]; return 1;
}
int plat_dyn_from_surface(int surf, int x, int y, int w, int h, int colorkey) {
    int k;
    (void)x; (void)y; (void)colorkey;
    if (!plat_surface_exists(surf) || w <= 0 || h <= 0) return -1;
    for (k = 0; k < MAX_DYN; k++) if (!s_dyn_used[k]) { s_dyn_used[k] = 1; s_dyn_w[k] = w; s_dyn_h[k] = h; return k; }
    return -1;
}
int plat_dyn_from_screen(int w, int h) {
    int k;
    for (k = 0; k < MAX_DYN; k++) if (!s_dyn_used[k]) { s_dyn_used[k] = 1; s_dyn_w[k] = w; s_dyn_h[k] = h; return k; }
    return -1;
}
void plat_dyn_free(int d) { if (d >= 0 && d < MAX_DYN) s_dyn_used[d] = 0; }
void plat_room_start(void) { ir_room_start(); }
void plat_frame_begin(void) {}
void plat_textures_reload(void) {}
void plat_surface_recolor(int id, GMRecolorFn fn) { (void)id; (void)fn; }
int plat_tex_row(int kind, int index, int frame, int x, int y, int n, unsigned *out) { (void)kind; (void)index; (void)frame; (void)x; (void)y; (void)n; (void)out; return 0; }
void plat_frame_end(void) {}
