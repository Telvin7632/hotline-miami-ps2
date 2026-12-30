/*
 * gssim.c — хостовий симулятор GS для перевірки src/platform/ps2/plat_gs.c без PCSX2.
 *
 * Не емулятор PS2: лише те підмножество GS, яке використовує plat_gs.c (пакети A+D, передачі
 * текстур), достатнє, щоб отримати знімок кадру «як на PS2» і звірити його з PC-збіркою.
 *  - VRAM: 4 МБ зі справжньою розкладкою пам'яті GS для PSMCT32/CT24 і PSMT8 (сторінки, блоки, стовпчики —
 *    таблиці з відкритого коду PCSX2, pcsx2/GS/GSTables.cpp, як довідник формату заліза). Тому видно
 *    перекриття буферів і переінтерпретацію пам'яті (CT32, прочитаний як PSMT8, — «channel shuffle»);
 *  - растеризація: центри пікселів у цілих координатах (конвенція GS), правило «верх-ліво»;
 *  - MODULATE (Ct·Cv >> 7), туман, ALPHA (A−B)·C >> 7 + D з насиченням, FBMSK, SCISSOR, тест альфи,
 *    CLAMP/REGION_CLAMP, CLUT T8 (CSM1: індекс i читається з лінійної позиції swz(i) CLUT 16×16);
 *  - черга: два пули, як ONESHOT у gsKit; «пізнє» виконання (gssim_set_late(1)) — у наступному
 *    dmaKit_wait_fast, тобто найпізніший момент, коли DMA реально читає пам'ять EE (DMA REF).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gsKit.h"
#include "gssim.h"

#define POOL_BYTES (768u << 10)   /* як main_ps2.c: gsKit_init_global_custom(768 * 1024, …) */
static unsigned char *s_pool[2];
static GSQUEUE s_q;
static int s_pending = -1, s_late, s_noraster;   /* s_noraster — лише розбір команд (профіль платформи) */
static GSGLOBAL *s_gs;
static unsigned long s_errors;

/* ------------------------------------------------------------------ VRAM */
#define VRAM_BYTES (4u << 20)
static unsigned char s_vram[VRAM_BYTES];

/* Розкладка пам'яті GS (довідник: PCSX2 GSTables.cpp). CT32: сторінка 64×32 = 32 блоки 8×8 по 64 слова;
 * T8: сторінка 128×64 = 32 блоки 16×16 по 256 байт. Адреса лінійна: bp (блоки по 256 Б) + сторінка + блок. */
static const unsigned char kBlock32[4][8] = {
    { 0, 1, 4, 5, 16, 17, 20, 21 }, { 2, 3, 6, 7, 18, 19, 22, 23 },
    { 8, 9, 12, 13, 24, 25, 28, 29 }, { 10, 11, 14, 15, 26, 27, 30, 31 } };
static const unsigned char kColumn32[8][8] = {
    { 0, 1, 4, 5, 8, 9, 12, 13 }, { 2, 3, 6, 7, 10, 11, 14, 15 }, { 16, 17, 20, 21, 24, 25, 28, 29 },
    { 18, 19, 22, 23, 26, 27, 30, 31 }, { 32, 33, 36, 37, 40, 41, 44, 45 }, { 34, 35, 38, 39, 42, 43, 46, 47 },
    { 48, 49, 52, 53, 56, 57, 60, 61 }, { 50, 51, 54, 55, 58, 59, 62, 63 } };
static const unsigned char kColumn8[16][16] = {
    { 0, 4, 16, 20, 32, 36, 48, 52, 2, 6, 18, 22, 34, 38, 50, 54 },
    { 8, 12, 24, 28, 40, 44, 56, 60, 10, 14, 26, 30, 42, 46, 58, 62 },
    { 33, 37, 49, 53, 1, 5, 17, 21, 35, 39, 51, 55, 3, 7, 19, 23 },
    { 41, 45, 57, 61, 9, 13, 25, 29, 43, 47, 59, 63, 11, 15, 27, 31 },
    { 96, 100, 112, 116, 64, 68, 80, 84, 98, 102, 114, 118, 66, 70, 82, 86 },
    { 104, 108, 120, 124, 72, 76, 88, 92, 106, 110, 122, 126, 74, 78, 90, 94 },
    { 65, 69, 81, 85, 97, 101, 113, 117, 67, 71, 83, 87, 99, 103, 115, 119 },
    { 73, 77, 89, 93, 105, 109, 121, 125, 75, 79, 91, 95, 107, 111, 123, 127 },
    { 128, 132, 144, 148, 160, 164, 176, 180, 130, 134, 146, 150, 162, 166, 178, 182 },
    { 136, 140, 152, 156, 168, 172, 184, 188, 138, 142, 154, 158, 170, 174, 186, 190 },
    { 161, 165, 177, 181, 129, 133, 145, 149, 163, 167, 179, 183, 131, 135, 147, 151 },
    { 169, 173, 185, 189, 137, 141, 153, 157, 171, 175, 187, 191, 139, 143, 155, 159 },
    { 224, 228, 240, 244, 192, 196, 208, 212, 226, 230, 242, 246, 194, 198, 210, 214 },
    { 232, 236, 248, 252, 200, 204, 216, 220, 234, 238, 250, 254, 202, 206, 218, 222 },
    { 193, 197, 209, 213, 225, 229, 241, 245, 195, 199, 211, 215, 227, 231, 243, 247 },
    { 201, 205, 217, 221, 233, 237, 249, 253, 203, 207, 219, 223, 235, 239, 251, 255 } };
/* T8 має ту саму таблицю блоків у сторінці, що й CT32 */

static unsigned addr32(int x, int y, unsigned bp, unsigned bw) {   /* байтова адреса пікселя CT32/CT24 */
    unsigned page = ((unsigned)x >> 6) + ((unsigned)y >> 5) * bw;
    unsigned word = bp * 64u + page * 2048u + kBlock32[(y >> 3) & 3][(x >> 3) & 7] * 64u + kColumn32[y & 7][x & 7];
    return (word * 4u) & (VRAM_BYTES - 1);
}
static unsigned addr8(int x, int y, unsigned bp, unsigned bw) {    /* байтова адреса текселя PSMT8 */
    unsigned page = ((unsigned)x >> 7) + ((unsigned)y >> 6) * (bw >> 1);
    return (bp * 256u + page * 8192u + kBlock32[(y >> 4) & 3][(x >> 4) & 7] * 256u + kColumn8[y & 15][x & 15]) & (VRAM_BYTES - 1);
}
static unsigned rd32(unsigned a) { return (unsigned)s_vram[a] | ((unsigned)s_vram[a + 1] << 8) | ((unsigned)s_vram[a + 2] << 16) | ((unsigned)s_vram[a + 3] << 24); }
static void wr32(unsigned a, unsigned v, int ct24) {
    s_vram[a] = (unsigned char)v; s_vram[a + 1] = (unsigned char)(v >> 8); s_vram[a + 2] = (unsigned char)(v >> 16);
    if (!ct24) s_vram[a + 3] = (unsigned char)(v >> 24);   /* PSMCT24 не зберігає старший байт */
}

u32 gsKit_texture_size_ee(int w, int h, int psm) {
    switch (psm) {
    case GS_PSM_CT32: case GS_PSM_CT24: return (u32)(w * h * 4);
    case GS_PSM_CT16: return (u32)(w * h * 2);
    case GS_PSM_T8: return (u32)(w * h);
    case GS_PSM_T4: return (u32)(w * h / 2);
    }
    return 0;
}
/* Той самий розрахунок, що в gsKit (блоки 256 Б і мінімальне вирівнювання в сторінці) */
u32 gsKit_texture_size(int w, int h, int psm) {
    int wb, hb, wa, ha;
    if (psm == GS_PSM_CT32 || psm == GS_PSM_CT24) { wb = (w + 7) / 8; hb = (h + 7) / 8; }
    else if (psm == GS_PSM_CT16) { wb = (w + 15) / 16; hb = (h + 7) / 8; }
    else if (psm == GS_PSM_T8) { wb = (w + 15) / 16; hb = (h + 15) / 16; }
    else { wb = (w + 31) / 32; hb = (h + 15) / 16; }
    if (psm == GS_PSM_CT32 || psm == GS_PSM_CT24 || psm == GS_PSM_T8) {
        if (wb <= 2 && hb <= 1) { wa = 1; ha = 1; }
        else if (wb <= 4 && hb <= 2) { wa = 2; ha = 2; }
        else if (wb <= 8 && hb <= 4) { wa = 4; ha = 4; }
        else { wa = 8; ha = 4; }
    } else {
        if (wb <= 1 && hb <= 2) { wa = 1; ha = 1; }
        else if (wb <= 2 && hb <= 4) { wa = 2; ha = 2; }
        else if (wb <= 4 && hb <= 8) { wa = 4; ha = 4; }
        else { wa = 4; ha = 8; }
    }
    wb = (wb + wa - 1) / wa * wa;
    hb = (hb + ha - 1) / ha * ha;
    return (u32)(wb * hb * 256);
}
void gsKit_setup_tbw(GSTEXTURE *t) {
    unsigned al = (t->PSM == GS_PSM_T8 || t->PSM == GS_PSM_T4) ? 128u : 64u;
    t->TBW = ((t->Width + al - 1) & ~(al - 1)) / 64u;
    if (!t->TBW) t->TBW = 1;
}

/* Передача host → local: прямокутник w×h від (0, 0) буфера DBP/DBW/DPSM, рядки підряд */
/* stride — крок рядка в пікселях (0 — щільно, = w) */
static void do_upload(const void *mem, int w, int h, unsigned tbp_bytes, int psm, unsigned tbw, unsigned stride) {
    unsigned bp = tbp_bytes / 256u;
    int x, y, st = stride ? (int)stride : w;
    if (psm == GS_PSM_T8) {
        const unsigned char *p = (const unsigned char *)mem;
        for (y = 0; y < h; y++) for (x = 0; x < w; x++) s_vram[addr8(x, y, bp, tbw)] = p[y * st + x];
    } else if (psm == GS_PSM_CT32) {
        const unsigned *p = (const unsigned *)mem;
        for (y = 0; y < h; y++) for (x = 0; x < w; x++) wr32(addr32(x, y, bp, tbw), p[y * st + x], 0);
    } else if (psm == GS_PSM_CT24) {   /* передача PSMCT24 — щільно по 3 байти RGB; старший байт слова VRAM не змінюється */
        const unsigned char *p = (const unsigned char *)mem;
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                const unsigned char *q = p + 3u * ((unsigned)y * (unsigned)st + (unsigned)x);
                wr32(addr32(x, y, bp, tbw), (unsigned)q[0] | ((unsigned)q[1] << 8) | ((unsigned)q[2] << 16), 1);
            }
    } else {
        s_errors++;
    }
}

/* ------------------------------------------------------------------ черга */
void *gsKit_heap_alloc(GSGLOBAL *gs, int qsize, int bsize, int type) {
    void *p = s_q.pool_cur;
    (void)gs; (void)qsize; (void)type;
    s_q.pool_cur = (unsigned char *)s_q.pool_cur + bsize + 16;
    return p;
}
void gssim_queue_ref(GSGLOBAL *gs, const void *pkt, unsigned qwc) {
    u64 *p = (u64 *)gsKit_heap_alloc(gs, 1, 16, GIF_AD);   /* 32 Б запису */
    p[0] = GSSIM_REF_TAG;
    p[1] = (u64)(uintptr_t)pkt;
    p[2] = qwc;
    p[3] = 0;
}
void gssim_upload_rows(GSGLOBAL *gs, const void *base, unsigned stride, int w, int h, unsigned tbp, int psm, int tbw) {
    u64 *p = (u64 *)gsKit_heap_alloc(gs, 1, 16, GIF_AD);   /* той самий запис, крок рядка (пікселі) — біти 48..63 */
    unsigned px = stride / (psm == GS_PSM_T8 ? 1u : psm == GS_PSM_CT24 ? 3u : 4u);
    p[0] = GSSIM_UPLOAD_TAG;
    p[1] = (u64)(uintptr_t)base;
    p[2] = (u64)(unsigned)w | ((u64)(unsigned)h << 16) | ((u64)(unsigned)tbw << 32) | ((u64)px << 48);
    p[3] = (u64)tbp | ((u64)(unsigned)psm << 32);
}
void gsKit_texture_send_inline(GSGLOBAL *gs, u32 *mem, int w, int h, u32 tbp, u32 psm, u32 tbw, u8 clut) {
    u64 *p = (u64 *)gsKit_heap_alloc(gs, 1, 16, GIF_AD);   /* рівно 32 Б: 4 слова запису */
    p[0] = GSSIM_UPLOAD_TAG;
    p[1] = (u64)(uintptr_t)mem;
    p[2] = (u64)(unsigned)w | ((u64)(unsigned)h << 16) | ((u64)tbw << 32) | ((u64)clut << 40);
    p[3] = (u64)tbp | ((u64)psm << 32);
}

/* ------------------------------------------------------------------ стан GS */
static u64 r_prim, r_rgbaq, r_uv, r_fog, r_tex0, r_clamp, r_tex1, r_alpha, r_frame, r_fogcol, r_test, r_scissor;
typedef struct { float x, y, u, v, r, g, b, a, f; } SV;
static SV s_vq[3];
static int s_nv;

#define F(v, lo, n) ((unsigned)(((v) >> (lo)) & ((1ull << (n)) - 1)))

static unsigned swz_csm1(unsigned i) { return (i & ~0x18u) | ((i & 0x08u) << 1) | ((i & 0x10u) >> 1); }

static int wrap(int c, unsigned wm, unsigned tw, unsigned mn, unsigned mx) {
    int lim = (1 << tw) - 1;
    if (wm == 0) return c & lim;                                      /* REPEAT */
    if (wm == 1) return c < 0 ? 0 : c > lim ? lim : c;                /* CLAMP */
    if (wm == 2) return c < (int)mn ? (int)mn : c > (int)mx ? (int)mx : c;   /* REGION_CLAMP */
    return (int)(((unsigned)c & mn) | mx);                            /* REGION_REPEAT */
}
static unsigned texel(int u, int v) {
    unsigned tbp = F(r_tex0, 0, 14), tbw = F(r_tex0, 14, 6), psm = F(r_tex0, 20, 6);
    unsigned tw = F(r_tex0, 26, 4), th = F(r_tex0, 30, 4), cbp = F(r_tex0, 37, 14);
    u = wrap(u, F(r_clamp, 0, 2), tw, F(r_clamp, 4, 10), F(r_clamp, 14, 10));
    v = wrap(v, F(r_clamp, 2, 2), th, F(r_clamp, 24, 10), F(r_clamp, 34, 10));
    if (psm == GS_PSM_T8) {
        unsigned j = swz_csm1(s_vram[addr8(u, v, tbp, tbw)]);
        return rd32(addr32((int)(j & 15u), (int)(j >> 4), cbp, 1));
    }
    if (psm == GS_PSM_CT32 || psm == GS_PSM_CT24) {
        unsigned c = rd32(addr32(u, v, tbp, tbw));
        return psm == GS_PSM_CT24 ? (c & 0x00FFFFFFu) | 0x80000000u : c;   /* TEXA не моделюється: CT24 → альфа 0x80 */
    }
    s_errors++;
    return 0x80FF00FFu;
}

/* TEX1.MMAG = 1 — білінійна вибірка (--bilinear; типово вимкнена: колишні знімки й хеші — з найближчим текселем) */
static int s_bilinear;
void gssim_set_bilinear(int on) { s_bilinear = on; }
static unsigned texel_linear(float u, float v) {
    int iu = (int)floorf(u - 0.5f), iv = (int)floorf(v - 0.5f), k;
    int fu = (int)((u - 0.5f - (float)iu) * 16.0f), fv = (int)((v - 0.5f - (float)iv) * 16.0f);
    unsigned a = texel(iu, iv), b = texel(iu + 1, iv), c = texel(iu, iv + 1), d = texel(iu + 1, iv + 1), o = 0;
    for (k = 0; k < 32; k += 8)
        o |= ((((a >> k) & 255u) * (unsigned)((16 - fu) * (16 - fv)) + ((b >> k) & 255u) * (unsigned)(fu * (16 - fv)) +
               ((c >> k) & 255u) * (unsigned)((16 - fu) * fv) + ((d >> k) & 255u) * (unsigned)(fu * fv)) >> 8) << k;
    return o;
}

static int clamp8(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

static void put_px(int x, int y, int cr, int cg, int cb, int ca) {
    unsigned fbp = F(r_frame, 0, 9) * 32u, fbw = F(r_frame, 16, 6), fpsm = F(r_frame, 24, 6);
    unsigned a = addr32(x, y, fbp, fbw);
    unsigned old = rd32(a), msk = F(r_frame, 32, 32), out;
    if (F(r_test, 0, 1)) {   /* тест альфи: ATST, AREF, AFAIL (альфа джерела після текстурної функції) */
        unsigned atst = F(r_test, 1, 3), aref = F(r_test, 4, 8), afail = F(r_test, 12, 2);
        int pass = atst == 0 ? 0 : atst == 1 ? 1 : atst == 2 ? (unsigned)ca < aref : atst == 3 ? (unsigned)ca <= aref :
                   atst == 4 ? (unsigned)ca == aref : atst == 5 ? (unsigned)ca >= aref : atst == 6 ? (unsigned)ca > aref : (unsigned)ca != aref;
        if (!pass) {
            if (afail == 0 || afail == 2) return;          /* KEEP / ZB_ONLY: кадр не змінюється */
            if (afail == 3) msk |= 0xFF000000u;            /* RGB_ONLY */
        }
    }
    int dr = (int)(old & 255u), dg = (int)((old >> 8) & 255u), db = (int)((old >> 16) & 255u);
    int da = fpsm == GS_PSM_CT24 ? 0x80 : (int)(old >> 24);
    if (F(r_prim, 6, 1)) {
        unsigned A = F(r_alpha, 0, 2), B = F(r_alpha, 2, 2), C = F(r_alpha, 4, 2), D = F(r_alpha, 6, 2);
        int fix = (int)F(r_alpha, 32, 8);
        int cc = C == 0 ? ca : C == 1 ? da : fix;
#define SEL(s, c, d) ((s) == 0 ? (c) : (s) == 1 ? (d) : 0)
        cr = clamp8(((SEL(A, cr, dr) - SEL(B, cr, dr)) * cc >> 7) + SEL(D, cr, dr));
        cg = clamp8(((SEL(A, cg, dg) - SEL(B, cg, dg)) * cc >> 7) + SEL(D, cg, dg));
        cb = clamp8(((SEL(A, cb, db) - SEL(B, cb, db)) * cc >> 7) + SEL(D, cb, db));
#undef SEL
    }
    out = (unsigned)cr | ((unsigned)cg << 8) | ((unsigned)cb << 16) | ((unsigned)clamp8(ca) << 24);
    wr32(a, (old & msk) | (out & ~msk), fpsm == GS_PSM_CT24);
}

static unsigned long s_px_tex, s_px_flat;   /* пікселі, що пройшли растеризацію й scissor (оцінка заповнення GS) */
static void shade_px(int x, int y, const SV *s) {
    int cr = (int)s->r, cg = (int)s->g, cb = (int)s->b, ca = (int)s->a;
    if (F(r_prim, 4, 1)) s_px_tex++; else s_px_flat++;
    if (F(r_prim, 4, 1)) {
        unsigned t;
        int u, v;
        u = (int)floorf(s->u);
        v = (int)floorf(s->v);
        t = s_bilinear && F(r_tex1, 5, 1) ? texel_linear(s->u, s->v) : texel(u, v);
        cr = clamp8(((int)(t & 255u) * cr) >> 7);
        cg = clamp8(((int)((t >> 8) & 255u) * cg) >> 7);
        cb = clamp8(((int)((t >> 16) & 255u) * cb) >> 7);
        if (F(r_tex0, 34, 1)) ca = clamp8(((int)(t >> 24) * ca) >> 7);
    }
    if (F(r_prim, 5, 1)) {
        int f = (int)s->f;
        cr = (cr * f + (int)F(r_fogcol, 0, 8) * (255 - f)) >> 8;
        cg = (cg * f + (int)F(r_fogcol, 8, 8) * (255 - f)) >> 8;
        cb = (cb * f + (int)F(r_fogcol, 16, 8) * (255 - f)) >> 8;
    }
    put_px(x, y, cr, cg, cb, ca);
}

static int sc_ok(int x, int y) {
    return x >= (int)F(r_scissor, 0, 11) && x <= (int)F(r_scissor, 16, 11) && y >= (int)F(r_scissor, 32, 11) && y <= (int)F(r_scissor, 48, 11);
}

static void tri(const SV *a, const SV *b, const SV *c) {
    if (s_noraster) return;
    float area = (b->x - a->x) * (c->y - a->y) - (b->y - a->y) * (c->x - a->x);
    int x0, x1, y0, y1, x, y, flat = !F(r_prim, 3, 1);
    const SV *last = c;   /* IIP = 0: колір останньої вершини примітива — до обміну b / c нижче */
    if (area == 0.0f) return;
    if (area < 0) { const SV *t = b; b = c; c = t; area = -area; }
    x0 = (int)floorf(fminf(a->x, fminf(b->x, c->x))); x1 = (int)ceilf(fmaxf(a->x, fmaxf(b->x, c->x)));
    y0 = (int)floorf(fminf(a->y, fminf(b->y, c->y))); y1 = (int)ceilf(fmaxf(a->y, fmaxf(b->y, c->y)));
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > 2047) x1 = 2047;
    if (y1 > 2047) y1 = 2047;
    for (y = y0; y <= y1; y++)
        for (x = x0; x <= x1; x++) {
            float px = (float)x, py = (float)y;
            float w0 = (c->x - b->x) * (py - b->y) - (c->y - b->y) * (px - b->x);
            float w1 = (a->x - c->x) * (py - c->y) - (a->y - c->y) * (px - c->x);
            float w2 = (b->x - a->x) * (py - a->y) - (b->y - a->y) * (px - a->x);
            /* правило «верх-ліво»: ліве ребро йде вгору (dy < 0), верхнє — горизонтальне вправо */
            int t0 = (c->y - b->y) < 0 || ((c->y - b->y) == 0 && (c->x - b->x) > 0);
            int t1 = (a->y - c->y) < 0 || ((a->y - c->y) == 0 && (a->x - c->x) > 0);
            int t2 = (b->y - a->y) < 0 || ((b->y - a->y) == 0 && (b->x - a->x) > 0);
            SV s;
            float l1, l2;
            if (!(w0 > 0 || (w0 == 0 && t0)) || !(w1 > 0 || (w1 == 0 && t1)) || !(w2 > 0 || (w2 == 0 && t2))) continue;
            if (!sc_ok(x, y)) continue;
            l1 = w1 / area; l2 = w2 / area;
#define L(f) (a->f + l1 * (b->f - a->f) + l2 * (c->f - a->f))
            s.u = L(u); s.v = L(v); s.f = L(f);
            if (flat) { s.r = last->r; s.g = last->g; s.b = last->b; s.a = last->a; }
            else { s.r = L(r) + 0.5f; s.g = L(g) + 0.5f; s.b = L(b) + 0.5f; s.a = L(a) + 0.5f; }
#undef L
            shade_px(x, y, &s);
        }
}

static void sprite(const SV *a, const SV *b) {
    if (s_noraster) return;
    int x0 = (int)ceilf(fminf(a->x, b->x)), x1 = (int)ceilf(fmaxf(a->x, b->x));
    int y0 = (int)ceilf(fminf(a->y, b->y)), y1 = (int)ceilf(fmaxf(a->y, b->y)), x, y;
    for (y = y0 < 0 ? 0 : y0; y < y1 && y < 2048; y++)
        for (x = x0 < 0 ? 0 : x0; x < x1 && x < 2048; x++) {
            SV s = *b;
            if (!sc_ok(x, y)) continue;
            s.u = a->u + (b->u - a->u) * ((float)x - a->x) / (b->x - a->x);
            s.v = a->v + (b->v - a->v) * ((float)y - a->y) / (b->y - a->y);
            shade_px(x, y, &s);
        }
}

static void line(const SV *a, const SV *b) {
    if (s_noraster) return;
    float dx = b->x - a->x, dy = b->y - a->y;
    int n = (int)ceilf(fmaxf(fabsf(dx), fabsf(dy))), k;
    if (n < 1) n = 1;
    for (k = 0; k < n; k++) {
        float t = (float)k / (float)n;
        int x = (int)floorf(a->x + dx * t + 0.5f), y = (int)floorf(a->y + dy * t + 0.5f);
        SV s = *b;
        if (x < 0 || y < 0 || !sc_ok(x, y)) continue;
        if (F(r_prim, 3, 1)) { s.r = a->r + (b->r - a->r) * t; s.g = a->g + (b->g - a->g) * t; s.b = a->b + (b->b - a->b) * t; s.a = a->a + (b->a - a->a) * t; }
        shade_px(x, y, &s);
    }
}

static void vertex(u64 xyz) {
    SV *v;
    unsigned prim = F(r_prim, 0, 3);
    if (s_nv == 3) s_nv = 0;
    v = &s_vq[s_nv++];
    v->x = ((float)F(xyz, 0, 16) - (float)s_gs->OffsetX) / 16.0f;
    v->y = ((float)F(xyz, 16, 16) - (float)s_gs->OffsetY) / 16.0f;
    v->r = (float)F(r_rgbaq, 0, 8); v->g = (float)F(r_rgbaq, 8, 8); v->b = (float)F(r_rgbaq, 16, 8); v->a = (float)F(r_rgbaq, 24, 8);
    v->u = (float)F(r_uv, 0, 14) / 16.0f; v->v = (float)F(r_uv, 16, 14) / 16.0f;
    v->f = (float)F(r_fog, 56, 8);
    if (prim == 3 && s_nv == 3) { tri(&s_vq[0], &s_vq[1], &s_vq[2]); s_nv = 0; }
    else if (prim == 6 && s_nv == 2) { sprite(&s_vq[0], &s_vq[1]); s_nv = 0; }
    else if (prim == 1 && s_nv == 2) { line(&s_vq[0], &s_vq[1]); s_nv = 0; }
}

/* Передача VRAM → VRAM (TRXDIR = 2; plat_gs.c: screen_keep). Лише CT32 / CT24 з однаковим форматом; CT24 не
 * пише старший байт. Напрямок обходу (TRXPOS DIR) не моделюється — у грі області не перекриваються. */
static u64 r_bitblt, r_trxpos, r_trxreg;
static void local_copy(void) {
    unsigned sbp = F(r_bitblt, 0, 14), sbw = F(r_bitblt, 16, 6), spsm = F(r_bitblt, 24, 6);
    unsigned dbp = F(r_bitblt, 32, 14), dbw = F(r_bitblt, 48, 6), dpsm = F(r_bitblt, 56, 6);
    int sx = (int)F(r_trxpos, 0, 11), sy = (int)F(r_trxpos, 16, 11), dx = (int)F(r_trxpos, 32, 11), dy = (int)F(r_trxpos, 48, 11);
    int w = (int)F(r_trxreg, 0, 12), h = (int)F(r_trxreg, 32, 12), x, y;
    if (spsm != dpsm || (spsm != GS_PSM_CT32 && spsm != GS_PSM_CT24)) { s_errors++; return; }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            wr32(addr32(dx + x, dy + y, dbp, dbw), rd32(addr32(sx + x, sy + y, sbp, sbw)), dpsm == GS_PSM_CT24);
}

static void ad(unsigned reg, u64 v) {
    switch (reg) {
    case GS_BITBLTBUF: r_bitblt = v; break;
    case GS_TRXPOS: r_trxpos = v; break;
    case GS_TRXREG: r_trxreg = v; break;
    case GS_TRXDIR: if ((v & 3u) == 2u) local_copy(); break;
    case GS_PRIM: r_prim = v; s_nv = 0; break;
    case GS_RGBAQ: r_rgbaq = v; break;
    case GS_UV: r_uv = v; break;
    case GS_FOG: r_fog = v; break;
    case GS_XYZ2: vertex(v); break;
    case GS_TEX0_1: r_tex0 = v; break;
    case GS_CLAMP_1: r_clamp = v; break;
    case GS_TEX1_1: r_tex1 = v; break;
    case GS_ALPHA_1: r_alpha = v; break;
    case GS_FRAME_1: r_frame = v; break;
    case GS_SCISSOR_1: r_scissor = v; break;
    case GS_FOGCOL: r_fogcol = v; break;
    case GS_TEST_1: r_test = v; break;
    default: break;   /* TEXFLUSH, COLCLAMP (насичення завжди), DTHE, PABE, FBA, TEST, ZBUF */
    }
}

/* Пакети GIF: PACKED (лише A+D) і REGLIST; PRE/PRIM у тегу. Дескриптори REGLIST 0x0–0xD збігаються
 * з адресами регістрів PRIM, RGBAQ, ST, UV, XYZF2, XYZ2, TEX0_1, …, FOG, XYZ3 (A+D — 0xE). */
static const u64 *run_gif(const u64 *p, const u64 *end) {
    while (p < end) {
        u64 tag = p[0], regs = p[1];
        unsigned nloop = (unsigned)(tag & 0x7FFF), pre = (unsigned)((tag >> 46) & 1), flg = (unsigned)((tag >> 58) & 3);
        unsigned nreg = (unsigned)((tag >> 60) & 15), j, r;
        if (!nreg) nreg = 16;
        /* PRE діє лише в режимі PACKED; у REGLIST / IMAGE поле PRIM тегу GS ігнорує (так і PCSX2:
         * GIFPath — PRE && FLG == PACKED). Раніше симулятор застосовував PRE і в REGLIST — консольні артефакти
         * Batch 3B (PRIM лишався від попереднього примітива) у hm_gssim не відтворювались. */
        if (pre && flg == 0) ad(GS_PRIM, (tag >> 47) & 0x7FF);
        p += 2;
        if (flg == 0) {   /* PACKED: кожен регістр — 1 qword; A+D: (дані, адреса) */
            if (p + 2 * (size_t)nloop * nreg > end) { s_errors++; return end; }   /* тег обіцяє більше, ніж є в пакеті */
            for (j = 0; j < nloop; j++)
                for (r = 0; r < nreg; r++, p += 2) {
                    unsigned desc = (unsigned)((regs >> (4 * r)) & 15);
                    if (desc == 0xE) ad((unsigned)p[1], p[0]);
                    else s_errors++;
                }
        } else if (flg == 1) {   /* REGLIST: по 64 біти на регістр, вирівнювання до qword */
            unsigned n = nloop * nreg;
            const u64 *d = p;
            if (p + (n + 1) / 2 * 2 > end) { s_errors++; return end; }
            for (j = 0; j < nloop; j++)
                for (r = 0; r < nreg; r++) {
                    unsigned desc = (unsigned)((regs >> (4 * r)) & 15);
                    u64 v = *d++;
                    if (desc <= 0xD) ad(desc, v);
                }
            p += (n + 1) / 2 * 2;
        } else {
            s_errors++;
            return end;
        }
        if (tag & 0x8000) break;   /* EOP */
    }
    return p;
}

static const u64 *run_one_gif(const u64 *p) {
    const u64 *q = p;
    u64 tag = p[0];
    unsigned nloop = (unsigned)(tag & 0x7FFF), flg = (unsigned)((tag >> 58) & 3), nreg = (unsigned)((tag >> 60) & 15);
    if (!nreg) nreg = 16;
    q = p + 2 + (flg == 0 ? 2u * nloop * nreg : flg == 1 ? (nloop * nreg + 1) / 2 * 2 : 0);
    run_gif(p, q);
    return q;
}

static void run_pool(int k, unsigned char *end) {
    u64 *p = (u64 *)s_pool[k];
    while ((unsigned char *)p < end) {
        if (p[0] == GSSIM_UPLOAD_TAG) {
            const void *mem = (const void *)(uintptr_t)p[1];
            int w = (int)(p[2] & 0xFFFF), h = (int)((p[2] >> 16) & 0xFFFF);
            do_upload(mem, w, h, (unsigned)(p[3] & 0xFFFFFFFFu), (int)(p[3] >> 32), (unsigned)((p[2] >> 32) & 0xFF),
                      (unsigned)(p[2] >> 48));
            p += 4;
        } else if (p[0] == GSSIM_REF_TAG) {   /* DMA REF на готовий пакет GIF у пам'яті EE */
            const u64 *pkt = (const u64 *)(uintptr_t)p[1];
            run_gif(pkt, pkt + 2 * p[2]);
            p += 4;
        } else {
            p = (u64 *)run_one_gif(p);
        }
    }
}

static unsigned char *s_pending_end;
void gssim_wait(void) {
    if (s_pending >= 0) { run_pool(s_pending, s_pending_end); s_pending = -1; }
}
void gsKit_queue_exec(GSGLOBAL *gs) {
    (void)gs;
    gssim_wait();
    s_pending = s_q.dbuf;
    s_pending_end = (unsigned char *)s_q.pool_cur;
    s_q.dbuf ^= 1;
    s_q.pool_cur = s_pool[s_q.dbuf];
    if (!s_late) gssim_wait();
}

void gssim_init(GSGLOBAL *gs) {
    s_gs = gs;
    s_pool[0] = (unsigned char *)malloc(POOL_BYTES);
    s_pool[1] = (unsigned char *)malloc(POOL_BYTES);
    s_q.pool[0] = s_pool[0]; s_q.pool[1] = s_pool[1];
    s_q.pool_max[0] = s_pool[0] + POOL_BYTES - 4096; s_q.pool_max[1] = s_pool[1] + POOL_BYTES - 4096;
    s_q.pool_cur = s_pool[0];
    s_q.dbuf = 0;
    gs->CurQueue = &s_q;
}
/* Буфери кадру — як у gsKit: цілі сторінки (240 рядків → 256, журнал консолі: fb1=0x0a0000, зайнято 0x140000). Повторний виклик
 * (D-90: інший режим під час гри) — як скидання GS: регістри — нулі, а пам'ять за буферами навмисне зіпсовано: що не передано й не
 * намальовано заново, видно на знімку. */
void gsKit_init_screen(GSGLOBAL *gs) {
    static int again;
    unsigned fb = gsKit_texture_size(gs->Width, gs->Height, gs->PSM), a;
    gssim_wait();
    if ((unsigned char *)s_q.pool_cur != s_pool[s_q.dbuf]) { s_errors++; fprintf(stderr, "[gssim] gsKit_init_screen: черга не порожня\n"); }
    gs->ScreenBuffer[0] = 0; gs->ScreenBuffer[1] = fb;
    gs->CurrentPointer = 2u * fb;
    r_prim = r_rgbaq = r_uv = r_fog = r_tex0 = r_clamp = r_tex1 = r_alpha = r_frame = r_scissor = r_fogcol = r_test = 0;
    s_nv = 0;
    for (a = gs->CurrentPointer; again && a < VRAM_BYTES; a++) s_vram[a] = (unsigned char)(0xA5u ^ (a >> 3));
    again = 1;
}
/* без gssim_wait: показаний кадр уже домальовано (plat_gs_wait_finish), а в черзі з --late може бути робота рендер-цілей
 * наступного кадру (plat_gs.c: early_kick_flip) — вона має читати пам'ять якнайпізніше, як на консолі */
void gsKit_sync_flip(GSGLOBAL *gs) { gs->ActiveBuffer ^= 1; }
void gsKit_vsync_wait(void) { }
void gssim_set_late(int on) { s_late = on; }
void gssim_set_noraster(int on) { s_noraster = on; }
unsigned long gssim_errors(void) { return s_errors; }
void gssim_px_counts(unsigned long *tex, unsigned long *flat) { *tex = s_px_tex; *flat = s_px_flat; }

unsigned gssim_hash_fb(unsigned fb_addr, int w, int h) {
    unsigned hsh = 2166136261u;
    int x, y;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            unsigned c = rd32(addr32(x, y, fb_addr / 256u, (unsigned)(w + 63) / 64u)) & 0xFFFFFFu;
            hsh = (hsh ^ c) * 16777619u;
        }
    return hsh;
}
/* Передача Local → Host (CT32): прямокутник w×h від (0, 0) буфера addr (байти) / fbw — пікселі 0xAABBGGRR рядками,
 * після виконання всієї відправленої черги (як на консолі після FINISH) */
void gssim_download32(unsigned addr, int fbw, int w, int h, unsigned *out) {
    int x, y;
    gssim_wait();
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) out[(size_t)y * (size_t)w + (size_t)x] = rd32(addr32(x, y, addr / 256u, (unsigned)fbw));
}

int gssim_save_ppm(const char *path, unsigned fb_addr, int w, int h) {
    FILE *f = fopen(path, "wb");
    int x, y;
    if (!f) return 0;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            unsigned c = rd32(addr32(x, y, fb_addr / 256u, (unsigned)(w + 63) / 64u));
            fputc((int)(c & 255u), f); fputc((int)((c >> 8) & 255u), f); fputc((int)((c >> 16) & 255u), f);
        }
    fclose(f);
    return 1;
}
