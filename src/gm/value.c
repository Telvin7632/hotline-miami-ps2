/*
 * value.c — операції над значеннями GML (спільно для PS2 і PC).
 *
 * Семантика звірена з OpenGMK (gm8emulator/src/gml/value.rs, math.rs, runtime.rs):
 *   - істинність: real >= 0.5; рядок — хибність (без помилки);
 *   - порівняння дійсних: точне в double (раннер GM 7.0), з допуском у float (див. GM_CMP_EPSILON), змішані типи — помилка;
 *   - div = trunc(a/b), mod = a - trunc(a/b)*b (раннер GM 7.0 0x52a68a, 0x52a71e; у OpenGMK div — floor), ділення на 0 — без
 *     помилки (inf/nan; раннер — «Division by 0.», у грі не трапляється);
 *   - цілі для бітових операцій і repeat — банківське округлення (Round у Delphi);
 *   - and/or/xor без короткого замикання (лівий операнд, потім правий — забезпечує генератор).
 * Звірено з раннером GM 7.0 (функція бінарних операцій 0x52a4e0): docs/GM7_RUNNER.md, розділ 13.
 */
#include "gm.h"
#include "gm_typed.h"
#include "alloc_log.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef GM_REAL_DOUBLE
#define R_FLOOR floor
#define R_FMOD fmod
#define R_TRUNC trunc
#else
#define R_FLOOR floorf
#define R_FMOD fmodf
#define R_TRUNC truncf
#endif

/* 64-бітні цілі ↔ gm_real без перетворень libgcc: на EE __floatundisf / __fixsfdi рахують через
 * емуляцію double (docs/ARCHITECTURE.md, розділ 4). Частини по 16 біт перетворюються точно (cvt.s.w). */
#ifdef GM_REAL_DOUBLE
gm_real gm_u64_to_real(unsigned long long u) { return (gm_real)u; }
long long gm_real_to_i64(gm_real r) { return (long long)r; }
#else
static gm_real u32_to_real(unsigned v) { return (gm_real)(int)(v >> 16) * 65536.0f + (gm_real)(int)(v & 0xFFFFu); }
gm_real gm_u64_to_real(unsigned long long u) {
    return u32_to_real((unsigned)(u >> 32)) * 4294967296.0f + u32_to_real((unsigned)u);
}
/* Відкидання дробової частини, як (long long)r; |r| < 2^62. */
long long gm_real_to_i64(gm_real r) {
    gm_real a = r < 0 ? -r : r;
    gm_real hi = floorf(a * (1.0f / 4294967296.0f));
    gm_real lo = a - hi * 4294967296.0f;            /* точно: обидва кратні ulp(a) */
    gm_real lh = floorf(lo * (1.0f / 65536.0f));
    gm_real ll = lo - lh * 65536.0f;                /* 0 ≤ ll < 65536, з дробовою частиною */
    unsigned long long u = ((unsigned long long)(unsigned)(int)hi << 32) | ((unsigned long long)(unsigned)(int)lh << 16);
    u += (unsigned long long)(unsigned)(int)ll;     /* (int) відкидає дріб */
    return r < 0 ? -(long long)u : (long long)u;
}
#endif

static GMValue type_error(const char *op) {
    gm_runtime_error(op);
    return GM_UNDEF;
}

/* Банківське округлення (Round у Delphi — Int64), як ieee_round в OpenGMK. 64 біти на всіх платформах: раніше `long`
 * (32 біти на EE і Windows, 64 — на Linux x86_64) давав різні результати бітових операцій на PC і PS2 (аудит 2026-12-16,
 * P1.3). Раннер GM 7.0 (0x52aa6e…): операнди — Round до Int64, результат — знаковий Int64; гра зсувів не має, `&` — один. */
static long long gm_to_int(gm_real r) {
#ifdef GM_REAL_DOUBLE
    gm_real f = R_FLOOR(r);
    gm_real d = r - f;
    long long i = (long long)f;
#else
    gm_real f, d;
    long i;
    /* |r| ≥ 2^31: у float це вже ціле (ulp ≥ 256) — округлювати нічого; без __fixsfdi на EE */
    if (r >= (gm_real)GMLIT(2147483648.0) || r < (gm_real)GMLIT(-2147483648.0)) return gm_real_to_i64(r);
    f = R_FLOOR(r);
    d = r - f;
    i = (long)f;
#endif
    if (d > (gm_real)GMLIT(0.5)) return i + 1;
    if (d < (gm_real)GMLIT(0.5)) return i;
    return (i % 2 == 0) ? i : i + 1;
}
/* знакове 64-бітне → gm_real без __floatdisf (EE) */
static gm_real i64_to_real(long long v) {
    return v < 0 ? -gm_u64_to_real(0ull - (unsigned long long)v) : gm_u64_to_real((unsigned long long)v);
}

int gm_truthy(GMValue a) {
    if (a.s) return 0;
    return a.r >= (gm_real)GMLIT(0.5);
}

/* ---- рядки, створені під час гри (конкатенація, string(), string_copy …) ----
 * GMValue — це вказівник без лічильника посилань, значення копіюються вільно (змінні, масиви, ds_list, аргументи),
 * тож рядок не можна звільнити в місці створення. Рядки виділяються послідовно в блоках («покоління»), а рантайм
 * наприкінці кадру, коли тимчасових значень у C-коді вже немає, переносить досяжні з коренів рядки в нове
 * покоління (gm_str_keep повертає нову адресу — корінь її записує) і звільняє старі блоки цілком
 * (runtime.c: strings_collect). Вартість збирання — перегляд коренів + копія живих рядків; окремих malloc / free
 * на рядок немає (на EE free() ~1 700 рядків за один кадр коштував 15.6 мс — перший варіант із хеш-множиною).
 * Літерали з таблиці транспілятора й службові вказівники лежать поза блоками — gm_str_keep їх не чіпає.
 * Семантику GML це не змінює: рядки незмінні, порівнюються за вмістом. */
typedef struct StrBlk {
    struct StrBlk *next;
    size_t used, cap;
    char *fwd_pad;   /* вирівнювання data на розмір вказівника */
} StrBlk;
#define STR_BLK_DATA(b) ((char *)((b) + 1))
#define STR_HDR sizeof(char *)                 /* перед кожним рядком: адреса копії в новому поколінні або 0 */
#define STR_BLK_MIN (16u * 1024u)
static StrBlk *s_blk;                          /* поточне покоління (перший — той, у який виділяємо) */
static StrBlk *s_old;                          /* покоління, яке збирається (між gm_str_gc_begin і _end) */
static int s_gc_failed;
const char *gm_str_old_lo, *gm_str_old_hi;     /* межі адрес блоків, що збираються: швидке відсікання в GM_STR_KEEP */
static unsigned long s_str_pending;            /* байтів виділено від останнього збирання */
unsigned long gm_str_total_bytes;              /* усього байтів рядків від старту (статистика) */
static unsigned long s_str_live_bytes;         /* байтів у поточному поколінні */

char *gm_str_alloc(size_t n) {   /* буфер на n символів + 0; 0 — немає пам'яті */
    size_t need = (STR_HDR + n + 1 + (STR_HDR - 1)) & ~(STR_HDR - 1);
    char *p;
    if (!s_blk || s_blk->cap - s_blk->used < need) {
        size_t cap = need > STR_BLK_MIN ? need : STR_BLK_MIN;
        StrBlk *b = (StrBlk *)malloc(sizeof(StrBlk) + cap);
        if (!b) { gm_alloc_fail("string block", (unsigned long)(sizeof(StrBlk) + cap)); return 0; }
        b->used = 0;
        b->cap = cap;
        if (s_blk && need > STR_BLK_MIN) {   /* великий рядок — окремим блоком за поточним, поточний лишається */
            b->next = s_blk->next;
            s_blk->next = b;
        } else {
            b->next = s_blk;
            s_blk = b;
        }
        p = STR_BLK_DATA(b);
        b->used = need;
    } else {
        p = STR_BLK_DATA(s_blk) + s_blk->used;
        s_blk->used += need;
    }
    *(char **)(void *)p = 0;
    s_str_pending += (unsigned long)need;
    s_str_live_bytes += (unsigned long)need;
    gm_str_total_bytes += (unsigned long)need;
    return p + STR_HDR;
}
unsigned long gm_str_pending(void) { return s_str_pending; }
unsigned long gm_str_live_bytes(void) { return s_str_live_bytes; }

void gm_str_gc_begin(void) {
    const StrBlk *b;
    gm_str_old_lo = gm_str_old_hi = 0;
    for (b = s_blk; b; b = b->next) {
        const char *lo = STR_BLK_DATA(b), *hi = lo + b->used;
        if (!gm_str_old_lo || (uintptr_t)lo < (uintptr_t)gm_str_old_lo) gm_str_old_lo = lo;
        if ((uintptr_t)hi > (uintptr_t)gm_str_old_hi) gm_str_old_hi = hi;
    }
    s_old = s_blk;
    s_blk = 0;
    s_gc_failed = 0;
    s_str_live_bytes = 0;
}
/* Корінь посилається на p: повертає адресу, яку корінь має зберегти (копія в новому поколінні або сам p). */
const char *gm_str_keep(const char *p) {
    const StrBlk *b;
    char *q;
    size_t n;
    if (!p) return p;
    for (b = s_old; b; b = b->next)
        if ((uintptr_t)p >= (uintptr_t)STR_BLK_DATA(b) && (uintptr_t)p < (uintptr_t)(STR_BLK_DATA(b) + b->used)) break;
    if (!b) return p;                                   /* не рядок гри (літерал тощо) або вже в новому поколінні */
    q = *(char **)(void *)(p - STR_HDR);
    if (q) return q;                                    /* уже перенесено (на рядок посилається кілька коренів) */
    if (s_gc_failed) return p;
    n = strlen(p);
    q = gm_str_alloc(n);
    if (!q) { s_gc_failed = 1; return p; }              /* немає пам'яті: решта лишається в старих блоках */
    memcpy(q, p, n + 1);
    *(char **)(void *)(p - STR_HDR) = q;
    return q;
}
void gm_str_gc_end(void) {
    StrBlk *b, *nx;
    if (s_gc_failed) {
        /* старі блоки лишаються живими (на частину рядків корені ще посилаються): повертаємо їх у покоління
         * й обнуляємо адреси копій, щоб наступне збирання не прийняло їх за чинні */
        for (b = s_old; b; b = nx) {
            char *p = STR_BLK_DATA(b), *end = p + b->used;
            nx = b->next;
            while (p < end) {
                size_t n = strlen(p + STR_HDR);
                *(char **)(void *)p = 0;
                p += (STR_HDR + n + 1 + (STR_HDR - 1)) & ~(STR_HDR - 1);
            }
            s_str_live_bytes += (unsigned long)b->used;
            if (s_blk) { b->next = s_blk->next; s_blk->next = b; }
            else { b->next = 0; s_blk = b; }
        }
    } else {
        for (b = s_old; b; b = nx) { nx = b->next; free(b); }
    }
    s_old = 0;
    gm_str_old_lo = gm_str_old_hi = 0;
    s_str_pending = 0;
}

static const char *str_concat(const char *a, const char *b) {
    size_t la = strlen(a), lb = strlen(b);
    char *s = gm_str_alloc(la + lb);
    if (!s) {
        gm_runtime_error("out of memory (string)");
        return "";
    }
    memcpy(s, a, la);
    memcpy(s + la, b, lb + 1);
    return s;
}

/* R1.9.1 (д): точна арифметика цілих. На консолі сума комбо (добутки цілих, scrScoreDraw.gml:7) виходить
 * дробовою («5400.00»), у PCSX2 і на PC — ні; гіпотеза — FPU EE дає похибку в останньому біті навіть для
 * представних цілих результатів. Раннер GM рахує в double, де сума / різниця / добуток цілих точні; тут, якщо обидва
 * операнди цілі й результат заліза за модулем ≤ 2^24, результат береться з цілочисельної операції EE. На IEEE-FPU
 * (PC, PCSX2) це побітово той самий результат — гілка нейтральна; лічильники рахують, скільки разів залізо
 * розійшлося з точним значенням (рядок вимірів DEBUG). Поза межею 2^24 — результат FPU, як раніше (D-45). */
#ifndef GM_FPU_ADD   /* сирі операції FPU; тест test_codegen_exec.py (TestFpuFaultExact) підміняє їх збійними */
#define GM_FPU_ADD(a, b) ((a) + (b))
#define GM_FPU_SUB(a, b) ((a) - (b))
#define GM_FPU_MUL(a, b) ((a) * (b))
#else
#define GM_FPU_INJECTED 1
#endif
#define EXACT_LIM ((gm_real)16777216)
unsigned long gm_fpu_fix_add, gm_fpu_fix_mul;
static inline int exact_int(gm_real x, int *out) {
    int i;
    if (!(x > -EXACT_LIM && x < EXACT_LIM)) return 0;
    i = (int)x;
    if ((gm_real)i != x) return 0;
    *out = i;
    return 1;
}
static inline gm_real exact_fix(gm_real hw, int exact, unsigned long *cnt) {
    gm_real e;
    if (!exact || !(hw >= -EXACT_LIM && hw <= EXACT_LIM)) return hw;   /* 0: знак нуля (−0) — як у FPU */
    e = (gm_real)exact;
    if (e != hw) (*cnt)++;
    return e;
}
static inline gm_real r_add(gm_real a, gm_real b) {
#ifdef GM_FPU_INJECTED
    gm_real r = GM_FPU_ADD(a, b);
    int ia, ib;
    if (exact_int(a, &ia) && exact_int(b, &ib)) return exact_fix(r, ia + ib, &gm_fpu_fix_add);
    return r;
#else
    return GM_FPU_ADD(a, b);
#endif
}
static inline gm_real r_sub(gm_real a, gm_real b) {
#ifdef GM_FPU_INJECTED
    gm_real r = GM_FPU_SUB(a, b);
    int ia, ib;
    if (exact_int(a, &ia) && exact_int(b, &ib)) return exact_fix(r, ia - ib, &gm_fpu_fix_add);
    return r;
#else
    return GM_FPU_SUB(a, b);
#endif
}
static inline gm_real r_mul(gm_real a, gm_real b) {
    gm_real r = GM_FPU_MUL(a, b);
    int ia, ib;
    /* |r| ≤ 2^24 перевіряє exact_fix до використання добутку; тут лише захист від переповнення int */
    if (exact_int(a, &ia) && exact_int(b, &ib) && r >= -2 * EXACT_LIM && r <= 2 * EXACT_LIM)
        return exact_fix(r, ia * ib, &gm_fpu_fix_mul);
    return r;
}

/* Добуток чисел для типізованого коду (gm_typed.h): той самий r_mul, але множення — gmn_mulf (порядок операндів EE) */
gm_real gmn_mul(gm_real a, gm_real b) {
#ifdef GM_FPU_INJECTED
    return r_mul(a, b);
#else
    gm_real r = gmn_mulf(a, b);
    int ia, ib;
    if (exact_int(a, &ia) && exact_int(b, &ib) && r >= -2 * EXACT_LIM && r <= 2 * EXACT_LIM)
        return exact_fix(r, ia * ib, &gm_fpu_fix_mul);
    return r;
#endif
}

GMValue gm_add(GMValue a, GMValue b) {
    if (!a.s && !b.s) return gm_num(r_add(a.r, b.r));
    if (a.s && b.s) {
        GMValue v;
        v.r = 0;
        v.s = str_concat(a.s, b.s);
        return v;
    }
    return type_error("wrong type of arguments to +");
}

#define NUM_OP(name, expr, msg)                                   \
    GMValue name(GMValue a, GMValue b) {                          \
        if (a.s || b.s) return type_error(msg);                   \
        return gm_num(expr);                                      \
    }
NUM_OP(gm_sub, r_sub(a.r, b.r), "wrong type of arguments to -")
GMValue gm_mul(GMValue a, GMValue b) {
    if (!a.s && !b.s) return gm_num(r_mul(a.r, b.r));
    if (!a.s && b.s) {   /* real * string = повтор рядка (OpenGMK value.rs mul) */
        long long n = gm_to_int(a.r), k;
        size_t lb = strlen(b.s);
        char *s;
        GMValue v;
        if (n <= 0) { v.r = 0; v.s = ""; return v; }
        if (lb && (unsigned long long)n > (unsigned long long)(((size_t)-1 >> 1) / lb))   /* переповнення lb·n */
            return type_error("out of memory (string)");
        s = gm_str_alloc(lb * (size_t)n);
        if (!s) return type_error("out of memory (string)");
        for (k = 0; k < n; k++) memcpy(s + lb * (size_t)k, b.s, lb);
        s[lb * (size_t)n] = 0;
        v.r = 0;
        v.s = s;
        return v;
    }
    return type_error("wrong type of arguments to *");
}

GMValue gm_div(GMValue a, GMValue b) {
    if (a.s || b.s) return type_error("wrong type of arguments to /");
    return gm_num(a.r / b.r);
}

GMValue gm_idiv(GMValue a, GMValue b) {
    if (a.s || b.s) return type_error("wrong type of arguments to div");
    return gm_num(R_TRUNC(a.r / b.r));
}

GMValue gm_mod(GMValue a, GMValue b) {
    if (a.s || b.s) return type_error("wrong type of arguments to mod");
    return gm_num(a.r - R_TRUNC(a.r / b.r) * b.r);
}

/* Порівняння: рядки — побайтово, дійсні — за різницею a − b.
 * Раннер GM 7.0 (docs/GM7_RUNNER.md, функція бінарних операцій 0x52a7f0…): різниця в double порівнюється зі
 * сталою 0.0 (0x52ac24) — ТОЧНО, без допуску. Допуск 1e-13 (CMP_EPSILON в OpenGMK) — це GM8, у грі його немає.
 * Режим double (еталон на PC) тому порівнює точно. DEVIATION(D-45): у режимі float (PS2) потрібен допуск, бо
 * накопичення в float відстає від double на одиниці молодшого розряду: «while a < 1 a += 0.025» у float робить
 * зайвий 41-й крок (0.99999994 < 1), а в double GM7 — 40 (сума ≥ 1): objLevelTitle тоді переповнював merge_color
 * (amount 1.025) і літери назви розділу мигали зеленим і бірюзовим. Величина 1e-13 · 2^29 ≈ 5.4e-5 лишилась
 * від попереднього обґрунтування (кількість ULP допуску GM8); вона більша за похибку накопичення float у грі
 * й менша за найменший крок, який гра порівнює. Величина — GM_CMP_EPSILON (gm.h). */
static int cmp(GMValue a, GMValue b, int *ok) {
    *ok = 1;
    if (!a.s && !b.s) {
        gm_real d = a.r - b.r;
#ifdef GM_REAL_DOUBLE
        return (d < 0) ? -1 : (d > 0) ? 1 : 0;   /* точно, як раннер GM 7.0 */
#else
        return (d <= -GM_CMP_EPSILON) ? -1 : (d >= GM_CMP_EPSILON) ? 1 : 0;
#endif
    }
    if (a.s && b.s) {
        int c = strcmp(a.s, b.s);
        return (c < 0) ? -1 : (c > 0) ? 1 : 0;
    }
    *ok = 0;
    return 0;
}

#define CMP_OP(name, test)                                                  \
    GMValue name(GMValue a, GMValue b) {                                    \
        int ok;                                                             \
        int c = cmp(a, b, &ok);                                             \
        if (!ok) return type_error("cannot compare arguments");             \
        return gm_num((gm_real)((test) ? 1 : 0));                           \
    }
CMP_OP(gm_lt, c < 0)
CMP_OP(gm_le, c <= 0)
CMP_OP(gm_ge, c >= 0)
CMP_OP(gm_gt, c > 0)

CMP_OP(gm_eq, c == 0)
CMP_OP(gm_ne, c != 0)

GMValue gm_and(GMValue a, GMValue b) { return gm_num((gm_real)((gm_truthy(a) && gm_truthy(b)) ? 1 : 0)); }
GMValue gm_or(GMValue a, GMValue b) { return gm_num((gm_real)((gm_truthy(a) || gm_truthy(b)) ? 1 : 0)); }
GMValue gm_xor(GMValue a, GMValue b) { return gm_num((gm_real)((gm_truthy(a) != gm_truthy(b)) ? 1 : 0)); }

#define BIT_OP(name, expr, msg)                                   \
    GMValue name(GMValue a, GMValue b) {                          \
        long long x, y;                                           \
        if (a.s || b.s) return type_error(msg);                   \
        x = gm_to_int(a.r);                                       \
        y = gm_to_int(b.r);                                       \
        return gm_num(i64_to_real(expr));                         \
    }
BIT_OP(gm_band, x & y, "wrong type of arguments to &")
BIT_OP(gm_bor, x | y, "wrong type of arguments to |")
BIT_OP(gm_bxor, x ^ y, "wrong type of arguments to ^")
#define BIT_OP64(name, expr, msg)                                 \
    GMValue name(GMValue a, GMValue b) {                          \
        long long x, y;                                           \
        if (a.s || b.s) return type_error(msg);                   \
        x = gm_to_int(a.r);                                       \
        y = gm_to_int(b.r);                                       \
        return gm_num(gm_u64_to_real(expr));                      \
    }
static unsigned long long safe_shl64(unsigned long long x, long long y) {
    int s = (int)(signed char)y;
    return (s >= 0 && s < 64) ? (x << s) : 0ull;
}
static unsigned long long safe_shr64(unsigned long long x, long long y) {
    int s = (int)(signed char)y;
    return (s >= 0 && s < 64) ? (x >> s) : 0ull;
}
BIT_OP64(gm_shl, safe_shl64((unsigned long long)x, y), "wrong type of arguments to <<")
BIT_OP64(gm_shr, safe_shr64((unsigned long long)x, y), "wrong type of arguments to >>")

GMValue gm_neg(GMValue a) {
    if (a.s) return type_error("wrong type of argument to unary -");
    return gm_num(-a.r);
}
GMValue gm_not(GMValue a) {
    if (a.s) return type_error("wrong type of argument to !");
    return gm_num((gm_real)(gm_truthy(a) ? 0 : 1));
}
GMValue gm_bnot(GMValue a) {   /* !round(x) як u64 (OpenGMK complement) */
    if (a.s) return type_error("wrong type of argument to ~");
    return gm_num(gm_u64_to_real(~(unsigned long long)gm_to_int(a.r)));
}

/* repeat(n): round(n) ітерацій, від'ємне — 0 */
int gm_repeat_count(GMValue a) {
    long long n;
    if (a.s) {
        gm_runtime_error("repeat count is a string");
        return 0;
    }
    n = gm_to_int(a.r);
    return n > 0 ? (n > 0x7FFFFFFFll ? 0x7FFFFFFF : (int)n) : 0;
}
