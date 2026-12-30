#ifndef GM_LANG_H
#define GM_LANG_H
#include "gm.h"
/* Інші мови (R8, DEVIATION(D-101): українська; R8.9, D-105: мови порту) — lang.c */
extern int gm_lang;        /* 0 — англійська (exe), 1 — українська, 2… — мови порту (pack_lang.py: LANGS); змінює лише gm_lang_set */
int gm_lang_set(int id);   /* розпакувати тексти мови; повертає, яка мова тепер (0, якщо її немає або бракує пам'яті) */
/* Платформа, що тримає в пам'яті шрифти лише вибраної мови (PS2: res_load.c): fn(набір — pack_lang.py: KINDS; −1 — англійська) → 0, якщо бракує пам'яті */
void gm_lang_on_fonts(int (*fn)(int kind));
int gm_lang_by_code(const char *code);   /* "uk", "fr"… → номер; немає — 0 */
extern int gm_lang_own;    /* мова порту, а шрифт — самої гри: напис лишається англійським і поводиться як в англійській грі */
extern int gm_lang_item;   /* пункт LANGUAGE у меню: −1 — вирішує збірка (є переклад), 0 — немає (старі записи вводу) */
int gm_lang_have(void);    /* у збірці є переклад */
extern int gm_lang_log;    /* лише ПК: --lang-log */
const char *gm_tr(const char *s);
const char *gm_two_rows(const char *s, gm_real k, int lim, int hyphen);   /* s, ширший за lim (з масштабом k), — у два рядки */
#endif
