/*
 * gssim: мінімальна заміна gsKit для хостової збірки src/platform/ps2/plat_gs.c.
 * Розкладки регістрів GS — ті самі, що в заголовках gsKit (/usr/local/ps2dev/gsKit/include), звірено 2026-11-08.
 * Черга — потік GIF A+D, який виконує симулятор GS (gssim.c) у gsKit_queue_exec.
 */
#ifndef GSSIM_GSKIT_H
#define GSSIM_GSKIT_H
#include "tamtypes.h"

typedef struct {
    void *pool[2];
    void *pool_cur;
    void *pool_max[2];
    int dbuf;
} GSQUEUE;

typedef struct {
    GSQUEUE *CurQueue;
    int OffsetX, OffsetY;
    int Width, Height;
    int PSM, PSMZ;
    int Interlace, Field;
    u32 ScreenBuffer[2];
    int ActiveBuffer;
    u32 CurrentPointer;
} GSGLOBAL;

typedef struct {
    u32 Width, Height;
    u8 PSM, ClutPSM;
    u32 TBW;
} GSTEXTURE;

#define GS_PSM_CT32 0x00
#define GS_PSM_CT24 0x01
#define GS_PSM_CT16 0x02
#define GS_PSM_T8 0x13
#define GS_PSM_T4 0x14
#define GS_PSMZ_16S 0x0A
#define GS_CLUT_NONE 0x00
#define GS_CLUT_PALLETE 0x01
#define GS_CLUT_TEXTURE 0x02

#define GIF_AD 0x0E
#define GIF_TAG_AD(n) ((u64)(n) | ((u64)1 << 60))
/* маркер симулятора: передача текстури (не частина формату GIF) */
#define GSSIM_UPLOAD_TAG 0x5353494D55504C44ull
#define GSSIM_REF_TAG 0x5353494D52454621ull
/* DMA REF на готовий пакет GIF (qwc квадрослів) — на EE це DMA_TAG(..., DMA_REF, ...) у ланцюжку черги */
void gssim_queue_ref(GSGLOBAL *gs, const void *pkt, unsigned qwc);
/* передача прямокутника w×h з рядками через stride байт (на EE — ланцюжок DMA REF по рядку, plat_gs.c upload_rows) */
void gssim_upload_rows(GSGLOBAL *gs, const void *base, unsigned stride, int w, int h, unsigned tbp, int psm, int tbw);
void gssim_download32(unsigned addr, int fbw, int w, int h, unsigned *out);   /* Local → Host, CT32 */

#define GS_PRIM 0x00
#define GS_RGBAQ 0x01
#define GS_UV 0x03
#define GS_XYZ2 0x05
#define GS_TEX0_1 0x06
#define GS_CLAMP_1 0x08
#define GS_FOG 0x0a
#define GS_TEX1_1 0x14
#define GS_XYOFFSET_1 0x18
#define GS_TEXA 0x3b
#define GS_FOGCOL 0x3d
#define GS_TEXFLUSH 0x3f
/* передача VRAM → VRAM і FINISH (значення — як у gsKit/include/gsInit.h, gsTexture.h) */
#define GS_BITBLTBUF 0x50
#define GS_TRXPOS 0x51
#define GS_TRXREG 0x52
#define GS_TRXDIR 0x53
#define GS_FINISH 0x61
#define GS_SETREG_TRXDIR(xdr) ((u64)(xdr))
#define GS_SETREG_TRXPOS(ssax, ssay, dsax, dsay, dir) \
    ((u64)(ssax) | ((u64)(ssay) << 16) | ((u64)(dsax) << 32) | ((u64)(dsay) << 48) | ((u64)(dir) << 59))
#define GS_SETREG_TRXREG(rrw, rrh) ((u64)(rrw) | ((u64)(rrh) << 32))
#define GS_SETREG_BITBLTBUF(sbp, sbw, spsm, dbp, dbw, dpsm) \
    ((u64)(sbp) | ((u64)(sbw) << 16) | ((u64)(spsm) << 24) | ((u64)(dbp) << 32) | ((u64)(dbw) << 48) | ((u64)(dpsm) << 56))
#define GS_SCISSOR_1 0x40
#define GS_ALPHA_1 0x42
#define GS_DTHE 0x45
#define GS_COLCLAMP 0x46
#define GS_TEST_1 0x47
#define GS_PABE 0x49
#define GS_FBA_1 0x4a
#define GS_FRAME_1 0x4c
#define GS_ZBUF_1 0x4e

#define GS_SETREG_PRIM(prim, iip, tme, fge, abe, aa1, fst, ctxt, fix) \
  ((u64)(prim) | ((u64)(iip) << 3) | ((u64)(tme) << 4) | ((u64)(fge) << 5) | ((u64)(abe) << 6) | \
   ((u64)(aa1) << 7) | ((u64)(fst) << 8) | ((u64)(ctxt) << 9) | ((u64)(fix) << 10))
#define GS_SETREG_RGBAQ(r, g, b, a, q) ((u64)(r) | ((u64)(g) << 8) | ((u64)(b) << 16) | ((u64)(a) << 24) | ((u64)(q) << 32))
#define GS_SETREG_UV(u, v) ((u64)(u) | ((u64)(v) << 16))
#define GS_SETREG_XYZ2(x, y, z) ((u64)(x) | ((u64)(y) << 16) | ((u64)(z) << 32))
#define GS_SETREG_TEX0(tbp, tbw, psm, tw, th, tcc, tfx, cbp, cpsm, csm, csa, cld) \
  ((u64)(tbp) | ((u64)(tbw) << 14) | ((u64)(psm) << 20) | ((u64)(tw) << 26) | ((u64)(th) << 30) | \
   ((u64)(tcc) << 34) | ((u64)(tfx) << 35) | ((u64)(cbp) << 37) | ((u64)(cpsm) << 51) | ((u64)(csm) << 55) | \
   ((u64)(csa) << 56) | ((u64)(cld) << 61))
#define GS_SETREG_TEX1(lcm, mxl, mmag, mmin, mtba, l, k) \
  ((u64)(lcm) | ((u64)(mxl) << 2) | ((u64)(mmag) << 5) | ((u64)(mmin) << 6) | ((u64)(mtba) << 9) | \
   ((u64)(l) << 19) | ((u64)(k) << 32))
#define GS_SETREG_CLAMP(wms, wmt, minu, maxu, minv, maxv) \
  ((u64)(wms) | ((u64)(wmt) << 2) | ((u64)(minu) << 4) | ((u64)(maxu) << 14) | ((u64)(minv) << 24) | ((u64)(maxv) << 34))
#define GS_SETREG_FRAME(fbp, fbw, psm, fbmask) ((u64)(fbp) | ((u64)(fbw) << 16) | ((u64)(psm) << 24) | ((u64)(fbmask) << 32))
#define GS_SETREG_SCISSOR(x0, x1, y0, y1) ((u64)(x0) | ((u64)(x1) << 16) | ((u64)(y0) << 32) | ((u64)(y1) << 48))
#define GS_SETREG_COLCLAMP(c) ((u64)(c))
#define GS_SETREG_TEST(ate, atst, aref, afail, date, datm, zte, ztst) \
  ((u64)(ate) | ((u64)(atst) << 1) | ((u64)(aref) << 4) | ((u64)(afail) << 12) | ((u64)(date) << 14) | \
   ((u64)(datm) << 15) | ((u64)(zte) << 16) | ((u64)(ztst) << 17))
#define GS_SETREG_ZBUF(zbp, psm, zmsk) ((u64)(zbp) | ((u64)(psm) << 24) | ((u64)(zmsk) << 32))

void *gsKit_heap_alloc(GSGLOBAL *gs, int qsize, int bsize, int type);
void gsKit_texture_send_inline(GSGLOBAL *gs, u32 *mem, int width, int height, u32 tbp, u32 psm, u32 tbw, u8 clut);
u32 gsKit_texture_size(int width, int height, int psm);
u32 gsKit_texture_size_ee(int width, int height, int psm);
void gsKit_setup_tbw(GSTEXTURE *t);
void gsKit_queue_exec(GSGLOBAL *gs);
void gsKit_sync_flip(GSGLOBAL *gs);   /* симулятор: виконати чергу, ActiveBuffer ^= 1 */
void gsKit_vsync_wait(void);          /* симулятор: нічого */
#define GS_NONINTERLACED 0x00
#define GS_INTERLACED 0x01
#define GS_FIELD 0x00
#define GS_FRAME 0x01
#define GS_ONESHOT 0x01
void gsKit_init_screen(GSGLOBAL *gs);   /* симулятор: адреси буферів кадру; решта VRAM — сміття, регістри — нулі (скидання GS) */
#define gsKit_mode_switch(gs, q) ((void)(gs), (void)(q))
#endif
