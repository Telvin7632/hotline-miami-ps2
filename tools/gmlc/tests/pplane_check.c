/* pplane_check.c — обв'язка test_gssim_pplane.py: площина альфи P рендер-цілі лише в потрібній області (plat_gs.c:
 * p_batch_prep, d_grow, p_rebuild_rect, cb_draw) проти колишнього шляху (--abin-off).
 *
 * Сценарії гри не виконують p_rebuild_rect: для нього небінарне джерело (згладжений шрифт, напівпрозора вершина) має
 * лягти в ту саму поверхню після бінарного поза областю d. Тут — псевдовипадкові послідовності малювань у поверхню
 * (спрайти й шрифти гри), потім поверхня — на екран; кадр мусить бути той самий з відстеженням і без нього.
 *
 * Лінкується з об'єктами build/pc (усе, крім main_gssim.o).   pplane_check КІЛЬКІСТЬ */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gm_platform.h"
#include "rt.h"
#include "gssim.h"
#include "plat_ps2.h"
#include "texstore.h"

const unsigned char *gm_masks;
const unsigned char *gm_masks_z;

static unsigned s_x;
static unsigned rnd(unsigned n) { s_x ^= s_x << 13; s_x ^= s_x >> 17; s_x ^= s_x << 5; return s_x % n; }

static void quad(int kind, int index, float x, float y, float w, float h, float tw, float th, unsigned col, float a) {
    GMVert q[4];
    int k;
    for (k = 0; k < 4; k++) {
        int r = k == 1 || k == 2, b = k >= 2;
        q[k].x = x + (r ? w : 0); q[k].y = y + (b ? h : 0);
        q[k].u = r ? tw : 0; q[k].v = b ? th : 0;
        q[k].color = col; q[k].alpha = a;
    }
    if (!plat_draw_quad(kind, index, 0, q)) {
        GMVert t[6];
        t[0] = q[0]; t[1] = q[1]; t[2] = q[2]; t[3] = q[0]; t[4] = q[2]; t[5] = q[3];
        if (kind >= 0) plat_draw_tex_tris(kind, index, 0, t, 6); else plat_draw_color_tris(t, 6);
    }
}

#define SW 256
#define SH 192
static int s_spr[64], s_nspr, s_font[8], s_nfont;

/* Послідовність малювань із зерном seed у нову поверхню → хеш кадру, де її намальовано на екран */
static unsigned run(GSGLOBAL *gs, unsigned seed, int off) {
    int id, k, n, w, h;
    unsigned hsh;
    s_x = seed * 2654435761u | 1u;
    plat_gs_abin_off = off;
    plat_gs_iter_begin();
    plat_gs_set_ref(640, 448);
    plat_gs_set_world(640, 448);
    plat_frame_begin();
    plat_set_blend(5, 6);
    plat_set_view(0, 0, 640, 448, 0, 0, 0, 640, 448);
    plat_clear(0x405060, 1);
    id = plat_surface_create(SW, SH);
    n = 3 + (int)rnd(14);
    plat_surface_target(id);
    plat_set_view(0, 0, SW, SH, 0, 0, 0, SW, SH);
    plat_clear(0x102030, rnd(4) ? 0 : 1);
    for (k = 0; k < n; k++) {
        float x = (float)rnd(SW) - 20, y = (float)rnd(SH) - 20, sc = 1.0f + (float)rnd(3) * 0.5f;
        unsigned col = rnd(3) ? 0xFFFFFFu : rnd(0x1000000);
        int op = (int)rnd(10);
        if (op < 5) {                        /* бінарний: спрайт з колірним ключем, альфа вершин 1 */
            int s = s_spr[rnd((unsigned)s_nspr)];
            plat_tex_size(GM_TEX_SPRITE, s, 0, &w, &h);
            quad(GM_TEX_SPRITE, s, x, y, w * sc, h * sc, (float)w, (float)h, col, 1);
        } else if (op < 7) {                 /* небінарний: згладжений шрифт */
            int f = s_font[rnd((unsigned)s_nfont)];
            quad(GM_TEX_FONT, f, x, y, 60, 24, 60, 24, col, 1);
        } else if (op == 7) {                /* небінарний: напівпрозорий спрайт */
            int s = s_spr[rnd((unsigned)s_nspr)];
            plat_tex_size(GM_TEX_SPRITE, s, 0, &w, &h);
            quad(GM_TEX_SPRITE, s, x, y, (float)w, (float)h, (float)w, (float)h, col, 0.25f + 0.25f * (float)rnd(3));
        } else if (op == 8) {                /* без текстури */
            quad(-1, 0, x, y, 10 + (float)rnd(60), 10 + (float)rnd(40), 0, 0, col, rnd(2) ? 1.0f : 0.5f);
        } else {                             /* поверхню прочитано посеред послідовності */
            plat_surface_target(-1);
            plat_set_view(0, 0, 640, 448, 0, 0, 0, 640, 448);
            quad(GM_TEX_SURFACE, id, 330, 220, SW, SH, SW, SH, 0xFFFFFF, 1);
            plat_surface_target(id);
            plat_set_view(0, 0, SW, SH, 0, 0, 0, SW, SH);
        }
    }
    plat_surface_target(-1);
    plat_set_view(0, 0, 640, 448, 0, 0, 0, 640, 448);
    quad(GM_TEX_SURFACE, id, 10, 5, SW, SH, SW, SH, 0xFFFFFF, 1);
    quad(GM_TEX_SURFACE, id, 280, 10, SW * 1.25f, SH, SW, SH, 0xFFFFFF, 0.5f);
    plat_set_blend(5, 2);
    quad(GM_TEX_SURFACE, id, 20, 230, SW, SH, SW, SH, 0xFFFFFF, 1);
    plat_set_blend(5, 6);
    plat_surface_free(id);
    plat_frame_end();
    plat_gs_frame_presented(1);
    gssim_wait();
    hsh = gssim_hash_fb(gs->ScreenBuffer[gs->ActiveBuffer & 1], gs->Width, gs->Height);
    plat_gs_iter_end();
    return hsh;
}

int main(int argc, char **argv) {
    static GSGLOBAL gs;
    int n = argc > 1 ? atoi(argv[1]) : 100, k, bad = 0, w, h;
    unsigned long sk, rb, sz;
    unsigned seen = 0, hh = 2166136261u;
    unsigned char *tex;
    FILE *f = fopen("build/game/textures_ps2.bin", "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END); sz = (unsigned long)ftell(f); fseek(f, 0, SEEK_SET);
    tex = (unsigned char *)malloc(sz);
    if (!tex || fread(tex, 1, sz, f) != sz) return 2;
    fclose(f);
    gs.Width = 640; gs.Height = 448; gs.PSM = GS_PSM_CT24; gs.PSMZ = GS_PSMZ_16S;
    gs.ScreenBuffer[1] = gsKit_texture_size(640, 448, gs.PSM);
    gs.CurrentPointer = 2u * gs.ScreenBuffer[1];
    gs.OffsetX = gs.OffsetY = 2048 << 4;
    gs.ActiveBuffer = 1;
    gssim_init(&gs);
    plat_gs_set_screen_mode(0);
    if (plat_gs_init(&gs, tex, sz) != 0) return 2;
    for (k = 0; k < gm_sprite_count && s_nspr < 64; k += 7)
        if (gm_sprites[k].name && plat_tex_size(GM_TEX_SPRITE, k, 0, &w, &h) && w >= 8 && w <= 64 && h >= 8 && h <= 64) s_spr[s_nspr++] = k;
    for (k = 0; k < gm_font_count && s_nfont < 8; k++)
        if (gm_fonts[k].name && plat_tex_size(GM_TEX_FONT, k, 0, &w, &h) && w >= 60 && h >= 24) s_font[s_nfont++] = k;
    if (!s_nspr || !s_nfont) return 2;
    for (k = 1; k <= n; k++) {
        unsigned a = run(&gs, (unsigned)k, 0), b = run(&gs, (unsigned)k, 1);
        hh = (hh ^ a) * 16777619u;
        if (a != b && bad++ < 10) printf("seed %d: %08x != %08x\n", k, a, b);
        seen |= a;
    }
    plat_gs_abin_counts(&sk, &rb);
    printf("pplane n=%d bad=%d skips=%lu rebuilds=%lu cb_draws=%lu gs_errors=%lu hash=%08x\n", n, bad, sk, rb & 0xFFFFul, rb >> 16,
           gssim_errors(), hh);
    return bad != 0 || !seen;
}
