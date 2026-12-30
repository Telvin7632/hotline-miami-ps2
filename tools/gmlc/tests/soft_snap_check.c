/*
 * soft_snap_check.c — хостова перевірка знімка програмної поверхні (src/platform/ps2/soft_surf.c: ss_snap_create,
 * pxlz, ss_snap_expand; D-65, R1.9.4). Запускає test_soft_snap.py.
 *
 * Синтетична поверхня 4×3 тайли зі сирими пікселями (альфа в шкалі GS) покриває всі гілки знімка: шум без пікселів
 * кольору ключа (знімок без копії), шум із пікселями ключа з альфою ≠ 0 (копія з ключем), тайл, однорідний лише після
 * ключа, однорідний з буфером, повтори рядків і пар (довгі збіги стискача), однорідні тайли без буфера (зокрема колір
 * ключа з альфою ≠ 0). Для кожного набору --opt-off (нові шляхи / колишні) і colorkey 0 / 1: знімок → розгорнута
 * поверхня, кожен сирий піксель = оригінал після ключа (RGB ключа → альфа 0).
 * Вивід: рядок «snap opt=… key=… bad=… hit_tiles=… bytes=…» на прогін; код виходу 1 — є розбіжності.
 */
#include <stdio.h>
#include <stdlib.h>
#include "soft_surf.h"

unsigned plat_gs_opt_off;   /* plat_gs.c на PS2 / gssim; тут — перемикач шляхів */

static unsigned s_rng = 12345u;
static unsigned rnd(void) { s_rng = s_rng * 1103515245u + 12345u; return s_rng >> 8; }

#define KEY 0x020202u   /* make_color_hsv(0, 0, 2) — колір очищення surf3 */

static unsigned raw_at(const SoftSurf *s, int x, int y) {
    const SSTile *t = &s->tiles[(y >> SS_TILE_SHIFT) * s->tx + (x >> SS_TILE_SHIFT)];
    return t->px ? t->px[((y & (SS_TILE - 1)) << SS_TILE_SHIFT) | (x & (SS_TILE - 1))] : t->fill;
}

/* буфер тайла (tx, ty) через малювання 1 пікселя (tile_writable), далі — сирий запис */
static unsigned *tile_px(SoftSurf *s, int tx, int ty) {
    static const int clip[4] = { 0, 0, 1 << 20, 1 << 20 };
    SSVert a = { 0 }, b = { 0 };
    SSBlend bl = { 5, 6, 0, 0 };
    a.x = (float)(tx * SS_TILE); a.y = (float)(ty * SS_TILE);
    b.x = a.x + 1.0f; b.y = a.y + 1.0f;
    a.r = a.g = a.b = 1.0f; a.a = 0.5f;
    ss_draw_rect(s, &a, &b, 0, &bl, clip);
    return ss_tile(s, tx, ty)->px;
}

int main(void) {
    static const unsigned opts[2] = { 0u, 262144u | 524288u | 2097152u };
    SoftSurf *s = ss_create(4 * SS_TILE, 3 * SS_TILE - 20, 1.0f);   /* неповний нижній ряд тайлів */
    unsigned alphas[3] = { 0x00u, 0x40u, 0x80u };
    unsigned *p;
    int i, o, ck, fails = 0;
    if (!s) { printf("no surface\n"); return 2; }
    ss_clear(s, KEY, 0.0f);   /* однорідні тайли (2, 2, 2, 0) — ключ = цей колір */
    /* (1,0): шум без кольору ключа */
    p = tile_px(s, 1, 0);
    for (i = 0; i < SS_TILE * SS_TILE; i++) p[i] = ((rnd() & 0xFFFFFFu) | 0x010000u) | (alphas[rnd() % 3] << 24);
    /* (2,0): шум + пікселі ключа з альфою 0x80 і 0x40 */
    p = tile_px(s, 2, 0);
    for (i = 0; i < SS_TILE * SS_TILE; i++)
        p[i] = (rnd() % 7 == 0) ? (KEY | (alphas[1 + rnd() % 2] << 24)) : (((rnd() & 0xFFFFFFu) | 0x010000u) | (alphas[rnd() % 3] << 24));
    /* (3,0): однорідний з буфером */
    p = tile_px(s, 3, 0);
    for (i = 0; i < SS_TILE * SS_TILE; i++) p[i] = 0x80123456u;
    /* (0,1): лише колір ключа з різною альфою — однорідний після ключа */
    p = tile_px(s, 0, 1);
    for (i = 0; i < SS_TILE * SS_TILE; i++) p[i] = KEY | (alphas[rnd() % 3] << 24);
    /* (1,1): колір ключа з альфою 0 і кілька інших — без копії */
    p = tile_px(s, 1, 1);
    for (i = 0; i < SS_TILE * SS_TILE; i++) p[i] = (i % 97 == 0) ? 0x80FF0000u : KEY;
    /* (2,1): «збільшена підлога» — пари пікселів, кожен другий рядок = попередній (довгі збіги з рядком вище) */
    p = tile_px(s, 2, 1);
    for (i = 0; i < SS_TILE * SS_TILE; i++) {
        int x = i & (SS_TILE - 1), y = i >> SS_TILE_SHIFT;
        unsigned v = (unsigned)((x >> 1) * 2654435761u ^ (y >> 1) * 40503u) & 0xFFFFFFu;
        p[i] = ((x >> 4) & 1) ? (0x80000000u | v) : (0x80000000u | ((v >> 3) & 0x0F0F0Fu));
    }
    /* (3,1): вертикальні смуги (RLE і хеш) */
    p = tile_px(s, 3, 1);
    for (i = 0; i < SS_TILE * SS_TILE; i++) p[i] = 0x80000000u | (unsigned)(((i & (SS_TILE - 1)) / 5) * 0x030507u);
    /* (1,2): однорідний без буфера, колір ключа з альфою ≠ 0; (2,2): інший колір */
    ss_tile(s, 1, 2)->fill = 0x80000000u | KEY;
    ss_tile(s, 2, 2)->fill = 0x40ABCDEFu;
    for (o = 0; o < 2; o++)
        for (ck = 0; ck <= 1; ck++) {
            SSSnap *sn;
            SoftSurf *e;
            int x, y, bad = 0, hit_tiles = 0, k;
            unsigned key;
            int ky = (int)((float)(s->lh - 1) * s->scale);
            plat_gs_opt_off = opts[o];
            key = raw_at(s, 0, ky) & 0x00FFFFFFu;
            for (k = 0; k < s->tx * s->ty; k++) {   /* тайли, які ключ змінює */
                const SSTile *t = &s->tiles[k];
                int n = t->px ? SS_TILE * SS_TILE : 1;
                for (i = 0; i < n; i++) {
                    unsigned v = t->px ? t->px[i] : t->fill;
                    if ((v & 0x00FFFFFFu) == key && (v >> 24)) { hit_tiles++; break; }
                }
            }
            sn = ss_snap_create(s, ck);
            e = sn ? ss_snap_expand(sn) : 0;
            if (!e) { printf("snap opt=%u key=%d: no memory\n", opts[o], ck); return 2; }
            for (y = 0; y < s->sh; y++)
                for (x = 0; x < s->sw; x++) {
                    unsigned v = raw_at(s, x, y);
                    if (ck && (v & 0x00FFFFFFu) == key) v &= 0x00FFFFFFu;
                    if (raw_at(e, x, y) != v) bad++;
                }
            printf("snap opt=%u key=%d bad=%d hit_tiles=%d bytes=%lu\n", opts[o], ck, bad, hit_tiles, ss_snap_bytes(sn));
            fails += bad != 0;
            ss_free(e);
            ss_snap_free(sn);
        }
    ss_free(s);
    return fails ? 1 : 0;
}
