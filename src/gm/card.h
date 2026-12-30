/* card.h — Memory Card очима гравця (D-96): що знає про карти платформа (mc_save.c) і що з цього показує гра (card.c).
 * Без rt.h: mc_save.c перевіряється окремо від рантайму (tools/tests/test_mc_save.py). */
#ifndef GM_CARD_H
#define GM_CARD_H

/* що в слоті */
enum {
    GM_CARD_NONE,    /* карти немає */
    GM_CARD_BAD,     /* не карта PS2 або не відформатована */
    GM_CARD_FULL,    /* для нового збереження замало місця */
    GM_CARD_FREE,    /* місце є, нашого збереження немає */
    GM_CARD_SAVE,    /* є наше збереження */
    GM_CARD_UNREAD   /* збереження є, але карта його не віддає */
};
typedef struct {
    int st, free_kb;
    int levels;      /* GM_CARD_SAVE: відкрито рівнів (saves.dat); −1 — невідомо */
    int ours;        /* GM_CARD_SAVE: те саме збереження, яке веде ця гра */
} GMCardSlot;

/* чому прогрес не збережено */
enum { GM_CARD_OK, GM_CARD_E_GONE, GM_CARD_E_FULL, GM_CARD_E_OTHER, GM_CARD_E_READ, GM_CARD_E_WRITE };

/* про що питати гравця */
enum {
    GM_CARD_ASK_NO,
    GM_CARD_ASK_SLOT,      /* збереження немає, місце є на обох картах */
    GM_CARD_ASK_SAVE,      /* збереження є на обох */
    GM_CARD_ASK_NOWHERE,   /* зберігати нікуди */
    GM_CARD_ASK_FAILED,    /* останній запис не вдався */
    GM_CARD_ASK_MENU       /* гравець сам відкрив екран в OPTIONS */
};

enum { GM_CARD_USE, GM_CARD_LOAD, GM_CARD_OVERWRITE };

typedef struct GMCardOps {
    int (*ask)(void);                /* GM_CARD_ASK_*: чи є про що питати */
    void (*open)(int on);            /* екран карт відкрито: слоти перевіряються безперервно */
    /* слоти, як їх бачили востаннє; cur — куди гра пише (−1 — нікуди), need_kb — скільки місця треба новому збереженню; 1 — переглянуто
     * вже після відкриття екрана */
    int (*slots)(GMCardSlot out[2], int *cur, int *need_kb);
    int (*pick)(int slot, int how);  /* slot −1 — грати без збереження. 1 — файли гри замінено збереженням із карти, −1 — не вдалося */
    int (*busy)(void);               /* запис чекає або йде — значок */
    int (*failed)(int *slot);        /* GM_CARD_E_*, поки повідомлення на екрані; slot −1 — жодної придатної карти */
} GMCardOps;

#endif
