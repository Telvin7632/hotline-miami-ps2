/* hud_gc_check.c — обв'язка test_hud_anchor.py: рядки накладки інтерфейсу (draw.c: hm_line, hm_fit_text) у блоках збирача.
 *
 * Коли збиранню рядків бракує пам'яті (value.c: gm_str_gc_end), старі блоки лишаються, і збирач іде ними за strlen —
 * тож буфер рядка мусить мати рівно strlen символів. Інакше крок зсувається і нулі заголовка лягають у сусідній рядок.
 * malloc відмовляє на вимогу (-Wl,--wrap=malloc). Лінкується з об'єктами build/pc (рантайм + plat_null). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gm_platform.h"
#include "rt.h"

const unsigned char *gm_masks;
const unsigned char *gm_masks_z;
extern int (*gm_hud_crop)(int m[4]);
extern void (*gm_hud_xform)(gm_real dx, gm_real dy, gm_real k, gm_real cx, gm_real cy);
GMValue gmb_hm_line(GMCtx *ctx, int argc, const GMValue *argv);
GMValue gmb_hm_fit_text(GMCtx *ctx, int argc, const GMValue *argv);
GMValue gmb_draw_set_font(GMCtx *ctx, int argc, const GMValue *argv);
GMValue gmb_string(GMCtx *ctx, int argc, const GMValue *argv);

static int s_fail;
void *__real_malloc(size_t n);
void *__wrap_malloc(size_t n) { return s_fail ? 0 : __real_malloc(n); }

static int crop(int m[4]) { m[0] = 40; m[1] = 16; m[2] = 39; m[3] = 15; return 1; }   /* ціле 2× (D-80) */
static void xform(gm_real dx, gm_real dy, gm_real k, gm_real cx, gm_real cy) { (void)dx; (void)dy; (void)k; (void)cx; (void)cy; }

#define N 48
int main(void) {
    GMCtx c;
    GMValue f, a[3], r[N], mark[N];
    char want[N][128], line[N][128];
    int k, j, bad = 0, wrapped = 0;
    memset(&c, 0, sizeof c);
    gm_hud_crop = crop;
    gm_hud_xform = xform;
    gm_state.views_enabled = 1;
    gm_state.views[0].wview = 399; gm_state.views[0].hview = 255;
    for (k = 0; k < gm_font_count; k++) if (gm_fonts[k].name && !strcmp(gm_fonts[k].name, "fntScore")) break;
    f = gm_num((gm_real)k);
    gmb_draw_set_font(&c, 1, &f);
    for (k = 0; k < N; k++) {
        for (j = 0; j < 36 + k; j++) line[k][j] = j % 9 == 8 ? ' ' : 'W';   /* ширша за 300 пікселів: перенос */
        line[k][j] = 0;
        a[0] = gm_num(1);
        a[1].r = 0; a[1].s = line[k];
        a[2].r = 0; a[2].s = k % 3 == 2 ? "OK" : "";                          /* здебільшого — без другого рядка */
        r[k] = k % 5 == 4 ? gmb_hm_fit_text(&c, 1, &a[1]) : gmb_hm_line(&c, 3, a);
        if (strchr(r[k].s, '#')) wrapped++;
        f = gm_num((gm_real)(1000 + k));
        mark[k] = gmb_string(&c, 1, &f);                                      /* сусідній рядок гри */
        snprintf(want[k], sizeof want[k], "%s", mark[k].s);
        snprintf(line[k], sizeof line[k], "%s", r[k].s);
    }
    gm_str_gc_begin();
    s_fail = 1;
    for (k = 0; k < N; k++) { r[k].s = gm_str_keep(r[k].s); mark[k].s = gm_str_keep(mark[k].s); }
    gm_str_gc_end();
    s_fail = 0;
    for (k = 0; k < N; k++) if (strcmp(mark[k].s, want[k]) || strcmp(r[k].s, line[k])) bad++;
    printf("hudgc n=%d wrapped=%d bad=%d\n", N, wrapped, bad);
    return bad != 0;
}
