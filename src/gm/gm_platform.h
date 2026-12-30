/*
 * gm_platform.h — мінімальні графічні примітиви, які реалізує платформа (PC: OpenGL; PS2: gsKit).
 * Уся логіка GameMaker (вершини спрайтів і тексту, порядок малювання, view) — у src/gm/draw.c,
 * тож математика однакова на обох платформах.
 *
 * Кольори — як у GM: 0xBBGGRR. Координати — світові (до проєкції view) або поверхні.
 */
#ifndef GM_PLATFORM_H
#define GM_PLATFORM_H

#include "gm.h"

typedef struct {
    gm_real x, y;      /* позиція */
    gm_real u, v;      /* текстурні координати в пікселях текстури */
    unsigned color;    /* 0xBBGGRR */
    gm_real alpha;     /* 0..1 */
} GMVert;

/* Злитий шлях спрайта (R1.9.2): спрайт однією структурою — кути відносно (x, y) після масштабу й зсуву −0.5, до повороту
 * (draw.c: gm_draw_sprite_ext), s / c — sin / cos кута, w / h — розмір спрайта з даних гри. Платформа, яка його вміє,
 * ставить вказівник: 1 — намальовано або невидимий, 0 — звичайним шляхом (plat_draw_quad). 0 — не вміє (ПК). */
typedef struct { gm_real x, y, l, r, t, b, s, c, alpha; unsigned color; int w, h; } GMSpriteQuad;
extern int (*gm_sprite_fast)(int index, int frame, const GMSpriteQuad *q);

enum { GM_TEX_SPRITE = 0, GM_TEX_BACKGROUND = 1, GM_TEX_FONT = 2, GM_TEX_SURFACE = 3, GM_TEX_DYN = 4 };

/* Розмір текстури; 0 — якщо немає. */
int  plat_tex_size(int kind, int index, int frame, int *w, int *h);
/* Кольори спрайтів змінилися (gm_cow_on): усе розпаковане — заново. Лише між кадрами. */
void plat_textures_reload(void);
/* Замінити пікселі поверхні кімнати (розмір room × 3): fn дає для прямокутника світу (x, y, w × h, рядками) шуканий колір і новий
 * (0xAABBGGRR; альфа 0 — цього пікселя не чіпати). Міняється лише непрозорий піксель, що дорівнює шуканому. */
typedef void (*GMRecolorFn)(int x, int y, int w, int h, unsigned *from, unsigned *to);
void plat_surface_recolor(int id, GMRecolorFn fn);
/* n текселів рядка y від x: 0xAABBGGRR, справжня альфа; 0 — немає */
int  plat_tex_row(int kind, int index, int frame, int x, int y, int n, unsigned *out);
/* Трикутники з текстурою (n кратне 3). */
void plat_draw_tex_tris(int kind, int index, int frame, const GMVert *v, int n);
/* Квад (R1.9.1): q[0..3] — кути. 1 — платформа обробила квад сама (відсікла або намалювала трикутники q0 q1 q2,
 * q0 q2 q3 з тим самим результатом, що plat_draw_tex_tris / plat_draw_color_tris); 0 — малювати загальним шляхом. */
int  plat_draw_quad(int kind, int index, int frame, const GMVert *q);
/* Прямокутник у координатах малювання (світ / проєкція), поза яким будь-який квад гарантовано відсікається платформою
 * (plat_draw_quad повернув би 1, нічого не намалювавши). 1 — заповнено; 0 — немає (ПК, поворот виду, програмна ціль).
 * Для draw_sprite_tiled: плитки поза ним можна не будувати (R1.9.1). */
int  plat_cull_rect(gm_real *x0, gm_real *y0, gm_real *x1, gm_real *y1);
/* Трикутники без текстури (n кратне 3) та лінії (n кратне 2). */
void plat_draw_color_tris(const GMVert *v, int n);
/* Віяло без текстури: v[0] — центр, трикутники (v0, v_i, v_{i+1}), i = 1..n−2 — результат той самий, що
 * plat_draw_color_tris з цими трикутниками в тому самому порядку (кола ellipse: 26 вершин замість 72). */
void plat_draw_color_fan(const GMVert *v, int n);
void plat_draw_lines(const GMVert *v, int n);

/* View: джерело (світ) і порт (вікно), кут — як view_angle у GM. */
void plat_set_view(int sx, int sy, int sw, int sh, gm_real angle, int px, int py, int pw, int ph);
/* d3d_set_projection_ortho */
void plat_set_projection(gm_real x, gm_real y, gm_real w, gm_real h, gm_real angle);
void plat_clear(unsigned color, gm_real alpha);
/* Фактори змішування GM: 1 zero, 2 one, 3 src_color, 4 inv_src_color, 5 src_alpha, 6 inv_src_alpha,
 * 7 dest_alpha, 8 inv_dest_alpha, 9 dest_color, 10 inv_dest_color, 11 src_alpha_sat */
void plat_set_blend(int src, int dst);
void plat_set_fog(int enabled, unsigned color);
void plat_set_interpolation(int on);

/* Поверхні (render target). id >= 0. */
int  plat_surface_create(int w, int h);
void plat_surface_free(int id);
int  plat_surface_exists(int id);
void plat_surface_target(int id);   /* -1 — екран */
int  plat_surface_size(int id, int *w, int *h);

/* Динамічний спрайт зі знімка поверхні (sprite_create_from_surface, D-65). Ділянка x, y, w, h — логічні пікселі
 * поверхні; colorkey — прапорець transparent GM 7.0: пікселі з RGB лівого нижнього (0, h−1) отримують альфу 0.
 * Повертає номер для GM_TEX_DYN (UV — логічні пікселі знімка) або −1. */
int  plat_dyn_from_surface(int surf, int x, int y, int w, int h, int colorkey);
void plat_dyn_free(int dyn);
/* Динамічний спрайт зі знімка останнього намальованого кадру (screen_save + sprite_add — фон паузи). w, h — логічний
 * розмір (порт view, як у файла раннера); UV — у ньому ж. −1 — не вдалося. */
int  plat_dyn_from_screen(int w, int h);

void plat_room_start(void);   /* початок кімнати (load_room, до подій Create) */
void plat_frame_begin(void);
void plat_frame_end(void);

#endif
