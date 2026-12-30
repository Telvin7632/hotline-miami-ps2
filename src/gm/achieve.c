/*
 * achieve.c — досягнення всередині гри (R6.z). DEVIATION(D-97): в exe й порті їх веде платформа (Steam, PSN) — вона ж показує
 * повідомлення й список; на PS2 її немає.
 *
 * Гра кличе SteamSetAchievement / SteamIncStat, накладка (tools/gmlc/achievements.py) переводить їх сюди. Таблиця (назви з копії гри,
 * лічильники, пороги) — build/game/gm_achieve.inc. Стан — поза global: смерть і рестарт (game_load) відкритого не забирають, і хеші
 * стану гри не міняються. Між запусками — trophies.dat: рядок 0 / 1 у порядку таблиці, далі по рядку на лічильник (порядок STATS).
 * Екран — окремий пункт головного меню; значки — справжні, з кешу Steam користувача (gm7dec/steam_icons.py), у git їх немає.
 * Лічильник сам запису не викликає — лише разом зі збереженням гри (gm_ach_saving, vfs.c) або з новим досягненням: карту не зношуємо.
 */
#include <stdio.h>
#include <string.h>

#include "rt.h"
#include "hm_tail.h"
#include "lang.h"

typedef struct { const char *id, *title, *desc, *stat; int limit; } Ach;
static const Ach s_ach[] = {
#include "gm_achieve.inc"
};
#define N ((int)(sizeof s_ach / sizeof s_ach[0]))
#define ALL 0                   /* перше: коли є всі інші */
#define STATS 5
static const char *const s_stat_name[STATS] = { "Windows", "Dogs", "Deaths", "Kills", "Car" };
#define FILE_NAME "trophies.dat"
#define ICON 32                 /* значок: піксель-арт 32×32 (gm7dec/steam_icons.py); кадр N — «ще не відкрито» */

static unsigned char s_got[N] HM_BSS_TAIL;
static int s_stat[STATS] HM_BSS_TAIL;
static int s_loaded HM_BSS_TAIL = 0, s_dirty HM_BSS_TAIL = 0;
static unsigned char s_queue[N] HM_BSS_TAIL;   /* повідомлення чекають одне одного */
static int s_qn HM_BSS_TAIL = 0, s_qt HM_BSS_TAIL = 0;
#define SHOW (s_qn > 3 ? 60 : 130)   /* кадрів на повідомлення; черга зі старого збереження — швидше */

GMValue gmt_draw_set_font(GMCtx *, int, const GMValue *);
GMValue gmb_draw_set_color(GMCtx *, int, const GMValue *);
GMValue gmb_draw_set_halign(GMCtx *, int, const GMValue *);
GMValue gmb_draw_set_valign(GMCtx *, int, const GMValue *);
GMValue gmt_draw_text(GMCtx *, int, const GMValue *);
GMValue gmt_draw_text_transformed(GMCtx *, int, const GMValue *);
GMValue gmb_draw_rectangle(GMCtx *, int, const GMValue *);
GMValue gmb_draw_sprite_ext(GMCtx *, int, const GMValue *);
GMValue gmt_string_width(GMCtx *, int, const GMValue *);

static HM_TAIL int enabled(void) { return gm_pad_layout == GM_LAYOUT_PS; }

/* Збереження могло змінитися (вибір іншої карти, D-96): перечитати */
HM_TAIL void gm_ach_reload(void) { s_loaded = 0; s_dirty = 0; s_qn = 0; }
static HM_TAIL void load(void) {
    unsigned long n = 0, i = 0;
    const char *p;
    int k;
    if (s_loaded) return;
    s_loaded = 1;
    memset(s_got, 0, sizeof s_got);
    memset(s_stat, 0, sizeof s_stat);
    if (!(p = gm_vfs_get(FILE_NAME, &n))) return;
    for (k = 0; i < n && p[i] >= '0' && p[i] <= '9'; i++, k++) if (k < N) s_got[k] = p[i] == '1';
    for (k = 0; k < STATS; k++) {
        while (i < n && (p[i] < '0' || p[i] > '9')) i++;
        for (; i < n && p[i] >= '0' && p[i] <= '9'; i++) if (s_stat[k] < 100000000) s_stat[k] = s_stat[k] * 10 + (p[i] - '0');
    }
}
static HM_TAIL void save(void) {
    char b[N + STATS * 12 + 4];
    int k, at = 0;
    s_dirty = 0;
    for (k = 0; k < N; k++) b[at++] = s_got[k] ? '1' : '0';
    for (k = 0; k < STATS; k++) at += snprintf(b + at, sizeof b - (size_t)at, "\r\n%d", s_stat[k]);
    gm_vfs_put(FILE_NAME, b, (unsigned long)at);
    if (gm_vfs_persist_hook) gm_vfs_persist_hook(FILE_NAME, b, (unsigned long)at, 0);
}
/* vfs.c: гра щойно записала свій файл — разом із ним і лічильники */
HM_TAIL void gm_ach_saving(void) { if (s_dirty && enabled()) save(); }

static HM_TAIL void unlock(int k) {
    int i, left = 0;
    if (s_got[k]) return;
    s_got[k] = 1;
    s_queue[s_qn++] = (unsigned char)k;
    printf("[ach] %s\n", s_ach[k].id);
    for (i = 0; i < N; i++) left += i != ALL && !s_got[i];
    if (!left && !s_got[ALL]) { unlock(ALL); return; }
    save();
}

#define BI(name) HM_TAIL GMValue gmb_##name(GMCtx *ctx, int argc, const GMValue *argv)
#define UNUSED (void)ctx, (void)argc, (void)argv
#define NUM(k) ((k) < argc ? argv[k].r : (gm_real)0)
#define STR(k) ((k) < argc && argv[k].s ? argv[k].s : "")

BI(hm_achieve) {
    int k;
    UNUSED;
    if (!enabled()) return GM_UNDEF;
    load();
    for (k = 0; k < N && strcmp(s_ach[k].id, STR(0)); k++) {}
    if (k < N) unlock(k);
    else printf("[ach] ERROR: unknown %s\n", STR(0));
    return GM_UNDEF;
}
BI(hm_ach_stat) {
    int k, i;
    UNUSED;
    if (!enabled()) return GM_UNDEF;
    load();
    for (k = 0; k < STATS && strcmp(s_stat_name[k], STR(0)); k++) {}
    if (k == STATS) { printf("[ach] ERROR: unknown counter %s\n", STR(0)); return GM_UNDEF; }
    s_stat[k] += (int)NUM(1);
    s_dirty = 1;
    for (i = 0; i < N; i++) if (!strcmp(s_ach[i].stat, s_stat_name[k]) && s_stat[k] >= s_ach[i].limit) unlock(i);
    return GM_UNDEF;
}

/* ---- малювання ---- */
#define C_WHITE 0xFFFFFFu
#define C_YELLOW 0x00FFFFu      /* BGR, як у GM */
#define C_FUCHSIA 0xFF00FFu
#define C_GRAY 0xA0A0A0u
static HM_TAIL void set1(GMValue (*f)(GMCtx *, int, const GMValue *), int v) { GMValue a = gm_num((gm_real)v); f(0, 1, &a); }
static HM_TAIL void font(const char *name) {
    int k;
    for (k = 0; k < gm_font_count; k++) if (gm_font_names[k] && !strcmp(gm_font_names[k], name)) { set1(gmt_draw_set_font, k); return; }
}
static HM_TAIL void text(gm_real x, gm_real y, unsigned col, const char *s) {
    GMValue a[3];
    a[0] = gm_num(x); a[1] = gm_num(y);
    a[2].r = 0; a[2].s = s;
    set1(gmb_draw_set_color, (int)col);
    gmt_draw_text(0, 3, a);
}
static HM_TAIL void shadowed(gm_real x, gm_real y, unsigned col, const char *s) { text(x + 1, y + 1, 0, s); text(x, y, col, s); }
/* видима частина view: ліво, верх, право (режим екрана може обрізати край, D-80) */
static HM_TAIL void visible(int v[3]) {
    int m[4];
    v[0] = v[1] = 0; v[2] = 399;
    if (gm_hud_crop && gm_hud_crop(m)) { v[0] = m[0]; v[1] = m[1]; v[2] = 399 - m[2]; }
}
/* назва — шрифтом меню; не вміщується в видиме — дрібним */
static HM_TAIL void title(gm_real x, gm_real y, unsigned col, const char *s, int width) {
    GMValue a;
    a.r = 0; a.s = s;
    font("fntMenu");
    if (gm_round_int(gmt_string_width(0, 1, &a).r) > width) font("fntWarning");
    shadowed(x, y, col, s);
}
/* довгий опис — у два рядки: розрив ('#') на пробілі, найближчому до середини */
static HM_TAIL void wrap(char *b, size_t n, const char *s, int width) {
    int k, best = -1, len;
    GMValue a;
    snprintf(b, n, "%s", gm_tr(s));   /* перекласти до розриву: далі ключ уже не той */
    a.r = 0; a.s = b;
    if (gm_round_int(gmt_string_width(0, 1, &a).r) <= width) return;
    len = (int)strlen(b);
    for (k = 0; k < len; k++) if (b[k] == ' ' && (best < 0 || (2 * k > len ? 2 * k - len : len - 2 * k) < (2 * best > len ? 2 * best - len : len - 2 * best))) best = k;
    if (best >= 0) b[best] = '#';
}

static HM_TAIL int width(const char *s) { GMValue a; a.r = 0; a.s = s; return gm_round_int(gmt_string_width(0, 1, &a).r); }
static HM_TAIL void rect(gm_real x0, gm_real y0, gm_real x1, gm_real y1, unsigned col, int outline) {
    GMValue a[5];
    a[0] = gm_num(x0); a[1] = gm_num(y0); a[2] = gm_num(x1); a[3] = gm_num(y1); a[4] = gm_num((gm_real)outline);
    set1(gmb_draw_set_color, (int)col);
    gmb_draw_rectangle(0, 5, a);
}
static HM_TAIL int find_icons(const char *name, int frames) {   /* → номер спрайта або −1 */
    int k;
    for (k = 0; k < gm_sprite_count && !(gm_sprites[k].name && !strcmp(gm_sprites[k].name, name)); k++) {}
    return k < gm_sprite_count && gm_sprites[k].frames == frames ? k : -1;
}
static HM_TAIL void sprite(int spr, int frame, gm_real x, gm_real y, unsigned col) {
    GMValue a[9];
    a[0] = gm_num((gm_real)spr); a[1] = gm_num((gm_real)frame); a[2] = gm_num(x); a[3] = gm_num(y);
    a[4] = a[5] = a[8] = gm_num(1); a[6] = gm_num(0); a[7] = gm_num((gm_real)col);
    gmb_draw_sprite_ext(0, 9, a);
}
/* Значок k (N — «ще не відкрито»), лівий верхній кут. Немає значків (кеш Steam порожній) — плитка з рамкою */
static HM_TAIL void icon(int k, gm_real x, gm_real y, unsigned col) {
    static int spr HM_BSS_TAIL = 0;
    if (!spr) spr = find_icons("sprUpdAchievement", N + 1);
    if (spr > 0) { sprite(spr, k, x, y, col); return; }
    rect(x, y, x + ICON - 1, y + ICON - 1, 0, 0);
    rect(x + 1, y + 1, x + ICON - 2, y + ICON - 2, k < N ? C_YELLOW : C_GRAY, 1);
}
/* Напис меню з «об'ємних» шарів (CONTINUE, досягнення; вирівнювання — по центру), як draw_text_transformed(x, y, s, k, k, 0) з k = 1…1.21,
 * але не ширший за vis − 16. DEVIATION(D-80): масштаб ніколи не менший за 1 — інакше з літер випадають рядки й стовпці (автор, 2026-12-22).
 * Убік шари ростуть лише до межі (угору — як у грі); напис, ширший за межу і без росту, — зі щільнішими літерами (CHAPTER SEVENTEEN: 319 → 303,
 * на піксель між літерами). Не в draw.c: там новий виклик розщеплює draw_text_ext, і гарячий код зсувається (nmcmp). */
static HM_TAIL void text_grow(gm_real x, gm_real y, const char *s, gm_real k, int vis) {
    int lim = vis - 16, w, n, t = 0;
    gm_real kx = k, m;
    char c[2] = { 0, 0 };
    GMValue a[6];
    s = gm_tr(s);
    w = width(s); n = (int)strlen(s);
    if ((gm_real)w * (gm_real)GMLIT(1.22) > (gm_real)lim && n > 1) {
        if (w > lim) { t = (w - lim + n - 2) / (n - 1); w -= t * (n - 1); }
        m = 1 + (k - 1) * ((gm_real)lim / (gm_real)w - 1) / (gm_real)GMLIT(0.22);
        if (kx > m) kx = m;
    }
    a[0] = gm_num(x); a[1] = gm_num(y); a[2].r = 0; a[2].s = s; a[3] = gm_num(kx); a[4] = gm_num(k); a[5] = gm_num(0);
    if (!t) { gmt_draw_text_transformed(0, 6, a); return; }
    x = (gm_real)gm_round_int(x - (gm_real)w * kx * (gm_real)GMLIT(0.5));
    set1(gmb_draw_set_halign, 0);
    for (a[2].s = c; *s; s++) {
        c[0] = *s;
        a[0] = gm_num(x);
        gmt_draw_text_transformed(0, 6, a);
        x += (gm_real)(width(c) - t) * kx;
    }
    set1(gmb_draw_set_halign, 1);
}
BI(hm_text_grow) {
    int m[4], on = gm_hud_crop && gm_hud_crop(m), vis = gm_state.views[0].wview - (on ? m[0] + m[2] : 0);
    GMValue a[6];
    const char *s = STR(2), *two;
    char b[64], *cut;
    if (gm_lang && strlen(s) < sizeof b) {   /* D-101: «РОЗДІЛ ДЕВ'ЯТНАДЦЯТИЙ» — 383 пікселі: щільніше, ніж на піксель між літерами, вони злипаються — у два рядки */
        two = gm_two_rows(s, 1, vis - 16 + (int)strlen(s) - 1, 0);
        if ((cut = strchr(strcpy(b, two), '#')) != 0) {
            *cut = 0;
            text_grow(NUM(0), NUM(1) - 10, b, NUM(3), vis);
            text_grow(NUM(0), NUM(1) + 10, cut + 1, NUM(3), vis);
            return GM_UNDEF;
        }
    }
    if (on || (gm_lang && !gm_lang_own)) { text_grow(NUM(0), NUM(1), s, NUM(3), vis); return GM_UNDEF; }
    a[0] = argv[0]; a[1] = argv[1]; a[2] = argv[2]; a[3] = a[4] = argv[3]; a[5] = gm_num(0);
    (void)argc;
    return gmt_draw_text_transformed(ctx, 6, a);
}

/* a → b, t = 0 … 1 */
static HM_TAIL unsigned mix(unsigned a, unsigned b, gm_real t) {
    unsigned c = 0;
    int k;
    for (k = 0; k < 24; k += 8) c |= (unsigned)((int)(a >> k & 255u) + (int)((gm_real)((int)(b >> k & 255u) - (int)(a >> k & 255u)) * t)) << k;
    return c;
}

/* Повідомлення поверх гри: мала чорна плашка, як рахунок і патрони гри, від лівого краю вгорі (вільний кут) — значок 16×16 і назва дрібним
 * шрифтом. Виїжджає, стоїть і ховається; без заголовка й миготіння (автор, 2026-12-22: «мінімізувати, щоб не відволікало») */
#define MINI 16
#define SLIDE 8
HM_TAIL void gm_ach_overlay(void) {
    static int spr HM_BSS_TAIL = 0;
    int v[3], k, w, x, y, full, pad = 14;   /* 14 — відступ напису патронів гри від краю (18 · 0.8) */
    if (!s_qn) return;
    k = s_queue[0];
    if (++s_qt > SHOW) {
        s_qt = 0;
        memmove(s_queue, s_queue + 1, (size_t)--s_qn);
        return;
    }
    if (!spr) spr = find_icons("sprUpdAchievementMini", N);
    gm_draw_over(1);
    visible(v);
    font("fntWarning");
    w = width(s_ach[k].title);
    if (spr > 0) pad += MINI + 4;
    full = pad + w + 6;
    x = v[0];
    if (s_qt < SLIDE) x -= full * (SLIDE - s_qt) / SLIDE;
    else if (s_qt > SHOW - SLIDE) x -= full * (s_qt - (SHOW - SLIDE)) / SLIDE;
    y = (v[1] > 0 && v[1] < 16 ? 16 : v[1]) + 6;   /* 240p: перші рядки ховає рамка ТВ (draw.c: tv_safe) */
    rect((gm_real)(x - 1), (gm_real)y, (gm_real)(x + full), (gm_real)(y + MINI + 1), 0, 0);
    if (spr > 0) sprite(spr, k, (gm_real)(x + pad - MINI - 4), (gm_real)(y + 1), C_WHITE);
    set1(gmb_draw_set_halign, 0);
    set1(gmb_draw_set_valign, 1);
    text((gm_real)(x + pad), (gm_real)(y + 9), C_WHITE, s_ach[k].title);
    gm_draw_over(0);
}

/* ---- пункти меню (updated_menu.py) ----
 * hm_ach_main() — 1: ACHIEVEMENTS у головному меню, на місці LEADERBOARDS порту (0x85b1b0: START, CONTINUE, LEADERBOARDS, OPTIONS, EXIT), і
 * свій екран. hm_ach_item() — 1: список в OPTIONS, лише для записів вводу версії 15. Пункт — з індексом 4: решта — як в exe. */
static HM_TAIL int on_main(void) { return gm_upd_rest && gm_ach_menu && enabled(); }
BI(hm_ach_main) { UNUSED; return gm_num((gm_real)on_main()); }
BI(hm_ach_item) { UNUSED; return gm_num(gm_upd_rest && !gm_ach_menu && enabled() ? (gm_real)1 : (gm_real)0); }
static const unsigned char s_order[5] = { 0, 1, 4, 2, 3 };   /* рядок → індекс пункту */
static HM_TAIL int row_of(int item) { int k; for (k = 0; k < 4 && s_order[k] != item; k++) {} return k; }
BI(hm_main_row) { UNUSED; return gm_num((gm_real)(on_main() ? row_of((int)NUM(0)) : (int)NUM(0))); }
BI(hm_main_move) { UNUSED; return gm_num((gm_real)s_order[(row_of((int)NUM(0)) + (int)NUM(1) + 5) % 5]); }
/* список версії 15: хід вводу — той самий, малюється лише назва */
BI(hm_ach_move) { UNUSED; return gm_num((gm_real)(((int)NUM(0) + (int)NUM(1) + N) % N)); }
BI(hm_ach_draw) {
    int v[3], k = (int)NUM(2);
    UNUSED;
    load();
    gm_draw_over(2);
    visible(v);
    set1(gmb_draw_set_halign, 1);
    set1(gmb_draw_set_valign, 1);
    if (k >= 0 && k < N) title(NUM(0), NUM(1) + 76, s_got[k] ? C_FUCHSIA : C_WHITE, s_ach[k].title, v[2] - v[0] - 16);
    gm_draw_over(0);
    return GM_UNDEF;
}

/* ---- екран ACHIEVEMENTS: кімната rmControls (тло, пальми й переходи — її), вміст — цей ----
 * hm_ach_open() — із меню; hm_ach_enter() — objShowControls Create; hm_ach_screen() — 1, поки екран цей. */
#define COLS 9
#define ROWS ((N + COLS - 1) / COLS)
#define GRID_Y 82               /* смуга між чорними краями — 44 … 212: назва, сітка 9×4 (288×128) */
static int s_open HM_BSS_TAIL = 0, s_screen HM_BSS_TAIL = 0, s_dir HM_BSS_TAIL = 0, s_held HM_BSS_TAIL = 0;
BI(hm_ach_open) { UNUSED; s_open = 1; return GM_UNDEF; }
BI(hm_ach_enter) { UNUSED; s_screen = s_open; s_open = s_dir = s_held = 0; load(); return GM_UNDEF; }
BI(hm_ach_screen) { UNUSED; return gm_num((gm_real)s_screen); }
BI(hm_ach_got) { int k = (int)NUM(0); UNUSED; return gm_num(k >= 0 && k < N && s_got[k] ? (gm_real)1 : (gm_real)0); }
/* hm_ach_nav(select, стік x, стік y) → select: крок на нахил, утримуваний — далі що 6 кадрів. Поріг — як у решті меню порту (22500) */
BI(hm_ach_nav) {
    int k = (int)NUM(0), d = NUM(1) > 22500 ? 1 : NUM(1) < -22500 ? 2 : NUM(2) < -22500 ? 3 : NUM(2) > 22500 ? 4 : 0;
    UNUSED;
    if (d != s_dir) { s_dir = d; s_held = 0; } else if (d) s_held++;
    if (!d || (s_held && (s_held < 24 || s_held % 6))) return gm_num((gm_real)k);
    if (d == 1) k = (k + 1) % N;
    else if (d == 2) k = (k + N - 1) % N;
    else if (d == 3) { k += COLS; if (k >= N) k %= COLS; }
    else { k -= COLS; if (k < 0) for (k += COLS * ROWS; k >= N; k -= COLS) {} }
    return gm_num((gm_real)k);
}
/* hm_ach_title(x, y, select, шар) — назва шарами, як у CONTINUE; ширша за екран (4 з 35) — у два рядки, шарів менше: угорі чорний край */
BI(hm_ach_title) {
    int v[3], k = (int)NUM(2), layer = (int)NUM(3), vis;
    gm_real m = 1 + (gm_real)layer * (gm_real)GMLIT(0.01);
    char b[64], *cut;
    UNUSED;
    if (k < 0 || k >= N) return GM_UNDEF;
    visible(v);
    vis = v[2] - v[0] + 1;
    font("fntMenu");
    wrap(b, sizeof b, s_ach[k].title, vis - 16 + (int)strlen(s_ach[k].title) - 1);   /* на піксель щільніше — ще один рядок */
    if (!(cut = strchr(b, '#'))) { text_grow(NUM(0), NUM(1), b, m, vis); return GM_UNDEF; }
    if (layer > 4) return GM_UNDEF;
    *cut = 0;
    text_grow(NUM(0), NUM(1) - 11, b, m, vis);
    text_grow(NUM(0), NUM(1) + 5, cut + 1, m, vis);
    return GM_UNDEF;
}
/* hm_ach_grid(select, dir) */
BI(hm_ach_grid) {
    int v[3], k, sel = (int)NUM(0), t = (int)(NUM(1) * 4) % 64;
    gm_real x0, x, y;
    unsigned c;
    UNUSED;
    visible(v);
    gm_draw_over(2);
    x0 = (gm_real)((v[0] + v[2] + 1 - COLS * ICON) / 2);
    for (k = 0; k < N; k++) icon(s_got[k] ? k : N, x0 + (gm_real)(k % COLS * ICON), (gm_real)(GRID_Y + k / COLS * ICON), s_got[k] || k == sel ? C_WHITE : 0x909090u);
    x = x0 + (gm_real)(sel % COLS * ICON); y = (gm_real)(GRID_Y + sel / COLS * ICON);
    c = mix(C_FUCHSIA, C_WHITE, (gm_real)(t < 32 ? t : 64 - t) / 32);   /* рамка вибраного дихає, як пункт меню */
    rect(x - 2, y - 2, x + ICON + 1, y + ICON + 1, 0, 1);
    rect(x - 1, y - 1, x + ICON, y + ICON, c, 1);
    rect(x, y, x + ICON - 1, y + ICON - 1, c, 1);
    gm_draw_over(0);
    return GM_UNDEF;
}
/* hm_ach_bars(select, c_amount) — написи на чорних смугах; c_amount 0 … 180 — згасання екрана */
BI(hm_ach_bars) {
    int v[3], sel = (int)NUM(0), got = 0, k, lines = 1;
    gm_real f = NUM(1) / 180, x, y;
    char b[128];
    UNUSED;
    if (sel < 0 || sel >= N) return GM_UNDEF;
    if (f > 1) f = 1;
    visible(v);
    gm_draw_over(2);
    x = (gm_real)((v[0] + v[2] + 1) / 2);
    for (k = 0; k < N; k++) got += s_got[k];
    set1(gmb_draw_set_halign, 1);
    set1(gmb_draw_set_valign, 1);
    font("fntWarning");
    snprintf(b, sizeof b, "%d OF %d UNLOCKED", got, N);
    text(x, 32, mix(0, C_YELLOW, f), b);
    wrap(b, sizeof b, s_ach[sel].desc, v[2] - v[0] - 24);
    for (k = 0; b[k]; k++) lines += b[k] == '#';
    y = 226;
    for (k = 0; s_ach[sel].limit && k < STATS; k++) {
        char n[32];
        if (strcmp(s_ach[sel].stat, s_stat_name[k])) continue;
        snprintf(n, sizeof n, "%d OF %d", s_got[sel] || s_stat[k] > s_ach[sel].limit ? s_ach[sel].limit : s_stat[k], s_ach[sel].limit);
        text(x, 231, mix(0, C_YELLOW, f), n);
        lines = 2;
        y = 220;
    }
    text(x, y, mix(0, s_got[sel] ? C_WHITE : C_GRAY, f), b);
    gm_draw_over(0);
    return GM_UNDEF;
}
