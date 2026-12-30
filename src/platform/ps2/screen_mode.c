/*
 * screen_mode.c — увімкнення відеорежиму GS: 640×448 черезрядковий (480i) або 640×240 (240p). D-78, D-80, D-90.
 * Решта зміни роздільності в меню (розклад VRAM, текстури, поверхні) — plat_gs.c: plat_gs_screen_sync. Окремий файл, бо ще один
 * виклик gsKit_heap_alloc (вбудована функція gsKit) у plat_gs.c змінює рішення GCC про ad_begin і зсуває гарячий код.
 */
#include "plat_ps2.h"
#include "rt.h"
#include <gsInline.h>

/* Вибір гравця, збережений скриптом scrSaveVol (накладка updated_menu.py) */
int plat_gs_saved_240p(void) {
    unsigned long n = 0, k;
    const char *p = gm_vfs_get("volume.dat", &n);
    int ln = 0;
    for (k = 0; p && k < n; k++) {
        if (ln == 3) return p[k] == '1' ? 1 : p[k] == '0' ? 0 : -1;
        if (p[k] == '\n') ln++;
    }
    return -1;
}

/* Буфери кадру й відеорежим за вибраним режимом. gsKit_init_screen скидає GS: викликати, лише коли GS вільний, а черга порожня. */
void plat_gs_video(GSGLOBAL *gs) {
    int p240 = plat_gs_screen_mode() == PS2_SCREEN_CRT;   /* D-78: 240p — gsKit: MagH 3, MagV 0, DW 2560, DH 240 */
    gs->Interlace = p240 ? GS_NONINTERLACED : GS_INTERLACED;
    gs->Field = p240 ? GS_FRAME : GS_FIELD;
    gs->Width = 640;
    gs->Height = p240 ? 240 : 448;
    gs->CurrentPointer = 0;
    gs->ActiveBuffer = 1;   /* як після gsKit_init_global */
    gsKit_init_screen(gs);
    gsKit_mode_switch(gs, GS_ONESHOT);
}

/* У чергу: чорне на всю пам'ять, яку займають буфери кадру обох режимів (0…0x230000, 640×896): перед зміною режиму, інакше перші
 * поля показали б залишки текстур. Текстури в цій пам'яті мають бути вже забуті. */
void plat_gs_black(GSGLOBAL *gs) {
    u64 *p = (u64 *)gsKit_heap_alloc(gs, 8, 8 * 16, GIF_AD);
    const u64 ad[8][2] = {
        { GS_SETREG_FRAME(0, 640 / 64, GS_PSM_CT24, 0), GS_FRAME_1 },
        { GS_SETREG_SCISSOR(0, 639, 0, 895), GS_SCISSOR_1 },
        { GS_SETREG_TEST(0, 0, 0, 0, 0, 0, 1, 1), GS_TEST_1 },
        { GS_SETREG_PRIM(6, 0, 0, 0, 0, 0, 0, 0, 0), GS_PRIM },
        { GS_SETREG_RGBAQ(0, 0, 0, 0x80, 0), GS_RGBAQ },
        { GS_SETREG_XYZ2((unsigned)gs->OffsetX, (unsigned)gs->OffsetY, 0), GS_XYZ2 },
        { GS_SETREG_XYZ2((unsigned)(gs->OffsetX + 640 * 16), (unsigned)(gs->OffsetY + 896 * 16), 0), GS_XYZ2 },
        { 0, GS_TEXFLUSH } };
    int k;
    *p++ = GIF_TAG_AD(8);
    *p++ = GIF_AD;
    for (k = 0; k < 8; k++) { *p++ = ad[k][0]; *p++ = ad[k][1]; }
}
