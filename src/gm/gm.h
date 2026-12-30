/*
 * gm.h — інтерфейс рантайму GameMaker 7, під який генерується транспільований код (src/game/).
 *
 * Принципи:
 *  - уся семантика, в якій є сумнів (truthy, порівняння дійсних, div/mod, repeat, перетворення
 *    в ціле), живе в ОДНОМУ місці — функціях рантайму, а не в генераторі коду;
 *  - тип дійсного числа: float на PS2 (docs/ARCHITECTURE.md, розділ 4), double на PC-збірці з
 *    -DGM_REAL_DOUBLE — для пошуку розбіжностей точності (DEVIATION D-45: у GM real — double);
 *  - числові літерали в згенерованому коді проходять через GMLIT(): 1.5 -> 1.5f у режимі float.
 */
#ifndef GM_H
#define GM_H

#include <stddef.h>
#include <stdint.h>

#ifdef GM_REAL_DOUBLE
typedef double gm_real;
#define GMLIT(x) (x)
#else
typedef float gm_real;
#define GMLIT(x) (x##f)
#define GM_CMP_EPSILON (1e-13f * 536870912.0f)   /* допуск порівнянь float (value.c: cmp) */
#endif

/* Значення GML: дійсне число або рядок (s != NULL). Пам'ять рядків належить рантайму. */
typedef struct {
    gm_real r;
    const char *s;
} GMValue;

typedef struct GMInstance GMInstance;

/* Контекст виконання коду: self/other та аргументи скрипта. */
typedef struct GMCtx {
    GMInstance *self;
    GMInstance *other;
    int argc;
    const GMValue *argv;
} GMCtx;

typedef GMValue (*GMScriptFn)(GMCtx *ctx);
typedef GMValue (*GMBuiltinFn)(GMCtx *ctx, int argc, const GMValue *argv);

/* ---- конструктори значень ---- */
static inline GMValue gm_num(gm_real r) { GMValue v; v.r = r; v.s = 0; return v; }
#define GM_NUM(x) gm_num((gm_real)GMLIT(x))
#define GM_UNDEF gm_num((gm_real)0)
char *gm_str_alloc(size_t n);               /* рядок гри на n символів (value.c: реєструється для збирання) */
void gm_str_gc_begin(void);
const char *gm_str_keep(const char *p);     /* корінь: зберегти повернуту адресу */
extern const char *gm_str_old_lo, *gm_str_old_hi;
/* корінь із відсіканням без виклику: літерали, маркер «не задано» й 0 лежать поза діапазоном блоків рядків */
#define GM_STR_KEEP(sp) do { const char *p_ = (sp); \
        if ((uintptr_t)p_ >= (uintptr_t)gm_str_old_lo && (uintptr_t)p_ < (uintptr_t)gm_str_old_hi) (sp) = gm_str_keep(p_); } while (0)
void gm_str_gc_end(void);
unsigned long gm_str_pending(void);
unsigned long gm_str_live_bytes(void);
extern unsigned long gm_str_total_bytes;
/* R1.9.1 (д): скільки разів FPU дав для цілих операндів не точний результат (+/- і *; value.c) */
extern unsigned long gm_fpu_fix_add, gm_fpu_fix_mul;
GMValue gm_str_lit(int id);                 /* рядковий літерал з таблиці транспілятора */

/* ---- операції (семантика GM7; сумнівні місця позначені в value.c) ---- */
int     gm_truthy(GMValue a);
GMValue gm_add(GMValue a, GMValue b);
GMValue gm_sub(GMValue a, GMValue b);
GMValue gm_mul(GMValue a, GMValue b);
GMValue gm_div(GMValue a, GMValue b);
GMValue gm_idiv(GMValue a, GMValue b);
GMValue gm_mod(GMValue a, GMValue b);
GMValue gm_lt(GMValue a, GMValue b);
GMValue gm_le(GMValue a, GMValue b);
GMValue gm_eq(GMValue a, GMValue b);
GMValue gm_ne(GMValue a, GMValue b);
GMValue gm_ge(GMValue a, GMValue b);
GMValue gm_gt(GMValue a, GMValue b);
GMValue gm_and(GMValue a, GMValue b);
GMValue gm_or(GMValue a, GMValue b);
GMValue gm_xor(GMValue a, GMValue b);
GMValue gm_band(GMValue a, GMValue b);
GMValue gm_bor(GMValue a, GMValue b);
GMValue gm_bxor(GMValue a, GMValue b);
GMValue gm_shl(GMValue a, GMValue b);
GMValue gm_shr(GMValue a, GMValue b);
GMValue gm_neg(GMValue a);
GMValue gm_not(GMValue a);
GMValue gm_bnot(GMValue a);
int     gm_repeat_count(GMValue a);         /* кількість ітерацій repeat */

/* ---- змінні ----
 * Інстанс: id < GM_INST_BUILTIN_COUNT — вбудовані (x, image_index, ...), далі — змінні гри.
 * Глобальні: id < GM_GLOBAL_BUILTIN_COUNT — вбудовані (room, view_xview, ...), далі — global.* / globalvar.
 * Масиви: a[i] ≡ a[0,i] (як у GM). */
GMValue gm_iget(GMInstance *inst, int var);
void    gm_iset(GMInstance *inst, int var, GMValue v);
GMValue gm_iget2(GMInstance *inst, int var, GMValue i, GMValue j);
void    gm_iset2(GMInstance *inst, int var, GMValue i, GMValue j, GMValue v);
GMValue gm_gget(int var);
void    gm_gset(int var, GMValue v);
void    gm_globalvar_exec(int k);   /* інструкція globalvar (runtime.c) */
GMValue gm_gget2(int var, GMValue i, GMValue j);
void    gm_gset2(int var, GMValue i, GMValue j, GMValue v);
/* obj.var: obj — self(-1), other(-2), all(-3), noone(-4), global(-5), індекс об'єкта або id інстанса.
 * Запис у obj.var для об'єкта змінює ВСІ його інстанси (семантика GM). */
GMValue gm_fget(GMCtx *ctx, GMValue obj, int var);
void    gm_fset(GMCtx *ctx, GMValue obj, int var, GMValue v);
GMValue gm_fget2(GMCtx *ctx, GMValue obj, int var, GMValue i, GMValue j);
void    gm_fset2(GMCtx *ctx, GMValue obj, int var, GMValue i, GMValue j, GMValue v);

/* ---- аргументи скриптів ---- */
GMValue gm_arg(GMCtx *ctx, int n);
void    gm_arg_set(GMCtx *ctx, int n, GMValue v);
GMValue gm_argi(GMCtx *ctx, GMValue n);
void    gm_argi_set(GMCtx *ctx, GMValue n, GMValue v);

/* ---- виклики ---- */
GMValue gm_call_script(GMScriptFn fn, GMCtx *ctx, int argc, const GMValue *argv);

/* ---- with: ітерація по знімку інстансів цілі ---- */
typedef struct {
    GMInstance **list;   /* знімок (пам'ять — scratch-арена рантайму, звільняється після події) */
    int count;
    int pos;
    GMCtx base;
} GMWith;
void gm_with_begin(GMWith *w, GMCtx *ctx, GMValue target);
int  gm_with_next(GMWith *w, GMCtx *out);
void gm_with_set_solid(GMCtx *ctx, GMValue target, GMValue v);   /* with <ціль> solid = <стала> (codegen_c.py) */

/* ---- помилки виконання (аналог повідомлень GM) ---- */
void gm_runtime_error(const char *msg);

#endif /* GM_H */
