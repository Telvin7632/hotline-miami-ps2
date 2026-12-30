/*
 * gm_inst.h — розкладка інстанса (struct GMInstance). Окремо від rt.h, щоб згенерований код міг читати прості вбудовані
 * поля напряму (gm_inst_inl.h, -DGM_INST_INLINE у збірках рушія), не підключаючи весь внутрішній інтерфейс рантайму.
 */
#ifndef GM_INST_H
#define GM_INST_H

#include "gm.h"

#define GM_ALARMS 12

typedef struct GMArrCell GMArrCell;

struct GMInstance {
    int id, object;
    unsigned seq;               /* місце у списках за об'єктом (злиття об'єкта й нащадків); номер вставки або перебудови */
    int active;                 /* 0 — позначено видаленим (прибирається після End Step) */
    int inactive;               /* instance_deactivate_*: не бере участі в ітераціях і подіях; ≠ 0 — номер деактивації */
    /* поля перегляду й швидкої відмови колізій — у першому рядку кешу EE (64 байти; інстанс вирівняний на 64):
     * place_free / place_meeting переглядають десятки інстансів, і кожен зайвий рядок — промах кешу */
    int solid;                  /* змінювати лише через рантайм (список твердих, runtime.c: set_solid) */
    int bbox_stale, bbox_left, bbox_right, bbox_top, bbox_bottom;   /* bbox (кеш) */
    gm_real x, y, xprevious, yprevious, xstart, ystart;
    gm_real hspeed, vspeed, direction, speed, friction, gravity, gravity_direction;
    int sprite_index, mask_index;
    gm_real image_index, image_speed, image_xscale, image_yscale, image_angle, image_alpha;
    int image_blend;
    gm_real depth;
    int visible, persistent;
    gm_real alarm[GM_ALARMS];
    gm_real path_index, path_position, path_positionprevious, path_speed, path_scale, path_orientation, path_endaction;
    gm_real path_xstart, path_ystart;   /* точка прив'язки шляху (path_start), у GML недоступні */
    gm_real timeline_index, timeline_position, timeline_speed;
    /* змінні гри: GM_INST_VAR_COUNT - GM_INST_BUILTIN_COUNT; s == GM_UNSET — не присвоєно */
    GMValue *vars;
    GMArrCell *arrays;
    void *arrtab;               /* хеш-таблиця комірок масивів (runtime.c: arr_cell), коли їх більше 16 */
    unsigned arrn;              /* кількість комірок */
    int solid_idx;              /* позиція у списку твердих (runtime.c: s_solid) або -1 */
    int bb_trig_ok;             /* кеш sin/cos кута для bbox (gm_update_bbox) */
    gm_real bb_angle, bb_sin, bb_cos;
};

#endif
