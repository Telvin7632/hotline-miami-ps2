/*
 * card.c — Memory Card на екрані (D-96): значок збереження, повідомлення про невдачу й вибір карти. Стан карт дає платформа (gm_card,
 * card.h); на ПК, у відтворенні записів і без карти gm_card = 0 — нічого не малюється й не питається.
 *
 * Значок — анімація порту savingAnimation: 11 кадрів, 1/6 кадру за кадр гри, правий нижній кут — на 0.925 ширини й висоти екрана,
 * видно, поки запис чекає або йде (реверс — docs/UPDATED_PORT.md, «Значок збереження»).
 *
 * DEVIATION(D-96): вибору карти немає ні в exe, ні в порту (на ПК файли, на PS3 / Vita — системні діалоги); перший рядок невдачі — текст
 * консольного порту. Вибір — на тлі головного меню, як OPTIONS (автор, 2026-12-22).
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "rt.h"
#include "hm_tail.h"
#include "card.h"
#include "lang.h"

const GMCardOps *gm_card HM_BSS_TAIL = 0;
int gm_card_item HM_BSS_TAIL = -1;

GMValue gmt_draw_set_font(GMCtx *, int, const GMValue *);
GMValue gmb_draw_set_color(GMCtx *, int, const GMValue *);
GMValue gmb_draw_set_halign(GMCtx *, int, const GMValue *);
GMValue gmb_draw_set_valign(GMCtx *, int, const GMValue *);
GMValue gmt_draw_text(GMCtx *, int, const GMValue *);
GMValue gmt_draw_text_color(GMCtx *, int, const GMValue *);

#define W 399   /* view гри */
#define H 255
#define C_WHITE 0xFFFFFFu
#define C_AQUA 0xFFFF00u      /* BGR, як у GM */
#define C_FUCHSIA 0xFF00FFu
#define C_YELLOW 0x00FFFFu
#define C_GRAY 0xA0A0A0u

static HM_TAIL void set1(GMValue (*f)(GMCtx *, int, const GMValue *), int v) { GMValue a = gm_num((gm_real)v); f(0, 1, &a); }
static HM_TAIL int font_by_name(const char *name) {
    int k;
    for (k = 0; k < gm_font_count; k++) if (gm_font_names[k] && !strcmp(gm_font_names[k], name)) return k;
    return -1;
}
static HM_TAIL void text(gm_real x, gm_real y, unsigned col, const char *s) {
    GMValue a[3];
    a[0] = gm_num(x); a[1] = gm_num(y);
    a[2].r = 0; a[2].s = s;
    set1(gmb_draw_set_color, (int)col);
    gmt_draw_text(0, 3, a);
}
/* видима частина view: ліво, верх, право, низ */
static HM_TAIL void visible(int v[4]) {
    int m[4];
    v[0] = v[1] = 0; v[2] = W; v[3] = H;
    if (gm_hud_crop && gm_hud_crop(m)) { v[0] = m[0]; v[1] = m[1]; v[2] = W - m[2]; v[3] = H - m[3]; }
}
static HM_TAIL void center_small(void) {
    set1(gmt_draw_set_font, font_by_name("fntWarning"));
    set1(gmb_draw_set_halign, 1);
    set1(gmb_draw_set_valign, 1);
}

/* ---- поверх гри ---- */
static const char *const s_fail1 = "FAILED TO SAVE YOUR PROGRESS";
HM_TAIL void gm_card_overlay(void) {
    static int icon HM_BSS_TAIL = -1, t HM_BSS_TAIL = 0;
    int slot = -1, why = gm_card->failed(&slot), busy = gm_card->busy(), v[4], x, y, k;
    if (!busy) t = 0;
    if (!busy && !why) return;
    gm_draw_over(1);
    visible(v);
    x = v[0] + (int)((float)(v[2] - v[0]) * 0.925f);
    y = v[1] + (int)((float)(v[3] - v[1]) * 0.925f);
    if (busy) {
        for (k = 0; icon < 0 && k < gm_sprite_count; k++) if (gm_sprites[k].name && !strcmp(gm_sprites[k].name, "sprUpdSaving")) icon = k;
        /* −0.02 (менше за 1/16 пікселя кадру): інакше край текселя 2× — точно на пікселі, і заокруглення інтерполяції інколи бере сусідній
         * рядок — на нерухомому малюнку це видно зазубринами */
        if (icon >= 0 && gm_sprites[icon].width)
            gm_draw_sprite_ext(icon, t / 6 % 11, (gm_real)x - (gm_real)GMLIT(0.02), (gm_real)y - (gm_real)GMLIT(0.02), 1, 1, 0, C_WHITE, 1);
        t++;
    }
    if (why) {
        char s[64];
        GMCardSlot sl[2];
        int cur, need;
        gm_card->slots(sl, &cur, &need);
        if (why == GM_CARD_E_GONE && slot < 0) strcpy(s, "NO MEMORY CARD");
        else if (why == GM_CARD_E_GONE) snprintf(s, sizeof s, "NO MEMORY CARD IN SLOT %d", slot + 1);
        else if (why == GM_CARD_E_FULL) snprintf(s, sizeof s, "NOT ENOUGH FREE SPACE: %d KB NEEDED", need);
        else if (why == GM_CARD_E_OTHER) snprintf(s, sizeof s, "ANOTHER SAVED GAME IS IN SLOT %d", slot + 1);
        else if (why == GM_CARD_E_READ) snprintf(s, sizeof s, "CAN'T READ THE CARD IN SLOT %d", slot + 1);
        else snprintf(s, sizeof s, "CAN'T WRITE TO THE CARD IN SLOT %d", slot + 1);
        center_small();
        x = (v[0] + v[2]) / 2;
        for (k = 1; k >= 0; k--) {   /* тінь, потім текст */
            text((gm_real)(x + k), (gm_real)(y - 24 + k), k ? 0 : C_YELLOW, s_fail1);
            text((gm_real)(x + k), (gm_real)(y - 10 + k), k ? 0 : C_WHITE, s);
        }
    }
    gm_draw_over(0);
}

/* ---- екран карт: рівень 5 меню objTitle (updated_menu.py) ----
 * У GML — лише level і select; решта тут. Відповіді, що залежать від карт, ідуть через gm_card_rec: запис вводу зберігає їх (рядки B), а
 * відтворення бере звідти — карти там немає, і меню проходить ті самі кроки без малюнка. */
int (*gm_card_rec)(int v) HM_BSS_TAIL = 0;
static int s_kind HM_BSS_TAIL = 0, s_ask HM_BSS_TAIL = -1;   /* GM_CARD_ASK_*; слот, про збереження в якому питаємо, або −1 */
enum { R_STAY = 0, R_START = 1, R_RELOAD = 3, R_OPTIONS = 4, R_SELECT = 10, R_ASK = 20 };   /* відповіді меню — updated_menu.py */

static HM_TAIL float wave(float dir) { return 0.5f + 0.5f * cosf(dir * 10.0f * (3.14159265f / 180.0f)); }   /* 0.5 + lengthdir_x(0.5, dir · 10) */
static HM_TAIL unsigned mix(unsigned a, unsigned b, float t) {
    unsigned r = 0;
    int k;
    for (k = 0; k < 24; k += 8) {
        float x = (float)(int)(a >> k & 255u), y = (float)(int)(b >> k & 255u);
        r |= (unsigned)(int)(x + (y - x) * t) << k;
    }
    return r;
}
/* рядок меню — як objTitle Step: вибраний тягне рожевий слід, решта переливається біло-блакитним у два шари */
static HM_TAIL void row(gm_real x, gm_real y, const char *s, int on, int usable, float dir) {
    int k, n;
    if (on) {
        n = (int)(6.0f + 10.0f * (wave(dir) - 0.5f));
        for (k = 0; k < n; k++) text(x + (gm_real)k, y, mix(C_FUCHSIA, C_WHITE, (float)k * 0.085f), s);
    } else if (!usable) text(x, y, C_GRAY, s);
    else {
        text(x + 1, y + 1, mix(C_WHITE, C_AQUA, wave(dir)), s);
        text(x, y, mix(C_WHITE, C_AQUA, 1.0f - wave(dir)), s);
    }
}
static HM_TAIL int usable(const GMCardSlot *s) { return s->st == GM_CARD_FREE || s->st == GM_CARD_SAVE; }
static HM_TAIL gm_real note_y(void) { return (gm_real)(gm_lang > 1 ? 16 : 14); }   /* рядок під пунктом; шрифти порту (D-105) на 4 пікселі вищі */
static HM_TAIL void slot_text(const GMCardSlot *s, int need, int cur, char *b, size_t n) {
    static const char *const name[] = { "NO CARD", "NOT A FORMATTED PLAYSTATION 2 CARD", "", "", "SAVED GAME", "THE CARD DOESN'T RESPOND, REINSERT IT" };
    const char *use = cur ? ", IN USE" : "";
    if (s->st == GM_CARD_FULL) snprintf(b, n, "NO SPACE, YOU NEED TO FREE %d KB", need - s->free_kb);
    else if (s->st == GM_CARD_FREE) snprintf(b, n, "NEW SAVE, %d KB FREE%s", s->free_kb, use);
    else if (s->st == GM_CARD_SAVE && s->levels >= 0) snprintf(b, n, "SAVED GAME, %d OF 20 LEVELS%s", s->levels, use);
    else snprintf(b, n, "%s%s", name[s->st], use);
}
static const char *const s_why[] = {   /* GM_CARD_ASK_*; у GM_CARD_ASK_MENU рядка немає */
    "", "CHOOSE WHERE TO SAVE YOUR PROGRESS", "BOTH CARDS HAVE A SAVED GAME, CHOOSE ONE", "INSERT A CARD OR YOUR PROGRESS WILL BE LOST",
    "FAILED TO SAVE YOUR PROGRESS"
};
static HM_TAIL int answer(int v) { return gm_card_rec ? gm_card_rec(v) : v; }

/* екран відкрито: 1 + рядок, на якому стати; 0 — карт немає (або у відтворенні його тут не відкривали) */
static HM_TAIL int page_open(int kind) {
    GMCardSlot sl[2];
    int cur, need, v = 0;
    if (gm_card && kind) {
        gm_card->slots(sl, &cur, &need);
        v = 1 + (cur >= 0 ? cur : usable(&sl[0]) ? 0 : usable(&sl[1]) ? 1 : 2);
    }
    v = answer(v);
    if (!v) return 0;
    s_kind = kind ? kind : GM_CARD_ASK_SLOT;
    s_ask = -1;
    if (gm_card) gm_card->open(1);
    return v;
}
#define BIC(n) HM_TAIL GMValue gmb_##n(GMCtx *ctx, int argc, const GMValue *argv)
#define UNUSED (void)ctx, (void)argc, (void)argv
#define A(k) ((k) < argc ? argv[k].r : (gm_real)0)
/* чи є пункт: на PS2; у відтворенні — якщо був під час запису (HMREC 14) */
BIC(hm_card_item) { UNUSED; return gm_num(gm_card_item > 0 ? (gm_real)1 : (gm_real)0); }
/* objTitle Create: 1 + рядок, якщо гравця є про що спитати */
BIC(hm_card_ask) { UNUSED; return gm_num((gm_real)page_open(gm_card ? gm_card->ask() : GM_CARD_ASK_NO)); }
/* пункт OPTIONS: рядок, на якому стати, або −1 */
BIC(hm_card_open) { UNUSED; return gm_num((gm_real)(page_open(GM_CARD_ASK_MENU) - 1)); }
BIC(hm_card_move) {
    int n = s_ask >= 0 ? 2 : 3;
    UNUSED;
    return gm_num((gm_real)(((int)A(0) + (int)A(1) + n) % n));
}
BIC(hm_card_back) {   /* ○: від питання — до слотів, з екрана — в OPTIONS; питання старту без відповіді не закрити */
    int v = s_ask >= 0 ? R_SELECT + s_ask : s_kind == GM_CARD_ASK_MENU ? R_OPTIONS : R_STAY;
    UNUSED;
    s_ask = -1;
    if (v == R_OPTIONS && gm_card) gm_card->open(0);
    return gm_num((gm_real)v);
}
static HM_TAIL int choose(int sel) {
    const int done = s_kind == GM_CARD_ASK_MENU ? R_OPTIONS : R_START;
    GMCardSlot sl[2];
    int cur, need, k;
    if (!gm_card || !gm_card->slots(sl, &cur, &need)) return R_STAY;   /* слоти ще переглядаються */
    if (s_ask >= 0) {
        k = sl[s_ask].st == GM_CARD_SAVE && !sl[s_ask].ours ? gm_card->pick(s_ask, sel ? GM_CARD_OVERWRITE : GM_CARD_LOAD) : -1;
        return k < 0 ? R_SELECT + s_ask : k ? R_RELOAD : done;
    }
    if (sel == 2) { gm_card->pick(-1, GM_CARD_USE); return done; }
    if (!usable(&sl[sel])) return R_STAY;
    if (sl[sel].st == GM_CARD_FREE || sl[sel].ours) { gm_card->pick(sel, GM_CARD_USE); return done; }
    if (s_kind == GM_CARD_ASK_MENU || s_kind == GM_CARD_ASK_FAILED) return R_ASK + sel;   /* є що втратити */
    return gm_card->pick(sel, GM_CARD_LOAD) == 1 ? R_RELOAD : R_STAY;
}
BIC(hm_card_ok) {   /* × */
    int v = answer(choose((int)A(0)));
    UNUSED;
    s_ask = v >= R_ASK ? v - R_ASK : v == R_STAY ? s_ask : -1;
    if (v != R_STAY && v < R_SELECT && gm_card) gm_card->open(0);
    if (v == R_RELOAD) gm_ach_reload();
    return gm_num((gm_real)v);
}
/* пояснення дрібним — як в OPTIONS гри (objTitle Step, рівні 3 і 4): чорна тінь на піксель правіше, чотири кути переливаються біло-жовтим */
static HM_TAIL void note(gm_real x, gm_real y, const char *s, int on, float dir) {
    GMValue a[8];
    int k;
    text(x + 1, y, 0, s);
    if (!on) { text(x, y, C_GRAY, s); return; }
    a[0] = gm_num(x); a[1] = gm_num(y);
    a[2].r = 0; a[2].s = s;
    for (k = 0; k < 4; k++) a[3 + k] = gm_num((gm_real)(int)mix(C_WHITE, C_YELLOW, wave(dir + (float)k * 9.0f)));   /* dir · 10 + 90 k */
    a[7] = gm_num(1);
    gmt_draw_text_color(0, 8, a);
}
/* hm_card_draw(x, y, select, dir): рядки під назвою гри, у global.surf1, як решта меню (контур додає objTitle Draw) */
BIC(hm_card_draw) {
    gm_real x = A(0), y = A(1) + 56;   /* перший рядок меню */
    float dir = (float)A(3);
    int sel = (int)A(2), cur, need, k;
    GMCardSlot sl[2];
    char d[64];
    UNUSED;
    if (!gm_card) return gm_num(0);
    gm_draw_over(2);
    gm_card->slots(sl, &cur, &need);
    set1(gmb_draw_set_halign, 1);
    set1(gmb_draw_set_valign, 1);
    set1(gmt_draw_set_font, font_by_name("fntWarning"));
    if (s_ask >= 0) {
        snprintf(d, sizeof d, "SLOT %d ALREADY HAS A SAVED GAME", s_ask + 1);
        note(x, y - 6, d, 1, dir);
        y += 12;
        note(x, y + note_y(), "CONTINUE THE GAME FROM THIS CARD", 1, dir);
        note(x, y + 34 + note_y(), "THE SAVED GAME ON THIS CARD WILL BE LOST", 1, dir);
        set1(gmt_draw_set_font, font_by_name("fntMenu"));
        row(x, y, "LOAD IT", sel == 0, 1, dir);
        row(x, y + 34, "OVERWRITE IT", sel == 1, 1, dir);
    } else {
        if (s_kind != GM_CARD_ASK_MENU) { note(x, y - 6, s_why[s_kind], 1, dir); y += 12; }
        for (k = 0; k < 2; k++) {
            slot_text(&sl[k], need, cur == k, d, sizeof d);
            note(x, y + note_y() + (gm_real)(k * 34), d, usable(&sl[k]), dir);
        }
        set1(gmt_draw_set_font, font_by_name("fntMenu"));
        for (k = 0; k < 2; k++) row(x, y + (gm_real)(k * 34), k ? "SLOT 2" : "SLOT 1", sel == k, usable(&sl[k]), dir);
        row(x, y + 66, "DON'T SAVE", sel == 2, 1, dir);
    }
    gm_draw_over(0);
    return gm_num(0);
}
