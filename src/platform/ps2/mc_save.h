/* mc_save.h — збереження гри на Memory Card (D-91): saves.dat, volume.dat, achievements.dat. */
#ifndef MC_SAVE_H
#define MC_SAVE_H

#include "card.h"

int  mc_save_load(void);          /* на старті, чекає на карту: 1 — збереження прочитано, 0 — карта без збереження, −1 — карти немає */
void mc_save_tick(void);          /* раз на кадр, без очікування */
/* вибір карти (D-96) — поля GMCardOps (card.h) */
int  mc_save_ask(void);
void mc_save_open(int on);
int  mc_save_slots(GMCardSlot out[2], int *cur, int *need_kb);
int  mc_save_pick(int slot, int how);
int  mc_save_busy(void);
int  mc_save_failed(int *slot);
void mc_save_480i(void);          /* збережена роздільність → 480i */
void mc_save_finish(void (*wait)(void));   /* вихід із гри: дописати; wait — пауза на кадр */
void mc_save_boot(int use_card);  /* mc_ps2.c: модулі IOP, mc_save_load, утриманий SELECT → 480i */

#endif
