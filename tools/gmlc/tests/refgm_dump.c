/* refgm_dump.c — обв'язка test_refgm.py: покадровий стан рушія (збірка DOUBLE=1) для порівняння з еталоном tools/gmlc/refgm.py.
 *   refgm_dump КАДРІВ ФАЙЛ_ВВОДУ|- [КАДР:КІМНАТА]… [ІМ'Я=ЗНАЧЕННЯ]… [@saves.dat]     (файл: рядок на кадр — кнопки lx ly rx ry lt rt [кімната [об'єкт x y]…])
 * Друкує лише зміни: F кадр кімната зерно; O id… — порядок головного списку; I id об'єкт — новий інстанс; V / S id поле значення;
 * U id поле — знову не задано. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "debug_carry.h"
#include "rt.h"
#include "gm_ids.h"

const unsigned char *gm_masks;
const unsigned char *gm_masks_z;

static unsigned char *load(const char *p) {
    FILE *f = fopen(p, "rb");
    long n;
    unsigned char *b;
    if (!f) return 0;
    fseek(f, 0, SEEK_END); n = ftell(f); rewind(f);
    b = (unsigned char *)malloc((size_t)n + 1);
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = 0; }
    if (b) b[n] = 0;
    fclose(f);
    return b;
}

#define NB 32
#define MAXI 8192
typedef struct { int id, seen; double b[NB]; GMValue *u; char **s; } Prev;   /* останнє надруковане */
static Prev s_prev[MAXI];
static int s_n, s_order[MAXI], s_on;
static const char *const s_names[NB] = {
    "x", "y", "xprevious", "yprevious", "hspeed", "vspeed", "direction", "speed", "friction", "sprite_index", "mask_index",
    "image_index", "image_speed", "image_xscale", "image_yscale", "image_angle", "image_alpha", "image_blend", "depth", "visible",
    "solid", "persistent", "alarm0", "alarm1", "alarm2", "path_index", "path_position", "path_speed", "bbox_left", "bbox_top",
    "bbox_right", "bbox_bottom"};

static void fields(GMInstance *i, double *b) {
    int k = 0;
    gm_iget(i, GMV_bbox_left);   /* оновити кеш bbox */
    b[k++] = i->x; b[k++] = i->y; b[k++] = i->xprevious; b[k++] = i->yprevious; b[k++] = i->hspeed; b[k++] = i->vspeed;
    b[k++] = i->direction; b[k++] = i->speed; b[k++] = i->friction; b[k++] = i->sprite_index; b[k++] = i->mask_index;
    b[k++] = i->image_index; b[k++] = i->image_speed; b[k++] = i->image_xscale; b[k++] = i->image_yscale; b[k++] = i->image_angle;
    b[k++] = i->image_alpha; b[k++] = i->image_blend; b[k++] = i->depth; b[k++] = i->visible; b[k++] = i->solid;
    b[k++] = i->persistent; b[k++] = i->alarm[0]; b[k++] = i->alarm[1]; b[k++] = i->alarm[2]; b[k++] = i->path_index;
    b[k++] = i->path_position; b[k++] = i->path_speed; b[k++] = i->bbox_left; b[k++] = i->bbox_top; b[k++] = i->bbox_right;
    b[k++] = i->bbox_bottom;
}
static void dump(void) {
    enum { NU = GM_INST_VAR_COUNT - GM_INST_BUILTIN_COUNT };
    GMIter it;
    GMInstance *i;
    int n = 0, k, order[MAXI], diff;
    printf("F %ld %d %u\n", gm_state.frame, gm_state.room, gm_state.rand_seed);
    gm_iter_draw(&it);
    while ((i = gm_iter_next(&it)) && n < MAXI) {
        double b[NB];
        Prev *p;
        order[n++] = i->id;
        for (k = 0; k < s_n && s_prev[k].id != i->id; k++) {}
        p = &s_prev[k];
        if (k == s_n) {
            if (s_n == MAXI) { printf("too many instances\n"); exit(3); }
            s_n++;
            p->id = i->id;
            for (k = 0; k < NB; k++) p->b[k] = 1e300;
            if (!p->u) { p->u = (GMValue *)malloc(NU * sizeof *p->u); p->s = (char **)malloc(NU * sizeof *p->s); }
            for (k = 0; k < NU; k++) { p->u[k].r = 1e300; p->u[k].s = 0; p->s[k] = 0; }
            printf("I %d %d\n", i->id, i->object);
        }
        p->seen = 1;
        fields(i, b);
        for (k = 0; k < NB; k++) if (b[k] != p->b[k]) printf("V %d %s %.17g\n", i->id, s_names[k], p->b[k] = b[k]);
        for (k = 0; i->vars && k < NU; k++) {
            GMValue v = i->vars[k];
            if (GM_IS_UNSET(v)) {   /* після game_load знову не задано */
                if (p->s[k] || p->u[k].r != 1e300) printf("U %d %s\n", i->id, gm_inst_var_names[k + GM_INST_BUILTIN_COUNT]);
                free(p->s[k]); p->s[k] = 0;
                p->u[k].r = 1e300;
                continue;
            }
            if (v.s) {
                if (!p->s[k] || strcmp(p->s[k], v.s)) { free(p->s[k]); p->s[k] = strdup(v.s); printf("S %d %s %s\n", i->id, gm_inst_var_names[k + GM_INST_BUILTIN_COUNT], v.s); }
                p->u[k].r = 1e300;
            } else if (v.r != p->u[k].r || p->s[k]) {
                free(p->s[k]); p->s[k] = 0;
                p->u[k].r = v.r;
                printf("V %d %s %.17g\n", i->id, gm_inst_var_names[k + GM_INST_BUILTIN_COUNT], (double)v.r);
            }
        }
    }
    for (k = 0; k < s_n; ) {   /* зниклі */
        if (s_prev[k].seen) { s_prev[k++].seen = 0; continue; }
        { Prev t = s_prev[k]; int q; for (q = 0; q < NU; q++) { free(t.s[q]); t.s[q] = 0; } s_prev[k] = s_prev[--s_n]; s_prev[s_n] = t; }
    }
    diff = n != s_on;
    for (k = 0; k < n; k++) { diff |= order[k] != s_order[k]; s_order[k] = order[k]; }
    s_on = n;
    if (diff) { printf("O"); for (k = 0; k < n; k++) printf(" %d", order[k]); printf("\n"); }
}

int main(int argc, char **argv) {
    FILE *in;
    int frames, f, a;
    char line[1024];
    if (argc < 3) return 2;
    frames = atoi(argv[1]);
    in = strcmp(argv[2], "-") ? fopen(argv[2], "r") : 0;
    gm_log_unimplemented = 0;
    gm_masks = load("build/game/masks.bin");
    gm_vfs_put("steamoff", "", 0);
    gm_vfs_put("xbox", "", 0);
    for (a = 3; a < argc; a++) if (argv[a][0] == '@') {   /* @файл — saves.dat */
        unsigned char *d = load(argv[a] + 1);
        if (!d) return 2;
        gm_vfs_put("saves.dat", (const char *)d, strlen((const char *)d));
    }
    gm_pad.connected = 1;
    gm_pad_layout = GM_LAYOUT_EXE;
    gm_init();
    dump();
    for (f = 0; f < frames; f++) {
        for (a = 3; a < argc; a++) if (atoi(argv[a]) == f && strchr(argv[a], ':')) gm_goto_room(dc_room_by_name(strchr(argv[a], ':') + 1));
        for (a = 3; f == 1 && a < argc; a++) if (strchr(argv[a], '=')) gm_debug_gset(argv[a]);   /* штучні старти: global.ім'я */
        if (in && fgets(line, sizeof line, in)) {
            int v[8] = {0, 0, 0, 0, 0, 0, 0, -1}, ob, x, y, n = 0, carry;
            char *p = line, *q;
            sscanf(line, "%d %d %d %d %d %d %d %d", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7);
            for (a = 0; a < 8 && *p; a++) { p += strspn(p, " "); p += strcspn(p, " \n"); }
            for (carry = 1; carry >= 0; carry--) {   /* об'єкт + 10000 — persistent, до зміни кімнати (гравець переходить у ній, як у грі) */
                for (q = p; sscanf(q, "%d %d %d%n", &ob, &x, &y, &n) == 3; q += n) if ((ob >= 10000) == carry) {
                    GMInstance *i = gm_instance_create((gm_real)x, (gm_real)y, ob % 10000);
                    if (carry && i) gm_iset(i, GMV_persistent, gm_num(1));
                }
                if (carry && v[7] >= 0) gm_goto_room(v[7]);
            }
            gm_pad.buttons = (unsigned)v[0]; gm_pad.lx = v[1]; gm_pad.ly = v[2]; gm_pad.rx = v[3]; gm_pad.ry = v[4]; gm_pad.lt = v[5]; gm_pad.rt = v[6];
        }
        gm_frame();
        dump();
    }
    printf("errors=%d\n", gm_state.errors);
    return 0;
}
