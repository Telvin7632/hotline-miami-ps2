/*
 * soft_fx.c — малювання в поверхні сцен, де гра щокадру перемальовує поверхню 1200×768 цілком: титри (objCredits: дим —
 * зворотний зв'язок surf2 ↔ surf3) і плівка з датою (objDateRewind). На GPU це дрібниця, а растеризатор soft_surf.c рахує кожен
 * піксель у float: титри йшли по 2 с на кадр, плівка — по 0.53 с (гра автора play15, 2026-12-22).
 *
 * DEVIATION(D-93): сховище зменшене (накладка hud_anchor.py: hm_surf_fx) — дим 200×128 із білінійною вибіркою (в оригіналі для
 * нього теж texture_set_interpolation(true)), плівка 400×256; змішування — цілими зі шкалою альфи GS (0…128), рядками по 4 пікселі.
 * Відмінність від формули ss_draw_rect — до 1 рівня на змішування. Решта поверхонь гри (fx = 0) сюди не потрапляє.
 *
 * Формули (усі чотири канали; A — альфа джерела 0…128, альфа результату — теж через канал A, як у D3D8):
 *   bm_normal: d + ((s − d)·A + 64 >> 7);  bm_add: min(d + v − (v ≥ 128), 255), v = s·A + 64 >> 7 (альфа: d + v, до 128);
 *   суміш рядків: p + ((q − p)·f + 64 >> 7)
 * «− (v ≥ 128)» — точно v·254/255 з округленням: альфа 0.998 титрів у 8 бітах — 254/255, тож яскраве щокадру гасне на 1, і дим
 * має темніші хмари; у шкалі 0…128 вона округлилась би до 1, і за кілька секунд усе злилось би в рівний колір.
 */
#include <math.h>
#include <string.h>
#include "hm_tail.h"
#include "soft_fx.h"
#include "texstore.h"

#define FX_MAX 512   /* найбільша ширина цілі й джерела; ширше — 0 (ss_draw_rect) */

/* ---- ядра ---- */
static int lane(unsigned c, int k) { return (int)((c >> (8 * k)) & 255u); }
static void c_row_mix(unsigned *d, const unsigned *p, const unsigned *q, int f, int n4) {
    int i, k;
    for (i = 0; i < n4 * 4; i++) {
        unsigned o = 0;
        for (k = 0; k < 4; k++) { int a = lane(p[i], k), b = lane(q[i], k); o |= (unsigned)(a + (((b - a) * f + 64) >> 7)) << (8 * k); }
        d[i] = o;
    }
}
static void c_row_norm(unsigned *d, const unsigned *s, int n4) {
    int i, k;
    for (i = 0; i < n4 * 4; i++) {
        int a = (int)(s[i] >> 24);
        unsigned o = 0;
        for (k = 0; k < 4; k++) { int x = lane(d[i], k); o |= (unsigned)(x + (((lane(s[i], k) - x) * a + 64) >> 7)) << (8 * k); }
        d[i] = o;
    }
}
static void c_row_add(unsigned *d, const unsigned *s, int n4) {
    int i, k;
    for (i = 0; i < n4 * 4; i++) {
        int a = (int)(s[i] >> 24);
        unsigned o = 0;
        for (k = 0; k < 4; k++) {
            int v = (lane(s[i], k) * a + 64) >> 7, top = k == 3 ? 128 : 255;
            v += lane(d[i], k) - (k < 3 && v >= 128);
            o |= (unsigned)(v > top ? top : v) << (8 * k);
        }
        d[i] = o;
    }
}
#ifdef _EE
/* 8 півслів за раз: pmulth кладе добутки в LO / HI, pmfhl.lh збирає їхні молодші півслова в тому самому порядку;
 * |добуток + 64| < 32768 (|різниця| ≤ 255, A ≤ 128). Альфа (третє півслово кожного пікселя) → у всі чотири: prevh + pcpyh. */
#define FX_LOOP(body) ".set push\n\t.set noreorder\n\tli $8, 64\n\tpcpyld $8, $8, $8\n\tpcpyh $8, $8\n1:\t" body \
    "bgtz %[n], 1b\n\tnop\n\t.set pop"
HM_TAIL void fx_row_mix(unsigned *d, const unsigned *p, const unsigned *q, int f, int n4) {
    __asm__ volatile(
        "pcpyld $15, %[f], %[f]\n\tpcpyh $15, $15\n\t"
        FX_LOOP(
        "lq $9, 0(%[p])\n\tlq $10, 0(%[q])\n\taddiu %[p], %[p], 16\n\taddiu %[q], %[q], 16\n\t"
        "pextlb $11, $0, $10\n\tpextub $12, $0, $10\n\tpextlb $13, $0, $9\n\tpextub $14, $0, $9\n\t"
        "psubh $11, $11, $13\n\tpsubh $12, $12, $14\n\t"
        "pmulth $11, $11, $15\n\tpmfhl.lh $11\n\tpmulth $12, $12, $15\n\tpmfhl.lh $12\n\t"
        "paddh $11, $11, $8\n\tpaddh $12, $12, $8\n\tpsrah $11, $11, 7\n\tpsrah $12, $12, 7\n\t"
        "paddh $11, $11, $13\n\tpaddh $12, $12, $14\n\tppacb $11, $12, $11\n\t"
        "addiu %[n], %[n], -1\n\tsq $11, 0(%[d])\n\taddiu %[d], %[d], 16\n\t")
        : [d] "+r"(d), [p] "+r"(p), [q] "+r"(q), [n] "+r"(n4) : [f] "r"(f)
        : "$8", "$9", "$10", "$11", "$12", "$13", "$14", "$15", "hi", "lo", "memory");
}
HM_TAIL void fx_row_norm(unsigned *d, const unsigned *s, int n4) {
    __asm__ volatile(FX_LOOP(
        "lq $9, 0(%[s])\n\tlq $10, 0(%[d])\n\taddiu %[s], %[s], 16\n\t"
        "pextlb $11, $0, $9\n\tpextub $12, $0, $9\n\tpextlb $13, $0, $10\n\tpextub $14, $0, $10\n\t"
        "prevh $15, $11\n\tprevh $24, $12\n\tpcpyh $15, $15\n\tpcpyh $24, $24\n\t"
        "psubh $11, $11, $13\n\tpsubh $12, $12, $14\n\t"
        "pmulth $11, $11, $15\n\tpmfhl.lh $11\n\tpmulth $12, $12, $24\n\tpmfhl.lh $12\n\t"
        "paddh $11, $11, $8\n\tpaddh $12, $12, $8\n\tpsrah $11, $11, 7\n\tpsrah $12, $12, 7\n\t"
        "paddh $11, $11, $13\n\tpaddh $12, $12, $14\n\tppacb $11, $12, $11\n\t"
        "addiu %[n], %[n], -1\n\tsq $11, 0(%[d])\n\taddiu %[d], %[d], 16\n\t")
        : [d] "+r"(d), [s] "+r"(s), [n] "+r"(n4) :
        : "$8", "$9", "$10", "$11", "$12", "$13", "$14", "$15", "$24", "hi", "lo", "memory");
}
static unsigned short s_top[16] __attribute__((aligned(16))) HM_BSS_TAIL = { 255, 255, 255, 128, 255, 255, 255, 128, 1, 1, 1, 0, 1, 1, 1, 0 };
HM_TAIL void fx_row_add(unsigned *d, const unsigned *s, int n4) {
    __asm__ volatile("lq $25, 0(%[top])\n\tlq $2, 16(%[top])\n\t" FX_LOOP(
        "lq $9, 0(%[s])\n\tlq $10, 0(%[d])\n\taddiu %[s], %[s], 16\n\t"
        "pextlb $11, $0, $9\n\tpextub $12, $0, $9\n\tpextlb $13, $0, $10\n\tpextub $14, $0, $10\n\t"
        "prevh $15, $11\n\tprevh $24, $12\n\tpcpyh $15, $15\n\tpcpyh $24, $24\n\t"
        "pmulth $11, $11, $15\n\tpmfhl.lh $11\n\tpmulth $12, $12, $24\n\tpmfhl.lh $12\n\t"
        "paddh $11, $11, $8\n\tpaddh $12, $12, $8\n\tpsrlh $11, $11, 7\n\tpsrlh $12, $12, 7\n\t"
        "psrlh $9, $11, 7\n\tpsrlh $10, $12, 7\n\tpand $9, $9, $2\n\tpand $10, $10, $2\n\tpsubh $11, $11, $9\n\tpsubh $12, $12, $10\n\t"
        "paddh $11, $11, $13\n\tpaddh $12, $12, $14\n\tpminh $11, $11, $25\n\tpminh $12, $12, $25\n\tppacb $11, $12, $11\n\t"
        "addiu %[n], %[n], -1\n\tsq $11, 0(%[d])\n\taddiu %[d], %[d], 16\n\t")
        : [d] "+r"(d), [s] "+r"(s), [n] "+r"(n4) : [top] "r"(s_top)
        : "$2", "$8", "$9", "$10", "$11", "$12", "$13", "$14", "$15", "$24", "$25", "hi", "lo", "memory");
}
#else
void fx_row_mix(unsigned *d, const unsigned *p, const unsigned *q, int f, int n4) { c_row_mix(d, p, q, f, n4); }
void fx_row_norm(unsigned *d, const unsigned *s, int n4) { c_row_norm(d, s, n4); }
void fx_row_add(unsigned *d, const unsigned *s, int n4) { c_row_add(d, s, n4); }
#endif

/* o[i] = r[ix[i]]·(128 − f[i]) + r[ix[i] + 1]·f[i] (з округленням, >> 7) */
static void c_lerp(unsigned *o, const unsigned *r, const short *ix, const short *f, int n) {
    int i;
    for (i = 0; i < n; i++) {
        unsigned p = r[ix[i]], q = r[ix[i] + 1], g = (unsigned)f[i], h = 128u - g;
        o[i] = ((((p & 0x00FF00FFu) * h + (q & 0x00FF00FFu) * g + 0x00400040u) >> 7) & 0x00FF00FFu) |
               ((((p >> 8) & 0x00FF00FFu) * h + ((q >> 8) & 0x00FF00FFu) * g + 0x00400040u) << 1 & 0xFF00FF00u);
    }
}
#ifdef _EE
/* байти p і q через один (pextlb), далі півслова p0 q0 p1 q1 …; phmadh дає чотири суми p·h + q·g; n ≥ 1 */
static HM_TAIL void fx_lerp(unsigned *o, const unsigned *r, const short *ix, const short *f, int n) {
    __asm__ volatile(
        ".set push\n\t.set noreorder\n\t"
        "li $15, 64\n\tpextlw $15, $15, $15\n\tpcpyld $15, $15, $15\n\tli $14, 128\n"
        "1:\tlh $8, 0(%[ix])\n\tlh $9, 0(%[f])\n\taddiu %[ix], %[ix], 2\n\taddiu %[f], %[f], 2\n\t"
        "sll $8, $8, 2\n\tsubu $11, $14, $9\n\taddu $8, $8, %[r]\n\tsll $9, $9, 16\n\t"
        "lwu $12, 0($8)\n\tor $11, $11, $9\n\tlwu $13, 4($8)\n\tpextlw $10, $11, $11\n\t"
        "pextlb $12, $13, $12\n\tpcpyld $10, $10, $10\n\tpextlb $12, $0, $12\n\taddiu %[n], %[n], -1\n\t"
        "phmadh $12, $12, $10\n\tpaddw $12, $12, $15\n\tpsrlw $12, $12, 7\n\tppach $12, $0, $12\n\tppacb $12, $0, $12\n\t"
        "sw $12, 0(%[o])\n\tbgtz %[n], 1b\n\taddiu %[o], %[o], 4\n\t.set pop"
        : [o] "+r"(o), [ix] "+r"(ix), [f] "+r"(f), [n] "+r"(n) : [r] "r"(r)
        : "$8", "$9", "$10", "$11", "$12", "$13", "$14", "$15", "hi", "lo", "memory");
}
#else
#define fx_lerp c_lerp
#endif

/* ---- рядок джерела ---- */
static inline int fl(float v) { int i = (int)v; return (float)i > v ? i - 1 : i; }
static void copy_row(unsigned *o, const SoftSurf *ss, int y) {   /* рядок сховища цілком; останній тексель повторено (clamp) */
    int tx, x = 0;
    for (tx = 0; tx < ss->tx; tx++, x += SS_TILE) {
        const SSTile *t = &ss->tiles[(y >> SS_TILE_SHIFT) * ss->tx + tx];
        int n = ss->sw - x < SS_TILE ? ss->sw - x : SS_TILE, i;
        if (t->px) memcpy(o + x, t->px + ((y & (SS_TILE - 1)) << SS_TILE_SHIFT), (size_t)n * 4u);
        else for (i = 0; i < n; i++) o[x + i] = t->fill;
    }
    o[ss->sw] = o[ss->sw - 1];
}

/* Одним блоком рівно 12 КБ: решта .bss зсувається на кратне 4 КБ, тож розклад D-кешу той самий (docs/PERFORMANCE.md, розділ 3) */
static union {
    struct { unsigned row[FX_MAX + 8], src[2][FX_MAX + 8], mix[FX_MAX + 8]; short ix[FX_MAX + 8], fx[FX_MAX + 8]; } r;
    struct { unsigned p[64], q[64], d[2][64]; } t;   /* fx_selftest */
    unsigned char pad[12288];
} s_b __attribute__((aligned(64)));
#define s_row s_b.r.row
#define s_src s_b.r.src
#define s_mix s_b.r.mix
#define s_ix s_b.r.ix
#define s_fx s_b.r.fx

/* колір і альфа (0…128) фрагмента — функція індексу CLUT */
static void clut_tab(unsigned *tab, const TexEntry *te, const SSVert *a) {
    int i;
    float va = a->a >= 1.0f ? 1.0f : a->a;
    for (i = 0; i < 256; i++) {
        unsigned c = te->clut[i];
        if ((c >> 24) == 0u) { tab[i] = 0u; continue; }   /* прозорі й незаповнені записи — більшість */
        tab[i] = (unsigned)((float)(c & 255u) * a->r + 0.5f) | ((unsigned)((float)((c >> 8) & 255u) * a->g + 0.5f) << 8) |
                 ((unsigned)((float)((c >> 16) & 255u) * a->b + 0.5f) << 16) | ((unsigned)((float)(c >> 24) * (1.0f / 255.0f) * va * 128.0f + 0.5f) << 24);
    }
}
/* x ∈ [*xa, *xb], де lo ≤ a + b·(x + 0.5) < hi (тексельні координати вздовж рядка); 0 — порожньо */
static int span(float a, float b, float lo, float hi, int *xa, int *xb) {
    float p, q, r;
    int l, h;
    if (fabsf(b) < 1.0e-5f) return a >= lo && a < hi;
    r = 1.0f / b;
    p = (lo - a) * r - 0.5f; q = (hi - a) * r - 0.5f;
    if (p > q) { r = p; p = q; q = r; }
    if (p > 100000.0f || q < -100000.0f) return 0;
    l = p < -100000.0f ? -100000 : -fl(-p);
    h = q > 100000.0f ? 100000 : fl(q);
    if (l > *xa) *xa = l;
    if (h < *xb) *xb = h;
    return *xa <= *xb;
}
/* Спрайт — паралелограм, тож тексель — афінна функція пікселя, а «всередині» — те саме, що «тексель у межах непрозорої частини
 * текстури»: ребра окремо не потрібні. Крок по рядку — цілими 16.16. */
HM_TAIL int fx_quad(SoftSurf *s, const SSVert q[4], const SSampler *tex, const SSBlend *bl, const int clip[4]) {
    const TexEntry *te = tex && tex->kind == 2 ? (const TexEntry *)tex->src : 0;
    const float o = 0.5f * (s->scale - 1.0f);
    float ex = q[1].x - q[0].x, ey = q[1].y - q[0].y, fx = q[3].x - q[0].x, fy = q[3].y - q[0].y, det = ex * fy - ey * fx;
    float ux, uy, vx, vy, du = q[1].u - q[0].u, dv = q[3].v - q[0].v, ymin, ymax;
    int ou0, ou1, ov0, ov1, k, y, y0, y1, xc0 = clip[0] > 0 ? clip[0] : 0, xc1 = (clip[2] < s->sw ? clip[2] : s->sw) - 1;
    unsigned tab[256];
    if (!te || te->fmt != TEX_FMT_T8 || bl->fog || bl->src != 5 || bl->dst != 6 || fabsf(det) < 1.0e-6f) return 0;
    if (fabsf(q[1].x + q[3].x - q[0].x - q[2].x) > 0.01f || fabsf(q[1].y + q[3].y - q[0].y - q[2].y) > 0.01f) return 0;
    if (q[1].v != q[0].v || q[3].u != q[0].u || q[2].u != q[1].u || q[2].v != q[3].v) return 0;
    for (k = 1; k < 4; k++) if (q[k].r != q[0].r || q[k].g != q[0].g || q[k].b != q[0].b || q[k].a != q[0].a) return 0;
    k = tex_opaque_bbox((TexEntry *)te, &ou0, &ou1, &ov0, &ov1);
    if (k == 0 || q[0].a <= 0.0f) return 1;
    if (k != 1) { ou0 = ov0 = 0; ou1 = te->w - 1; ov1 = te->h - 1; }
    clut_tab(tab, te, &q[0]);
    det = 1.0f / det;
    ux = du * fy * det; uy = -du * fx * det; vx = -dv * ey * det; vy = dv * ex * det;
    ymin = ymax = q[0].y;
    for (k = 1; k < 4; k++) { if (q[k].y < ymin) ymin = q[k].y; if (q[k].y > ymax) ymax = q[k].y; }
    y0 = fl(ymin + o - 0.5f); y1 = fl(ymax + o + 1.5f);
    if (y0 < clip[1]) y0 = clip[1];
    if (y1 > clip[3]) y1 = clip[3];
    if (y0 < s->fx_y0) y0 = s->fx_y0;
    if (y1 > s->fx_y1) y1 = s->fx_y1;
    for (y = y0; y < y1; y++) {
        float py = (float)y + 0.5f - (q[0].y + o), au = q[0].u + uy * py - ux * (q[0].x + o), av = q[0].v + vy * py - vx * (q[0].x + o);
        int xa = xc0, xb = xc1, iu, iv, su, sv, x;
        if (!span(au, ux, (float)ou0, (float)(ou1 + 1), &xa, &xb) || !span(av, vx, (float)ov0, (float)(ov1 + 1), &xa, &xb)) continue;
        su = (int)(ux * 65536.0f); sv = (int)(vx * 65536.0f);
        iu = (int)((au + ux * ((float)xa + 0.5f)) * 65536.0f); iv = (int)((av + vx * ((float)xa + 0.5f)) * 65536.0f);
        /* округлення на краях: тексель — у межах області (рядок опуклий, тож досить кінців) */
#define IN(U, V) ((U) >= ou0 << 16 && (U) < (ou1 + 1) << 16 && (V) >= ov0 << 16 && (V) < (ov1 + 1) << 16)
        while (xa <= xb && !IN(iu, iv)) { xa++; iu += su; iv += sv; }
        while (xb >= xa && !IN(iu + su * (xb - xa), iv + sv * (xb - xa))) xb--;
#undef IN
        for (x = xa; x <= xb;) {
            const unsigned char *pix = te->pixels;
            const unsigned stride = te->stride;
            int end = ((x >> SS_TILE_SHIFT) + 1) << SS_TILE_SHIFT;
            unsigned *d = ss_tile_writable(&s->tiles[(y >> SS_TILE_SHIFT) * s->tx + (x >> SS_TILE_SHIFT)]), *e;
            if (end > xb + 1) end = xb + 1;
            if (!d) { iu += su * (end - x); iv += sv * (end - x); x = end; continue; }
            d += ((y & (SS_TILE - 1)) << SS_TILE_SHIFT) | (x & (SS_TILE - 1));
            for (e = d + (end - x); d < e; d++, iu += su, iv += sv) {
                unsigned c = tab[pix[(unsigned)(iv >> 16) * stride + (unsigned)(iu >> 16)]], a = c >> 24;
                if (a == 0u) continue;
                if (a >= 128u) *d = c;
                else {   /* = d + ((s − d)·A + 64 >> 7) */
                    unsigned w = *d, h = 128u - a;
                    *d = ((((c & 0x00FF00FFu) * a + (w & 0x00FF00FFu) * h + 0x00400040u) >> 7) & 0x00FF00FFu) |
                         ((((c >> 8) & 0x00FF00FFu) * a + ((w >> 8) & 0x00FF00FFu) * h + 0x00400040u) << 1 & 0xFF00FF00u);
                }
            }
            x = end;
        }
    }
    return 1;
}

HM_TAIL int fx_rect(SoftSurf *s, const SSVert *a, const SSVert *b, const SSampler *tex, const SSBlend *bl, const int clip[4], int linear) {
    const SoftSurf *ss = tex && tex->kind == 1 ? (const SoftSurf *)tex->src : 0;
    const TexEntry *te = tex && tex->kind == 2 ? (const TexEntry *)tex->src : 0;
    const float o = 0.5f * (s->scale - 1.0f);   /* pv_to_ss додає півпікселя, як для повного сховища; тут піксель більший */
    float ax = a->x + o, ay = a->y + o, bx = b->x + o, by = b->y + o, du, dv, uscale = tex ? tex->uscale : 1.0f, va = a->a;
    int x0, x1, y0, y1, xa, n4, x, y, i, add = bl->src == 5 && bl->dst == 2, lim = 0, vlim = 0, have[2] = { -1, -1 }, last = -1, any = 1, va7;
    int straight = 0;                   /* 1:1 без згладжування — рядок джерела як є */
    const unsigned *src = s_row;
    unsigned tab[256];
    if (bl->fog || (!add && !(bl->src == 5 && bl->dst == 6)) || bx <= ax || by <= ay) return 0;
    if (tex && !(ss && ss->sw <= FX_MAX) && !(te && te->fmt == TEX_FMT_T8)) return 0;
    if (ss && (ss == s || a->r < 254.5f / 255.0f || a->g < 254.5f / 255.0f || a->b < 254.5f / 255.0f)) return 0;
    x0 = -fl(-(ax - 0.5f)); x1 = -fl(-(bx - 0.5f)); y0 = -fl(-(ay - 0.5f)); y1 = -fl(-(by - 0.5f));   /* ceil */
    if (x0 < clip[0]) x0 = clip[0];
    if (y0 < clip[1]) y0 = clip[1];
    if (x1 > clip[2]) x1 = clip[2];
    if (y1 > clip[3]) y1 = clip[3];
    if (x0 < 0) x0 = 0;
    if (x1 > s->sw) x1 = s->sw;
    if (y0 < s->fx_y0) y0 = s->fx_y0;
    if (y1 > s->fx_y1) y1 = s->fx_y1;
    if (x0 >= x1 || y0 >= y1 || va <= 0.0f) return 1;
    if (x1 - x0 > FX_MAX) return 0;
    va7 = va >= 1.0f ? 128 : (int)(va * 128.0f + 0.5f);
    xa = x0 & ~3;                       /* поля ліворуч і праворуч до 4 пікселів — з альфою 0: тотожність для обох змішувань */
    n4 = (x1 - xa + 3) >> 2;
    memset(s_row, 0, (size_t)n4 * 16u);
    du = (b->u - a->u) / (bx - ax) * uscale; dv = (b->v - a->v) / (by - ay) * uscale;
    linear = linear && ss != 0;
    if (tex) {
        float u0 = a->u * uscale + (0.5f - ax) * du - (linear ? 0.5f : 0.0f);
        lim = (ss ? ss->sw : te->w) - 1; vlim = (ss ? ss->sh : te->h) - 1;
        for (x = x0; x < x1; x++) {
            float u = u0 + (float)x * du;
            int k = fl(u), f = linear ? (int)((u - (float)k) * 128.0f + 0.5f) : 0;
            if (k < 0) k = f = 0; else if (k > lim) { k = lim; f = 0; }
            s_ix[x - xa] = (short)k; s_fx[x - xa] = (short)f;
        }
        straight = ss && !linear && xa == x0 && s_ix[0] == 0 && va7 == 128 && ((x1 - xa) & 3) == 0;
        for (i = 0; straight && i < x1 - xa; i++) straight = s_ix[i] == i;
    }
    if (te) clut_tab(tab, te, a);
    if (!tex) {
        unsigned c = (unsigned)(a->r * 255.0f + 0.5f) | ((unsigned)(a->g * 255.0f + 0.5f) << 8) | ((unsigned)(a->b * 255.0f + 0.5f) << 16) | ((unsigned)va7 << 24);
        for (x = x0; x < x1; x++) s_row[x - xa] = c;
    }
    for (y = y0; y < y1; y++) {
        if (tex) {
            float v = a->v * uscale + ((float)y + 0.5f - ay) * dv - (linear ? 0.5f : 0.0f);
            int k = fl(v), f = linear ? (int)((v - (float)k) * 128.0f + 0.5f) : 0;
            if (k < 0) k = f = 0; else if (k >= vlim) { k = vlim; f = 0; }
            if (ss) {
                const unsigned *r;
                if (have[k & 1] != k) { copy_row(s_src[k & 1], ss, k); have[k & 1] = k; }
                r = s_src[k & 1];
                if (straight) { src = r; goto put; }
                if (f) {
                    if (have[~k & 1] != k + 1) { copy_row(s_src[~k & 1], ss, k + 1); have[~k & 1] = k + 1; }
                    fx_row_mix(s_mix, r, s_src[~k & 1], f, (ss->sw + 4) >> 2);
                    r = s_mix;
                }
                if (linear) fx_lerp(&s_row[x0 - xa], r, &s_ix[x0 - xa], &s_fx[x0 - xa], x1 - x0);
                else for (i = x0 - xa; i < x1 - xa; i++) s_row[i] = r[s_ix[i]];
                if (va7 != 128) for (i = x0 - xa; i < x1 - xa; i++) s_row[i] = (s_row[i] & 0x00FFFFFFu) | ((((s_row[i] >> 24) * (unsigned)va7 + 64u) >> 7) << 24);
            } else if (k != last) {     /* текст: рядок без непрозорих текселів — тотожність */
                const unsigned char *pr = te->pixels + (unsigned)k * te->stride;
                unsigned orr = 0;
                for (i = x0 - xa; i < x1 - xa; i++) { unsigned c = tab[pr[s_ix[i]]]; s_row[i] = c; orr |= c; }
                last = k;
                any = (orr >> 24) != 0u;
            }
        }
        if (!any) continue;
put:
        for (x = xa; x < x1;) {
            int end = ((x >> SS_TILE_SHIFT) + 1) << SS_TILE_SHIFT;
            unsigned *d = ss_tile_writable(&s->tiles[(y >> SS_TILE_SHIFT) * s->tx + (x >> SS_TILE_SHIFT)]);
            if (end > xa + n4 * 4) end = xa + n4 * 4;
            if (d) {
                d += ((y & (SS_TILE - 1)) << SS_TILE_SHIFT) | (x & (SS_TILE - 1));
                if (add) fx_row_add(d, &src[x - xa], (end - x) >> 2); else fx_row_norm(d, &src[x - xa], (end - x) >> 2);
            }
            x = end;
        }
    }
    return 1;
}

/* Псевдовипадкові й крайні значення: ядра = формули на C (t і t + 3 — різні пари ядер: 4 і 3 взаємно прості) */
HM_TAIL unsigned fx_selftest(void) {
    unsigned *const p = s_b.t.p, *const q = s_b.t.q, (*const d)[64] = s_b.t.d;
    unsigned r = 99u, bad = 0;
    int t, i, k;
    for (t = 0; t < 400; t++) {
        for (i = 0; i < 64; i++) {
            unsigned v[3];
            for (k = 0; k < 3; k++) {
                r = r * 1103515245u + 12345u; v[k] = (r >> 5) & 0x00FFFFFFu;
                if (t & 1) v[k] = ((v[k] & 1u) * 255u) | ((v[k] & 2u) * 0x7F80u) | ((v[k] & 4u) * 0x3FC000u);   /* лише 0 і 255 */
                r = r * 1103515245u + 12345u; v[k] |= (((r >> 9) % 7u) < 2u ? ((r >> 20) & 1u) * 128u : (r >> 12) % 129u) << 24;
            }
            p[i] = v[0]; q[i] = v[1]; d[0][i] = d[1][i] = v[2];
        }
        if (t % 4 == 3) {
            short ix[60], f[60];
            for (i = 0; i < 60; i++) { r = r * 1103515245u + 12345u; ix[i] = (short)((r >> 9) % 63u); f[i] = (short)((r >> 17) % 129u); }
            fx_lerp(d[0], p, ix, f, 60); c_lerp(d[1], p, ix, f, 60);
        } else if (t % 3 == 0) { fx_row_norm(d[0], p, 16); c_row_norm(d[1], p, 16); }
        else if (t % 3 == 1) { fx_row_add(d[0], p, 16); c_row_add(d[1], p, 16); }
        else { fx_row_mix(d[0], p, q, t % 129, 16); c_row_mix(d[1], p, q, t % 129, 16); }
        for (i = 0; i < 64; i++) bad += d[0][i] != d[1][i];
    }
    return bad;
}
