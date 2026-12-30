/* gm_tables.h — типи таблиць, які генерує транспілятор (build/game/tables.c). */
#ifndef GM_TABLES_H
#define GM_TABLES_H

#include "gm.h"

typedef struct {
    int object;      /* індекс об'єкта */
    int type;        /* тип події GM7: 0 Create … 10 KeyRelease */
    int number;      /* підтип (номер alarm, ціль колізії, ...) */
    GMScriptFn fn;
} GMEventEntry;

typedef struct {
    int key;         /* індекс кімнати або id інстанса */
    GMScriptFn fn;
} GMCodeEntry;

typedef struct {
    int room;        /* індекс кімнати (id інстансів повторюються між кімнатами) */
    int id;          /* id інстанса */
    GMScriptFn fn;
} GMInstanceCodeEntry;

extern const GMEventEntry gm_event_table[];
extern const int gm_event_count;
extern const GMScriptFn gm_script_table[];
extern const int gm_script_count;
extern const char *const gm_script_names[];   /* ім'я скрипта за індексом (0 — порожній слот) */
extern const GMCodeEntry gm_room_cc_table[];
extern const int gm_room_cc_count;
extern const GMInstanceCodeEntry gm_instance_cc_table[];
extern const int gm_instance_cc_count;

#endif
