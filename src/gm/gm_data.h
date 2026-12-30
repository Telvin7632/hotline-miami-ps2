/* gm_data.h — типи таблиць даних гри, які генерує tools/gmlc/pack_data.py (build/game/gm_data.c). */
#ifndef GM_DATA_H
#define GM_DATA_H

#include "gm.h"

typedef struct {
    const char *name;
    short sprite, mask, parent;
    int depth;
    unsigned char solid, visible, persistent;
} GMObjectDef;

/* Маска колізії: один прямокутник bbox на спрайт (GM7, без «separate masks»);
 * для precise — біти пікселів з alpha>0 у межах bbox, по кадру підряд (рядки зверху вниз, біт 0 — лівий). */
typedef struct {
    const char *name;
    short width, height, xorig, yorig;
    short bbox_left, bbox_right, bbox_top, bbox_bottom;
    unsigned char precise;
    short frames;
    int mask_offset;   /* зсув у gm_masks (байти) або -1 */
} GMSpriteDef;

typedef struct {
    int x, y, object, id;
    GMScriptFn creation_code;
} GMRoomInstDef;

/* 24 Б замість 36: координати й розміри тайлів у даних гри вміщуються в 16 біт (x −80…1456, y −16…810,
 * розміри 8…16, перевіряє pack_data.py); depth (до 1 000 000) і id (від 10 000 000) — 32 біти. */
typedef struct {
    int depth, id;
    short x, y, background, tile_x, tile_y, width, height;
} GMTileDef;

typedef struct {
    int visible, xview, yview, wview, hview, xport, yport, wport, hport;
    int hborder, vborder, hspeed, vspeed, follow;
} GMViewDef;

typedef struct {
    int visible, foreground, background, x, y, htiled, vtiled, hspeed, vspeed, stretch;
} GMRoomBgDef;

typedef struct {
    const char *name;
    int width, height, speed, persistent, color, draw_color;
    GMScriptFn creation_code;
    int views_enabled;
    GMViewDef views[8];
    GMRoomBgDef backgrounds[8];
    const GMRoomInstDef *instances;
    int instance_count;
    const GMTileDef *tiles;
    int tile_count;
} GMRoomDef;

typedef struct {
    const char *name;
    int width, height;
} GMBackgroundDef;

/* Гліф: x, y, w, h у текстурі; [4] — крок курсора; [5] — зсув малювання від курсора */
typedef struct {
    const char *name;
    int size, bold, italic, first, last, tex_w, tex_h;
    const short (*glyphs)[6];
} GMFontDef;

/* таблиці, які читає кожен кадр: на PS2 — окремі секції із закріпленою фазою щодо D-кешу (layout_pins.txt: tab1, tab2) */
#define HM_TAB(n) __attribute__((section(".rodata.hm_tab" #n)))

extern const GMBackgroundDef gm_backgrounds[];
extern const GMFontDef gm_fonts[];
extern const GMObjectDef gm_objects[];
extern const int gm_object_count;
extern const GMSpriteDef gm_sprites[];
extern const int gm_sprite_count;
extern const GMRoomDef gm_rooms[];
extern const int gm_room_count;
extern const int gm_room_order[];
extern const int gm_room_order_count;
extern const int gm_last_instance_id;
/* рівні, змінені в порту (D-98): кімната gm_rooms_upd_index[k] → gm_rooms_upd[k]; їхні нові інстанси мають номери після останнього в exe */
extern const GMRoomDef gm_rooms_upd[];
extern const short gm_rooms_upd_index[];
extern const int gm_rooms_upd_count, gm_last_instance_id_upd;
extern const char *const gm_sound_names[];
extern const int gm_sound_count;
extern const char *const gm_background_names[];
extern const int gm_background_count;
extern const char *const gm_font_names[];
extern const int gm_font_count;
extern const int gm_path_slots;   /* слоти ресурсів-шляхів (у HM — 1, порожній): перший path_add дає цей номер */

/* Маски завантажуються платформою (PC: build/game/masks.bin; PS2 — R1.7). */
extern const unsigned char *gm_masks;
extern const unsigned char *gm_masks_z;   /* masks_z.bin (стиснуті по спрайту); використовується, якщо gm_masks == 0 */

#endif
