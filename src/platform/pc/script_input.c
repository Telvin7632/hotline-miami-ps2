/* script_input.c — див. script_input.h (перенесено з main_headless.c, щоб усі PC-збірки розбирали однаково). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "script_input.h"
#include "lang.h"

typedef struct { long f0, f1; unsigned mask; int axis; int value; } Press;
/* «MR» — права кнопка миші (mb_right = 2) у gm_mouse_*: власний пропуск сцен гри
 * (objTutorialLight / objLightingEngine, подія GlobalRightButton). Лише налагоджувальний ввід. */
#define MR_MASK 0x80000000u
extern unsigned char gm_mouse_held[4], gm_mouse_pressed[4], gm_mouse_released[4];
static int s_mr_prev;
static Press s_press[256];
static int s_npress;

static unsigned btn_mask(const char *n) {
    static const struct { const char *n; unsigned m; } t[] = {
        {"A", 0x1000}, {"B", 0x2000}, {"X", 0x4000}, {"Y", 0x8000}, {"START", 0x10}, {"BACK", 0x20},
        {"UP", 1}, {"DOWN", 2}, {"LEFT", 4}, {"RIGHT", 8}, {"LB", 0x100}, {"RB", 0x200},
        {"LSTICK", 0x40}, {"RSTICK", 0x80}, {"L2", 0x0400}, {"R2", 0x0800}, {"MR", MR_MASK}};
    size_t k;
    for (k = 0; k < sizeof t / sizeof t[0]; k++) if (strcmp(t[k].n, n) == 0) return t[k].m;
    return 0;
}

static int s_has_mr;   /* у сценарії є MR */

void si_parse(char *spec) {
    char *tok = strtok(spec, ",");
    for (; tok && s_npress < 256; tok = strtok(0, ",")) {
        Press *p = &s_press[s_npress];
        char name[16] = {0}, *at = strchr(tok, '@'), *eq;
        int nf;
        memset(p, 0, sizeof *p);
        if (!at) continue;
        *at = 0;
        eq = strchr(tok, '=');   /* лише до @: «A@10=20» — не вісь */
        nf = sscanf(at + 1, "%ld-%ld", &p->f0, &p->f1);
        if (nf < 1) { fprintf(stderr, "--press %s@%s: frame expected\n", tok, at + 1); continue; }   /* не кадр 0 */
        if (nf < 2) p->f1 = p->f0 + 1;
        if (eq) {   /* вісь: LX/LY/RX/RY/LT/RT=значення */
            *eq = 0;
            p->value = atoi(eq + 1);
            p->axis = !strcmp(tok, "LX") ? 1 : !strcmp(tok, "LY") ? 2 : !strcmp(tok, "RX") ? 3 :
                      !strcmp(tok, "RY") ? 4 : !strcmp(tok, "LT") ? 5 : !strcmp(tok, "RT") ? 6 : 0;
        } else {
            strncpy(name, tok, 15);
            p->mask = btn_mask(name);
            if (p->mask & MR_MASK) s_has_mr = 1;
        }
        s_npress++;
    }
}

int si_active(void) { return s_npress > 0; }

void si_apply(long f, GMPad *pad) {
    int k, mr = 0;
    for (k = 0; k < s_npress; k++) {
        Press *p = &s_press[k];
        if (f < p->f0 || f >= p->f1) continue;
        if (p->mask & MR_MASK) mr = 1;
        pad->buttons |= p->mask & ~MR_MASK;
        if (p->mask & 0x0400) pad->lt = 255;   /* L2 / R2: цифрова кнопка й тригер разом, як на DualShock 2 */
        if (p->mask & 0x0800) pad->rt = 255;
        if (p->axis == 1) pad->lx = p->value;
        if (p->axis == 2) pad->ly = p->value;
        if (p->axis == 3) pad->rx = p->value;
        if (p->axis == 4) pad->ry = p->value;
        if (p->axis == 5) pad->lt = p->value;
        if (p->axis == 6) pad->rt = p->value;
    }
    /* Мишу чіпаємо, лише якщо сценарій має MR: інакше --replay запису з утримуваною MR щокадру бачив би «натиснуто»
     * (тут held = 0, далі ir_frame відновлює 1 — фронт), аудит 2026-12-16 P1.7.3 */
    if (!s_has_mr) return;
    gm_mouse_held[2] = (unsigned char)mr;      /* фронти — як у циклі GM: скидаються в кінці кадру */
    if (mr && !s_mr_prev) gm_mouse_pressed[2] = 1;
    if (!mr && s_mr_prev) gm_mouse_released[2] = 1;
    s_mr_prev = mr;
}

/* Заставка Abstraction Games (gm_upd_logo, D-94) — у звичайному запуску. Номери кадрів у сценаріях рахуються від старту гри без неї, тож
 * із --goto, --press тощо її немає (--logo — увімкнути явно); --replay вирішує сам за рядком L запису. */
void si_lang(int argc, char **argv) {
    int a;
    for (a = 1; a + 1 < argc; a++) if (!strcmp(argv[a], "--lang")) gm_lang_set(gm_lang_by_code(argv[a + 1]));
}

void si_logo(int argc, char **argv) {
    static const char *const off[] = { "--goto", "--press", "--scenario", "--autoA", "--carry", "--restart-at", "--room", "--shot", "--no-logo" };
    unsigned k;
    int a, on = 1;
    for (a = 1; a < argc; a++) {
        if (!strcmp(argv[a], "--replay")) return;
        if (!strcmp(argv[a], "--logo")) { gm_upd_logo = 1; return; }
        for (k = 0; k < sizeof off / sizeof off[0]; k++) if (!strcmp(argv[a], off[k])) on = 0;
    }
    gm_upd_logo = on;
}
