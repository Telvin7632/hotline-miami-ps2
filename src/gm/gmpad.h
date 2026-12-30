/* gmpad.h — стан геймпада для емуляції GMXInput (external.c) і розкладки (padmap*.c).
 * Платформа щокадру заповнює gm_pad ФІЗИЧНИМ станом у форматі XInput за положенням кнопок:
 * осі -32768..32767 (Y догори додатна), тригери 0..255, кнопки — маски XINPUT_GAMEPAD_*
 * (DualShock 2: × = A, ○ = B, □ = X, △ = Y, L1/R1 = LB/RB, L2/R2 = LT/RT). */
#ifndef GM_GMPAD_H
#define GM_GMPAD_H

typedef struct {
    int connected;
    int lx, ly, rx, ry;
    int lt, rt;
    unsigned buttons;
} GMPad;

/* Маски XINPUT_GAMEPAD_* (getid.gml гри) */
#define GM_PAD_UP     0x0001u
#define GM_PAD_DOWN   0x0002u
#define GM_PAD_LEFT   0x0004u
#define GM_PAD_RIGHT  0x0008u
#define GM_PAD_START  0x0010u
#define GM_PAD_BACK   0x0020u
#define GM_PAD_LTHUMB 0x0040u
#define GM_PAD_RTHUMB 0x0080u
#define GM_PAD_LB     0x0100u
#define GM_PAD_RB     0x0200u
#define GM_PAD_A      0x1000u
#define GM_PAD_B      0x2000u
#define GM_PAD_X      0x4000u
#define GM_PAD_Y      0x8000u
/* Фізичні L2/R2 як кнопки (у XInput цих бітів немає; гра їх не запитує): потрібні розкладці PS,
 * де L2/R2 — не тригери exe. Платформа ставить їх за цифровим станом кнопки. */
#define GM_PAD_L2     0x0400u
#define GM_PAD_R2     0x0800u

/* Розкладка: EXE — фізичні кнопки = кнопки Xbox exe за положенням (1:1 з GM-exe);
 * PS — як у версіях PlayStation (Vita / Steam «Updated»), DEVIATION(D-71). */
enum { GM_LAYOUT_EXE = 0, GM_LAYOUT_PS = 1 };
/* Контекст об'єкта, що читає геймпад (лише для кнопок Start/Back exe): */
enum { GM_PADCTX_MENU = 0, GM_PADCTX_GAME = 1, GM_PADCTX_PAUSE = 2 };

/* Чиста функція: фізичний стан → стан, який бачить код гри. combat — виклик зсередини бойового скрипта. */
extern int gm_select_pauses;
void gm_padmap_compute(const GMPad *phys, int layout, int ctx, int combat, GMPad *out);

#endif
