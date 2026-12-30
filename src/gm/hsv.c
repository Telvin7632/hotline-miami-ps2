/*
 * hsv.c — make_color_hsv раннера GM 7.0 (0x554cdc → 0x49be98; docs/GM7_RUNNER.md, розділ 13) без чисел з рухомою комою.
 *
 * Раннер: аргументи — Round, за модулем 256; h = H·360/255 (360 → 0), s = S/255, v = V/255, далі звичайні p, q, t за сектором
 * h/60 і Trunc(канал · 255). Проміжні значення зберігаються в double, вирази рахуються в розширеній точності x87, тому канал,
 * який математично цілий, часто виходить на одиницю меншим: V = 30 дає 29 (V/255 округлилось униз).
 *
 * Тут: точна частка цілих, а коли вона без остачі — ті самі округлення цілими числами (Ext: 64 біти мантиси, як у x87).
 * Перевірка — усі 2^24 трійок проти x87: tools/gmlc/tests/test_hsv.py.
 */
#include "hm_tail.h"

int gm_hsv(int h, int s, int v);   /* оголошено і в rt.h; тут — без залежності від даних гри (тест) */
typedef unsigned long long u64;
typedef struct { u64 m; int e; } Ext;   /* m · 2^e; старший біт m — 1, або m = 0 */

/* m + rest/2^64 (rest — відкинута частина): до найближчого, за рівності — до парного */
static HM_TAIL Ext round_up(u64 m, u64 rest, int e) {
    Ext r;
    if (rest > 1ull << 63 || (rest == 1ull << 63 && (m & 1))) { if (++m == 0) { m = 1ull << 63; e++; } }
    r.m = m;
    r.e = e;
    return r;
}
/* a / d, 1 ≤ d ≤ 255 */
static HM_TAIL Ext ext_div(Ext a, unsigned d) {
    u64 q = a.m / d, r = a.m % d, x = (r << 32) / d, y = (r << 32) % d, m, rest;
    int s = 0;
    if (!a.m) return a;
    while (!(q >> 63 & 1)) { q <<= 1; s++; }   /* s ≤ 8: частка має щонайменше 56 бітів */
    m = q | (s ? x >> (32 - s) : 0);
    rest = (x << (32 + s)) | (y != 0);         /* молодші біти частки й ознака остачі */
    return round_up(m, rest, a.e - s);
}
static HM_TAIL Ext ext_mul(Ext a, Ext b) {
    u64 al = (unsigned)a.m, ah = a.m >> 32, bl = (unsigned)b.m, bh = b.m >> 32, ll = al * bl, m1 = ah * bl + (ll >> 32), m2 = al * bh + (unsigned)m1;
    u64 hi = ah * bh + (m1 >> 32) + (m2 >> 32), lo = (m2 << 32) | (unsigned)ll;
    int e = a.e + b.e + 64;
    Ext z = {0, 0};
    if (!a.m || !b.m) return z;
    if (!(hi >> 63)) { hi = (hi << 1) | (lo >> 63); lo <<= 1; e--; }
    return round_up(hi, lo, e);
}
/* 1 − a, 0 ≤ a ≤ 1 */
static HM_TAIL Ext ext_1m(Ext a) {
    Ext one = {1ull << 63, -63}, r;
    int d = -64 - a.e;
    u64 hi, lo;
    if (!a.m) return one;
    if (d < 0) { r.m = 0; r.e = 0; return r; }   /* a = 1 */
    hi = d ? a.m >> d : a.m;
    lo = d ? a.m << (64 - d) : 0;
    r.m = 0ull - hi - (lo != 0);                 /* 2^64 − a, одиниця — 2^−64 */
    r.e = -64;
    if (lo) return round_up(r.m, 0ull - lo, -64);
    while (!(r.m >> 63)) { r.m <<= 1; r.e--; }
    return r;
}
/* збереження в double: 53 біти */
static HM_TAIL Ext dbl(Ext a) {
    u64 low = a.m & 0x7FF;
    a.m -= low;
    if (low > 0x400 || (low == 0x400 && (a.m & 0x800))) { a.m += 0x800; if (!a.m) { a.m = 1ull << 63; a.e++; } }
    return a;
}
static HM_TAIL Ext ratio(unsigned n, unsigned d) {   /* fild n; fdiv d; fstp qword */
    Ext a = {n, 0};
    if (!n) return a;
    while (!(a.m >> 63)) { a.m <<= 1; a.e--; }
    return dbl(ext_div(a, d));
}

enum { CH_P, CH_Q, CH_T };
/* Trunc(канал · 255), коли точне значення каналу · 255 ціле */
static HM_TAIL unsigned edge(int ch, unsigned H, unsigned S, unsigned V) {
    Ext s = ratio(S, 255), c, v = ratio(V, 255), k255 = {255ull << 56, -56};
    if (ch != CH_P) {
        Ext h = dbl(ext_div(ratio(H * 360u, 255), 60)), f = h;   /* h / 60, далі f = h − сектор (точно) */
        unsigned i = 0;
        if (f.m && f.e > -64) { int sh = -f.e; i = (unsigned)(f.m >> sh); f.m = sh < 64 ? f.m - ((u64)i << sh) : f.m; }
        while (f.m && !(f.m >> 63)) { f.m <<= 1; f.e--; }
        s = ch == CH_Q ? ext_mul(s, f) : ext_mul(ext_1m(f), s);
    }
    c = ext_mul(dbl(ext_mul(ext_1m(s), v)), k255);
    return c.m && c.e > -64 ? (unsigned)(c.m >> -c.e) : 0;
}
/* n / d каналу: з остачею округлення цілого не переступить — проста частка */
static HM_TAIL unsigned chan(int ch, unsigned n, unsigned d, unsigned H, unsigned S, unsigned V) {
    return n % d ? n / d : n ? edge(ch, H, S, V) : 0;
}

/* Trunc(V/255 · 255) = V − 1 для цих V (біт V) */
static const unsigned v_low[8] = {
    0xFFFFFFFEu, 0x55555555u, 0x33333333u, 0x33333333u, 0x0F0F0F0Fu, 0x0F0F0F0Fu, 0x0F0F0F0Fu, 0x0F0F0F0Fu
};

HM_TAIL int gm_hsv(int h, int s, int v) {
    unsigned H = (unsigned)h & 255u, S = (unsigned)s & 255u, V = (unsigned)v & 255u;
    unsigned x = V - (v_low[V >> 5] >> (V & 31) & 1u), hh, i, f, p, q, t, r, g, b;
    if (!S) return (int)(x | x << 8 | x << 16);
    hh = 2u * (H % 255u);
    i = hh / 85u;
    f = hh % 85u;
    p = chan(CH_P, V * (255u - S), 255u, H, S, V);
    q = i & 1 ? chan(CH_Q, V * (21675u - S * f), 21675u, H, S, V) : 0;           /* непарні сектори */
    t = i & 1 ? 0 : chan(CH_T, V * (21675u - S * (85u - f)), 21675u, H, S, V);   /* парні */
    switch (i) {
    case 0:  r = x; g = t; b = p; break;
    case 1:  r = q; g = x; b = p; break;
    case 2:  r = p; g = x; b = t; break;
    case 3:  r = p; g = q; b = x; break;
    case 4:  r = t; g = p; b = x; break;
    default: r = x; g = p; b = q; break;
    }
    return (int)(r | g << 8 | b << 16);
}
