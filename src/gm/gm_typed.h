/*
 * gm_typed.h — арифметика над числами без GMValue (R1.9.2, типізований код транспілятора). Доступ до змінних — gm_inst_inl.h.
 *
 * tools/gmlc/typeinfer.py доводить, що вираз не буває рядком; тоді codegen_c.py кличе gmn_* з gm_real замість gm_* з
 * GMValue. На EE GMValue — 64-бітний регістр загального призначення: кожна операція пакувала й розпаковувала його
 * через стек, а gm_mul / gm_add тримали ще й гілки рядків.
 *
 * Результати мають бути ті самі біт у біт, що й у gm_* (value.c):
 *   - операції FPU на EE — асемблерними вставками з порядком операндів, який має зібраний value.c (add.s a, b;
 *     mul.s b, a; sub.s a, b; div.s a, b). Множення EE, найімовірніше, залежить від порядку операндів, а GCC при
 *     вбудовуванні його міняв (docs/PITFALLS.md, розділ 3). Вставка також не дає -ffast-math перегрупувати вирази,
 *     замінити ділення множенням і порахувати сталі на ПК з іншим округленням;
 *   - цілі добутки — точні, як r_mul (gmn_mul у value.c); із дробовою сталою exact_int завжди хибне — gmn_mulf;
 *   - порівняння — допуск GM_CMP_EPSILON, як cmp().
 */
#ifndef GM_TYPED_H
#define GM_TYPED_H

#include "gm.h"

gm_real gmn_mul(gm_real a, gm_real b);          /* value.c: r_mul */

#ifndef GM_REAL_DOUBLE
/* cos кута lengthdir_x за бітами аргументу, пряме відображення; один рядок D-кешу EE — 8 записів (runtime.c: gm_dir_cos) */
typedef struct { unsigned key; gm_real val; } GMDirCos;
#define GM_DCOS_N 256
#define GM_DCOS_SLOT(bits) (((bits) * 0x9E3779B1u) >> 24)
extern GMDirCos gm_dcos[GM_DCOS_N];
#endif

#if defined(GM_FPU_ADD)   /* тест збою FPU підміняє сирі операції (test_codegen_exec.py) — той самий шлях, що й gm_* */
static inline gm_real gmn_add(gm_real a, gm_real b) { return gm_add(gm_num(a), gm_num(b)).r; }
static inline gm_real gmn_sub(gm_real a, gm_real b) { return gm_sub(gm_num(a), gm_num(b)).r; }
static inline gm_real gmn_mulf(gm_real a, gm_real b) { return gm_mul(gm_num(a), gm_num(b)).r; }
static inline gm_real gmn_div(gm_real a, gm_real b) { return gm_div(gm_num(a), gm_num(b)).r; }
#elif defined(_EE)
static inline gm_real gmn_add(gm_real a, gm_real b) { gm_real r; __asm__("add.s %0,%1,%2" : "=f"(r) : "f"(a), "f"(b)); return r; }
static inline gm_real gmn_sub(gm_real a, gm_real b) { gm_real r; __asm__("sub.s %0,%1,%2" : "=f"(r) : "f"(a), "f"(b)); return r; }
static inline gm_real gmn_mulf(gm_real a, gm_real b) { gm_real r; __asm__("mul.s %0,%2,%1" : "=f"(r) : "f"(a), "f"(b)); return r; }
static inline gm_real gmn_div(gm_real a, gm_real b) { gm_real r; __asm__("div.s %0,%1,%2" : "=f"(r) : "f"(a), "f"(b)); return r; }
#else
/* ПК: без -ffast-math вбудований вираз дає той самий результат, що й виклик. Непрозорість — щоб сталі рахувались
 * під час гри: hm_gssim --rtz перемикає округлення (MXCSR), а компілятор згортав би їх до найближчого */
#if defined(__x86_64__)
#define GMN_OPAQUE(x) __asm__("" : "+x"(x))
#else
#define GMN_OPAQUE(x) (void)0
#endif
static inline gm_real gmn_add(gm_real a, gm_real b) { GMN_OPAQUE(a); return a + b; }
static inline gm_real gmn_sub(gm_real a, gm_real b) { GMN_OPAQUE(a); return a - b; }
static inline gm_real gmn_mulf(gm_real a, gm_real b) { GMN_OPAQUE(a); return a * b; }
static inline gm_real gmn_div(gm_real a, gm_real b) { GMN_OPAQUE(a); return a / b; }
#endif

/* Порівняння — value.c: cmp() і CMP_OP; NaN (лише ПК) дає c == 0, тож «рівно» — «ні менше, ні більше» */
#ifdef GM_REAL_DOUBLE
#define GMN_BELOW(a, b) (gmn_sub((a), (b)) < 0)
#define GMN_ABOVE(a, b) (gmn_sub((a), (b)) > 0)
#else
#define GMN_BELOW(a, b) (gmn_sub((a), (b)) <= -GM_CMP_EPSILON)
#define GMN_ABOVE(a, b) (gmn_sub((a), (b)) >= GM_CMP_EPSILON)
#endif
static inline int gmn_lt(gm_real a, gm_real b) { return GMN_BELOW(a, b); }
static inline int gmn_gt(gm_real a, gm_real b) { return GMN_ABOVE(a, b); }
static inline int gmn_le(gm_real a, gm_real b) { return !GMN_ABOVE(a, b); }
static inline int gmn_ge(gm_real a, gm_real b) { return !GMN_BELOW(a, b); }
static inline int gmn_ne(gm_real a, gm_real b) {
#ifdef GM_REAL_DOUBLE
    gm_real d = gmn_sub(a, b);
    return d < 0 || d > 0;
#else
    gm_real d = gmn_sub(a, b);
    return d <= -GM_CMP_EPSILON || d >= GM_CMP_EPSILON;
#endif
}
static inline int gmn_eq(gm_real a, gm_real b) { return !gmn_ne(a, b); }

/* Раннер GM 7.0 (lengthdir_x / _y 0x5536a8, 0x553734; hspeed, vspeed, speed, direction 0x4ac618, 0x4ac800): число, ближче за
 * 0.0001 до цілого, стає цілим (0 — додатним). На EE cvt.w.s насичує, тож |v| ≥ 2^31 лишається собою. */
static inline gm_real gmn_fudge(gm_real v) {
    gm_real r, d;
#ifndef _EE
    if (!(v > (gm_real)GMLIT(-2147483000.0) && v < (gm_real)GMLIT(2147483000.0))) return v;
#endif
    r = (gm_real)(int)(v < 0 ? v - (gm_real)GMLIT(0.5) : v + (gm_real)GMLIT(0.5));
    d = v - r;
    return d < (gm_real)GMLIT(0.0001) && d > (gm_real)GMLIT(-0.0001) ? r : v;
}

static inline int gmn_truthy(gm_real r) { return r >= (gm_real)GMLIT(0.5); }   /* gm_truthy числа */

/* Вбудовані функції без масиву аргументів (codegen_c.py: TYPED_BUILTINS): ті самі вирази, що в gmb_* (builtins.c,
 * draw.c), порядок операндів EE — як у зібраних gmb_*; рівність на ПК звіряє test_typeinfer.py */
gm_real gmn_floor(gm_real x);
gm_real gmn_abs(gm_real x);
gm_real gmn_lengthdir_x(gm_real len, gm_real dir);
gm_real gmn_lengthdir_y(gm_real len, gm_real dir);
gm_real gmn_point_distance(gm_real x1, gm_real y1, gm_real x2, gm_real y2);
gm_real gmn_merge_color(gm_real c1, gm_real c2, gm_real amount);
void    gmn_draw_sprite_ext(GMCtx *ctx, gm_real spr, gm_real sub, gm_real x, gm_real y, gm_real xs, gm_real ys,
                            gm_real rot, gm_real col, gm_real alpha);
gm_real gm_random(gm_real bound);                                       /* rt.h — самі вже без GMValue */
gm_real gm_round(gm_real r);
gm_real gm_point_direction(gm_real x1, gm_real y1, gm_real x2, gm_real y2);

/* Число з GMValue, яке typeinfer.py вважає не рядком. Сторож (лише ПК): рядок тут — помилка рантайму, а не тихий 0 */
#ifdef _EE
static inline gm_real gmn_num(GMValue v) { return v.r; }
#else
static inline gm_real gmn_num(GMValue v) {
    if (v.s) gm_runtime_error("typeinfer: string in a numeric expression");
    return v.r;
}
#endif
/* аргумент скрипта: gm_arg — за межами argc 0 */
static inline gm_real gmn_arg(GMCtx *ctx, int n) { return n < ctx->argc ? gmn_num(ctx->argv[n]) : (gm_real)0; }

#endif
