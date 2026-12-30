/* script_input.h — сценарний ввід геймпада для PC-збірок (hm_headless, hm_sdl, hm_gssim).
 *   "A@400,START@460,LX=-32767@500-560,MR@600-640": кнопка (A B X Y START BACK UP DOWN LEFT RIGHT LB RB L2 R2 LSTICK RSTICK; MR — права кнопка миші) або вісь (LX/LY/RX/RY/LT/RT=значення) у кадрах [f0, f1). */
#ifndef HM_SCRIPT_INPUT_H
#define HM_SCRIPT_INPUT_H
#include "rt.h"
void si_parse(char *spec);
int  si_active(void);                       /* є хоч один запис */
void si_apply(long frame, GMPad *pad);      /* додати сценарій кадру до pad (кнопки — OR, осі — заміна) */
void si_lang(int argc, char **argv);   /* --lang uk | en: мова показу (lang.c) — і для старих записів, логіки вона не змінює */
void si_logo(int argc, char **argv);   /* gm_upd_logo за ключами запуску (hm_sdl, PS2) */
#endif
