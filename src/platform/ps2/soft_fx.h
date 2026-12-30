/* soft_fx.h — швидке наближене малювання в тимчасові поверхні двох сцен (титри, плівка з датою). DEVIATION(D-93) */
#ifndef HM_SOFT_FX_H
#define HM_SOFT_FX_H
#include "soft_surf.h"
/* 1 — намальовано; 0 — не той випадок: малює ss_draw_rect. a, b — кути, як у ss_draw_rect; linear — texture_set_interpolation */
int fx_rect(SoftSurf *s, const SSVert *a, const SSVert *b, const SSampler *tex, const SSBlend *bl, const int clip[4], int linear);
/* Повернутий спрайт T8 одного кольору за bm_normal: q — чотири кути по колу (координати сховища, як після pv_to_ss) */
int fx_quad(SoftSurf *s, const SSVert q[4], const SSampler *tex, const SSBlend *bl, const int clip[4]);
/* ядра (soft_fx.c): d, s, p, q — на 16 байтів, n4 чотирипіксельних слів */
void fx_row_mix(unsigned *d, const unsigned *p, const unsigned *q, int f, int n4);
void fx_row_norm(unsigned *d, const unsigned *s, int n4);
void fx_row_add(unsigned *d, const unsigned *s, int n4);
unsigned fx_selftest(void);   /* EE: ядра MMI проти тих самих формул на C; кількість різних пікселів */
#endif
