/*
 * padmap_core.c — розкладка геймпада: фізичний стан (gm_pad, кнопки за положенням) → стан,
 * який бачить код гри через емуляцію GMXInput. Чиста функція без стану (тест: test_padmap.py).
 *
 * GM_LAYOUT_EXE — 1:1 з GM-exe: кнопки DualShock 2 = кнопки Xbox за положенням.
 *
 * GM_LAYOUT_PS — DEVIATION(D-71): розкладка версій PlayStation (екран керування PS Vita і перевірка
 * автором Steam «Updated» з геймпадом, 2026-11-08; таблиця — docs/UPDATED_PORT.md). Логіка GML
 * не змінюється: змінюється лише те, які фізичні кнопки відповідають кнопкам Xbox, яких чекає код гри.
 *   L1 → LT exe (підняти / кинути зброю; scrXboxPlayerMouse: gettrigger_l()>50)
 *   R1 → RT exe (атака / постріл / замах; gettrigger_r()>20)
 *   L2 → LB exe (огляд; getid(9))
 *   R2, R3 → R3 exe (захоплення цілі; getid(8) → scrXboxPlayerLockOn)
 *   ×  → A exe (добити, живий щит, діалоги; у exe checkbutton(getid(5)) = Start АБО A — тож × уже
 *        вибирає в меню й перезапускає після смерті) і, ПОЗА бойовими скриптами, — ще й обидва тригери:
 *        взаємодія (телефон, розмови, предмети, добивання об підлогу), за відповідями автора
 *   хрестовина → лівий стік (ходьба й навігація меню; у exe хрестовина не читається ніде)
 *   START: у грі й на паузі → Back exe (пауза / вихід з паузи); у меню — Start exe
 *   ○: у меню й на паузі → Back exe («назад»); у бойовому скрипті — B (getid(12)): «покласти зброю»,
 *      накладка Updated (tools/gmlc/updated.py, D-73); поза боєм у грі — нічого
 *   SELECT → Back exe (як за положенням), але не в грі: там паузу ставить лише START (автор, 2026-12-19)
 *   RB exe (у scrXboxPlayerMouse — теж підняти) — не призначено: R1 зайнятий атакою
 */
#include "gmpad.h"

#define AXIS_MAX 32767

static void dpad_to_stick(const GMPad *p, int *lx, int *ly) {
    if (p->buttons & GM_PAD_LEFT) *lx = -AXIS_MAX;
    if (p->buttons & GM_PAD_RIGHT) *lx = AXIS_MAX;
    if (p->buttons & GM_PAD_UP) *ly = AXIS_MAX;     /* XInput: Y догори додатна */
    if (p->buttons & GM_PAD_DOWN) *ly = -AXIS_MAX;
}

int gm_select_pauses = 0;   /* 1 — відтворення запису вводу до версії 5: SELECT у грі ще ставив на паузу */
void gm_padmap_compute(const GMPad *phys, int layout, int ctx, int combat, GMPad *out) {
    unsigned b = phys->buttons, v = 0;
    *out = *phys;
    if (layout != GM_LAYOUT_PS) {
        /* B у бою exe не читає (getid(12) у коді гри немає) — її читає лише накладка Updated (D-73) */
        out->buttons = b & ~(GM_PAD_L2 | GM_PAD_R2 | (combat ? GM_PAD_B : 0u));
        return;
    }
    dpad_to_stick(phys, &out->lx, &out->ly);
    out->lt = (b & GM_PAD_LB) ? 255 : 0;
    out->rt = (b & GM_PAD_RB) ? 255 : 0;
    if (!combat && (b & GM_PAD_A)) out->lt = out->rt = 255;
    v |= b & (GM_PAD_UP | GM_PAD_DOWN | GM_PAD_LEFT | GM_PAD_RIGHT | GM_PAD_LTHUMB | GM_PAD_A);
    if (b & GM_PAD_L2) v |= GM_PAD_LB;
    if (b & (GM_PAD_R2 | GM_PAD_RTHUMB)) v |= GM_PAD_RTHUMB;
    if ((b & GM_PAD_BACK) && (ctx != GM_PADCTX_GAME || gm_select_pauses)) v |= GM_PAD_BACK;
    if (combat && (b & GM_PAD_B)) v |= GM_PAD_B;   /* ○ — покласти зброю (накладка Updated) */
    if (ctx == GM_PADCTX_MENU) {
        if (b & GM_PAD_START) v |= GM_PAD_START;
        if ((b & GM_PAD_B) && !combat) v |= GM_PAD_BACK;
    } else {
        if (b & GM_PAD_START) v |= GM_PAD_BACK;
        if (ctx == GM_PADCTX_PAUSE && (b & GM_PAD_B)) v |= GM_PAD_BACK;
    }
    out->buttons = v;
}
