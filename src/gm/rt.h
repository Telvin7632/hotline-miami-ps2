/*
 * rt.h — внутрішній інтерфейс рантайму GM7 (інстанси, події, кімнати, колізії).
 * Семантика звірена з OpenGMK (gm8emulator): game.rs (frame, load_room, check_collision),
 * events.rs, movement.rs, instance.rs, instancelist.rs, gml/rand.rs.
 */
#ifndef GM_RT_H
#define GM_RT_H

#include "gm.h"
#include "gm_data.h"
#include "gm_ids.h"

#define GM_SELF (-1)
#define GM_OTHER (-2)
#define GM_ALL (-3)
#define GM_NOONE (-4)
#define GM_GLOBAL (-5)

enum { GM_EV_CREATE, GM_EV_DESTROY, GM_EV_ALARM, GM_EV_STEP, GM_EV_COLLISION, GM_EV_KEYBOARD,
       GM_EV_MOUSE, GM_EV_OTHER, GM_EV_DRAW, GM_EV_KEYPRESS, GM_EV_KEYRELEASE, GM_EV_TYPES };

#include "gm_inst.h"   /* struct GMInstance (спільна з gm_inst_inl.h — швидке читання полів у згенерованому коді) */

extern const char GM_UNSET_MARK[];
#define GM_IS_UNSET(v) ((v).s == GM_UNSET_MARK)

/* --- стан гри --- */
typedef struct {
    int room;                   /* поточна кімната */
    int pending_room;           /* -1 — немає; -2 — game_end; -3 — game_restart */
    int game_start;
    int last_instance_id;
    unsigned int rand_seed;
    int views_enabled;
    GMViewDef views[8];
    gm_real view_angle[8];
    GMRoomBgDef backgrounds[8];
    int background_color, background_showcolor;
    int width, height, speed, persistent;
    long frame;
    int errors;
    /* кадр показується: Draw виконано й зміни кімнати (game_end / game_restart) не запитано до кінця кадру —
     * OpenGMK game.rs frame(): present лише при scene_change.is_none(). Інакше платформа не перемикає буфер
     * (у HM: останній кадр затемнення меню з room=nextlevel у Draw — меню без затемнення на екран не потрапляє) */
    int presented;
    /* screen_refresh у Draw автоматичного кадру (objDizzy — останній за глибиною): показ у кінці кадру (R1.8.7) */
    int refresh_pending;
} GMState;
extern GMState gm_state;

/* --- ітерація інстансів (лічильник фіксується на старті, як у GM8) --- */
#define GM_ITER_MAXD 48             /* об'єкт + нащадки при злитті; більше — повний перегляд, як раніше */
typedef struct {
    int pos, count, kind, object;
    int nd;                         /* kind 2: кількість списків (об'єкт і нащадки) */
    short dobj[GM_ITER_MAXD];
    int dpos[GM_ITER_MAXD], dcnt[GM_ITER_MAXD];
} GMIter;
void gm_iter_draw(GMIter *it);                   /* у порядку малювання */
void gm_iter_object(GMIter *it, int object);     /* точний об'єкт, порядок списків за об'єктом (runtime.c: cleanup_reorder) */
void gm_iter_identity(GMIter *it, int object);   /* об'єкт і нащадки, той самий порядок */
GMInstance *gm_iter_next(GMIter *it);

/* --- інстанси --- */
GMInstance *gm_instance_create(gm_real x, gm_real y, int object);   /* з подією Create */
GMInstance *gm_instance_by_id(int id);
void gm_instance_destroy(GMInstance *inst);                        /* Destroy + позначка */
/* Налагодження (hm_headless --obj-log): instance_create (created = 1, до Create) і instance_destroy (0, до Destroy) */
extern void (*gm_inst_log_hook)(int created, const GMInstance *in);
int gm_instance_count_total(void);
void gm_deactivate_all(GMInstance *except);
void gm_activate_all(void);
void gm_deactivate_object(int object, GMInstance *except, int on);
GMInstance *gm_instance_nth(int n);   /* у порядку малювання, лише активні */
int gm_object_is_a(int object, int ancestor);

/* --- події --- */
void gm_run_instance_event(int type, int sub, GMInstance *inst, GMInstance *other);
void gm_run_object_event(int type, int sub);
void gm_event_perform(GMCtx *ctx, int type, int sub);
void gm_event_inherited(GMCtx *ctx);

/* --- профіль подій (налагодження): платформа задає годинник тактів; 0 — вимкнено.
 * Ексклюзивні такти на (власник події, тип, підтип) + фази кадру; звіт — ASCII (журнал PS2). --- */
extern unsigned (*gm_prof_clock)(void);
/* Налагодження: виклик gm_ev_focus_hook(1 / 0) на вході / виході події (gm_ev_focus_owner, gm_ev_focus_type) —
 * напр. семплювальний профіль EE лише всередині однієї події (PS2 --sample-ev). Без гачка — нічого. */
extern void (*gm_ev_focus_hook)(int on);
extern int gm_ev_focus_owner, gm_ev_focus_type;
/* перед кожною подією (якщо задано): платформа може виконати відкладену роботу — PS2: відправити кінець кадру,
 * щойно GS вільний (plat_gs_poll, R1.9.1 (б)). Семантики GML не змінює. */
extern void (*gm_poll_hook)(void);
void gm_prof_report(long frame, unsigned frames, unsigned (*cyc_to_us)(unsigned), int top);

/* --- колізії --- */
void gm_update_bbox(GMInstance *inst);
int gm_check_collision(GMInstance *a, GMInstance *b);
int gm_check_collision_point(GMInstance *a, gm_real x, gm_real y, int precise);
GMInstance *gm_collision_solid(GMInstance *inst);   /* будь-який твердий (лише для булевого результату) */
/* Копія bbox твердих інстансів, паралельна списку твердих (runtime.c: s_solid, gm_collision_solid): цикл place_free
 * читає суцільний масив, а не ~140 розкиданих структур (на EE — промах кешу на кожен інстанс; rmPoliceHQFloor3,
 * зір ворогів: 57 % зразків gm_collision_solid — на читанні t->active). ok = 0 — копія не дійсна: її скидає кожне
 * bbox_stale = 1 (лише через gm_bbox_dirty), а bbox змінюється тільки в gm_update_bbox при bbox_stale. */
/* A/B оптимізацій рантайму тим самим ELF (PS2 DEBUG=1: --opt-off, ті самі біти, що й plat_gs_opt_off):
 * 64 — place_free колишнім циклом по інстансах (без копії bbox); 128 — точні маски без повороту й масштабу
 * колишнім циклом float замість цілого й змішаного (collision_precise); 256 — with <об'єкт> без кешу списку
 * (gm_with_begin); 512 — place_meeting без копії bbox списків за об'єктом (gm_any_collision); 1024 — gm_update_bbox без
 * пам'яті останнього результату; 2048 — place_free лінійним переглядом копій замість сітки твердих (gm_collision_solid);
 * 4096 — with <ціль> solid = <стала> через gm_with_begin / gm_with_next / gm_iset (gm_with_set_solid); 16777216 — подія
 * Draw пошуком find_event без кешу на об'єкт; 33554432 — колізії повним переглядом цілей (run_collisions);
 * 67108864 — прибирання знищених (cleanup_deleted) щокадру, навіть коли ніхто не вимикався. Поведінку гри не змінює.
 * Сітка копій (objgrid.c) власного біта не має (вільних немає, 1073741824 — платформа): розклад закріплено (R1.9.2), тож
 * A/B — двома ELF. */
void gm_screen_shot_drop(void);   /* game_restart: знімок екрана й поверхня паузи (draw.c) */
void gm_dyn_sprites_drop(void);   /* Restart у меню паузи: спрайти, створені під час гри (draw.c) */
void gm_grids_drop(void);         /* game_restart: комірки втрачених сіток mp_grid (path_core.c) */
extern int gm_surf_fx[4];   /* draw.c: hm_surf_fx (D-93) */
extern int gm_pause_surf_max;
extern gm_real gm_rect_fill_eps;  /* розширення цілого краю зафарбованого прямокутника (draw.c); GS — 1/16 */
extern unsigned gm_rt_opt_off;
/* on — копія solid, gr — запис у сітці твердих (лише для gm_sbox; runtime.c: grid_build) */
typedef struct { int l, r, t, b; unsigned char ok, on, gr, pad; } GMSolidBox;
void gm_solid_loosen(int k);
extern GMSolidBox *gm_sbox;
/* gm_odirty[об'єкт] = 1 — у списку об'єкта (s_obj) є інстанс, чий bbox застарів: копія bbox цього списку для
 * place_meeting (runtime.c: obj_boxes) скидається цілком перед наступним використанням. */
extern unsigned char *gm_odirty;
static inline void gm_bbox_dirty(GMInstance *in) {
    in->bbox_stale = 1;
    if (in->solid_idx >= 0) {
        GMSolidBox *e = &gm_sbox[in->solid_idx];
        e->ok = 0;
        if (e->gr) gm_solid_loosen(in->solid_idx);   /* копія в сітці застаріла — у вільний список */
    }
    if (gm_odirty && (unsigned)in->object < (unsigned)gm_object_count) gm_odirty[in->object] = 1;
}
GMInstance *gm_collision_any(GMInstance *inst);
GMInstance *gm_find_instance_with(GMCtx *ctx, int object, int (*pred)(GMInstance *, void *), void *ud);
void gm_mem_stat(int *ninst, long *ncells, long *nset);   /* налагодження: інстанси й комірки масивів кімнати */
unsigned gm_state_hash(void);   /* налагодження: хеш повного стану гри */
int gm_any_instance_with(int object, int (*pred)(GMInstance *, void *), void *ud);   /* порядок не важливий */
int gm_any_collision(GMInstance *self, int object);   /* place_meeting: будь-який інстанс object, що перетинає self */
int collision_precise(GMInstance *a, GMInstance *b);   /* точна перевірка пари з уже перетнутими bbox (runtime.c) */
/* Сітка копії bbox списку за об'єктом (objgrid.c) для списків з ≥ GM_OBG_MIN записів: 1 / 0 — результат перегляду копії
 * bx (n записів списку lst об'єкта o, покоління gen), -1 — сітки немає (лінійний перегляд у gm_any_collision). */
/* Поріг 24 (R1.9.2, консоль на закріпленому розкладі): у rmHouse4Right усі запити — до списків з 16–23 записів (≈ 18), і
 * перегляд сітки там дорожчий за лінійний (+73 мкс у середньому, +0.46 мс у вікні 960 з порогом 16); метро (24–63) і
 * більшість od4 — вище порогу. */
#define GM_OBG_MIN 24
int gm_obg_scan(int o, int n, GMInstance *self, GMSolidBox *bx, GMInstance **lst, unsigned gen);
int gm_check_collision_rect(GMInstance *a, int x1, int y1, int x2, int y2, int precise);
int gm_check_collision_line(GMInstance *a, gm_real x1, gm_real y1, gm_real x2, gm_real y2, int precise);

/* --- рух --- */
void gm_set_speed(GMInstance *i, gm_real s);
void gm_set_direction(GMInstance *i, gm_real d);
void gm_set_hspeed(GMInstance *i, gm_real h);
void gm_set_vspeed(GMInstance *i, gm_real v);
void gm_set_hvspeed(GMInstance *i, gm_real h, gm_real v);

/* --- шляхи (paths.c, path_core.c) --- */
void gm_paths_reset(void);           /* таблиця шляхів: слоти ресурсів гри (gm_path_slots) */
int gm_path_step(GMInstance *in);    /* крок шляху в циклі руху; 1 — подія End of Path */

/* --- випадкові числа (LCG GM8) --- */
gm_real gm_random(gm_real bound);
int gm_irandom(int bound);

/* --- кадр і кімнати --- */
void gm_init(void);
void gm_set_updated_mode(void);   /* global.hm_updated = розкладка PS (накладки Updated, D-73) */
extern int gm_x_rules;            /* × у розкладці PS: окреме натискання на удар добивання, вікно в rmHotelSuite (padmap.c); 0 — запис до версії 4 */
extern int gm_pause_restart;      /* пункт Restart у меню паузи, розкладка PS (runtime.c); 0 — запис до версії 5 */
extern int gm_analog_move;        /* рух від нахилу в розкладці PS (padmap.c); 0 — відтворення запису версії 1 */
void gm_frame(void);
void gm_goto_room(int room);
const GMRoomDef *gm_room_def(int room);         /* опис кімнати: рівень порту, якщо він змінений (D-98), інакше — exe */
void gm_room_set_persistent(int room, int on);   /* room_set_persistent: прапорець кімнати-ресурсу */
void gm_game_save(const char *name);             /* знімок стану в VFS (R1.8.6) */
void gm_game_load(const char *name);             /* відкладено до кінця кадру */
unsigned long gm_stored_rooms_bytes(int *count); /* пам'ять збережених persistent-кімнат */
unsigned long gm_last_save_bytes(void);          /* розмір останнього знімка game_save */
int gm_debug_gset(const char *spec);   /* налагодження: «ім'я=значення» → global (див. runtime.c) */

/* --- малювання (draw.c; примітиви — gm_platform.h) --- */
int gm_draw_frame(void);
unsigned gm_draw_tile_order_hash(void);   /* порядок малювання плиток кімнати (журнал) */   /* 1 — кадр намальовано (автоматичне малювання) */
void gm_draw_room_start(void);
int gm_dyn_sprite_exists(int s);                             /* динамічний спрайт (D-65) */
int gm_dyn_sprite_size(int s, int *w, int *h);
int gm_draw_tile_count(void);                                  /* стан плиток для збереження кімнати */
void gm_draw_tile_flags_get(unsigned char *f);
void gm_draw_tile_flags_set(const unsigned char *f, int n);
int gm_draw_view_current(void);
int gm_has_draw_event(int object);
void gm_draw_sort_instances(void);
void gm_draw_sprite_ext(int spr, int frame, gm_real x, gm_real y, gm_real xs, gm_real ys, gm_real angle,
                        unsigned color, gm_real alpha);

int gm_global_is_set(int var);

/* --- геймпад (емуляція GMXInput, external.c) — заповнює платформа щокадру: gmpad.h --- */
#include "gmpad.h"
extern GMPad gm_pad;
extern int gm_pad_layout;
void gm_padmap_init(void);                         /* після завантаження таблиць гри */
void gm_padmap_reset_latch(void);                  /* game_restart / game_load: засувка × розмови */
void gm_padmap_enter(GMScriptFn fn, GMInstance *self, int *saved);   /* gm_call_script: вхід у скрипт; saved — 3 int */
void gm_padmap_leave(GMScriptFn fn, const int *saved);
const GMPad *gm_padmap_virtual(void);              /* стан геймпада, який бачить код гри зараз */
extern void (*gm_music_hook)(const char *op, const char *file, int id);
/* --- звук (R7; sound.c, external.c) — команди платформі. Ефекти: id — індекс ресурсу. Музика (bgm.dll): id — номер пісні, file — шлях,
 * як його дала гра; val — для MUSIC_PLAY цикл (0 / 1), для MUSIC_VOL гучність 0…100 (cVolume BASS, лінійна). --- */
enum { GM_AUDIO_PLAY = 1, GM_AUDIO_LOOP, GM_AUDIO_STOP, GM_AUDIO_MUSIC_PLAY, GM_AUDIO_MUSIC_STOP, GM_AUDIO_MUSIC_PAUSE, GM_AUDIO_MUSIC_RESUME,
       GM_AUDIO_MUSIC_VOL, GM_AUDIO_MONO /* val: 1 — моно */ };
extern void (*gm_audio_hook)(int op, int id, int val, const char *file);
extern int gm_look_crop[2];        /* обрізані екраном ширина й висота для огляду: -1 — питати платформу, >= 0 — із запису (draw.c: hm_look_x) */
int gm_look_crop_now(int axis);
#define GM_LOOK_SIDE 5             /* огляд убік за обрізаного екрана: половина видимого + стільки пікселів (D-87) */
#define GM_LOOK_SIDE_OLD (-1)
extern int gm_look_side;
extern int gm_exposed;             /* 0 — запис вводу до версії 13: рівня EXPOSED у виборі немає (vfs.c, D-95) */
extern int gm_upd_logo;            /* 1 — після Devolver заставка Abstraction Games (draw.c, D-94); відтворення — за рядком L запису */
extern int gm_upd_lockhold;        /* 0 — запис вводу до версії 12: стік перемикає ціль і з затиснутим L2 (padmap.c) */
extern int gm_upd_rest;            /* 0 — запис вводу до версії 15: без решти Updated — досягнень, правок рівнів, Рассела (padmap.c) */
extern int gm_ach_menu;            /* 0 — запис вводу до версії 16: досягнення — список в OPTIONS, а не свій екран (achieve.c, D-97) */
extern int gm_rec_ver;             /* версія запису вводу, що відтворюється; жива гра — GM_REC_LIVE (padmap.c, hm_rec) */
#define GM_REC_LIVE 1000
/* Семантика раннера GM 7.0 там, де рантайм ішов за OpenGMK (GM8): порядок списків інстансів, пари колізій, «fudge» 0.0001
 * (docs/GM7_RUNNER.md, розділ 13). Записи вводу до версії 19 відтворюються з колишньою. */
#define GM_RUN7 (gm_rec_ver >= 19)
int gm_hsv(int h, int s, int v);  /* make_color_hsv раннера (hsv.c) */
extern int gm_upd_clear;           /* 0 — запис вводу до версії 11: «STAGE CLEAR» чекає на тих, хто повзе (padmap.c) */
extern int gm_upd_aim;             /* 0 — запис вводу до версії 8: огляд і захоплення цілі — як в exe (padmap.c) */
extern int gm_upd_menu;            /* 0 — запис вводу до версії 10: меню — як тоді (sound.c, D-89) */
/* Роздільність екрана в меню (D-90; sound.c). item: -1 — не задано, 0 — пункту немає (ПК, запис без рядків C), 1 — є (PS2, hm_gssim, запис із
 * рядками C); gm_screen: 0 — 480i, 1 — 240p — чого хоче гра; платформа звіряє його зі своїм режимом у кінці кадру (plat_gs_screen_sync). */
extern int gm_screen_item, gm_screen;
/* Memory Card на екрані (D-96; card.c, card.h): gm_card — карти платформи (0 — немає); gm_card_item — пункт OPTIONS: 1 / 0, −1 — ще не вирішено */
extern const struct GMCardOps *gm_card;
extern int gm_card_item;
extern int (*gm_card_rec)(int v);   /* відповіді екрана карт у записі вводу (input_record.c) */
/* Досягнення (D-97; achieve.c) */
void gm_ach_overlay(void);         /* повідомлення поверх готового кадру */
void gm_ach_saving(void);          /* гра записала свій файл — разом із ним і лічильники */
void gm_ach_reload(void);          /* файли збереження замінено іншими (вибір карти) */
/* Маска Рассела (D-99; cowmask.c) */
extern int gm_cow_on;              /* 1 — кадр малюється в чорно-білому режимі */
void gm_cow_frame(void);           /* перед кадром: чи не змінився режим */
void gm_cow_pixels(int kind, int spr, unsigned *px, unsigned long n);   /* платформа: щойно розпакована текстура */
unsigned gm_cow_tint(int spr, unsigned color);
unsigned gm_cow_tile(unsigned c, int invert);
void gm_draw_floor(int x, int y, int w, int h, unsigned *color, unsigned *cow);
void gm_draw_tiles_cow(void);      /* draw.c: плитки беруть сірі копії фонів або звичайні */
void gm_card_overlay(void);        /* значок і повідомлення поверх готового кадру; лише з gm_card */
void gm_draw_over(int on);         /* draw.c: запам'ятати стан малювання (1 — ще й view стандартного розміру на весь екран); 0 — усе, як було */
extern int (*gm_hud_crop)(int m[4]);
extern int gm_menu_mono;           /* 0 — запис вводу до версії 7: у меню гучності ще два пункти (sound.c) */
extern int gm_sound_timing;        /* 0 — запис вводу до версії 6: sound_isplaying завжди 0 (sound.c) */
extern void (*gm_rumble_hook)(int ctrl, gm_real left, gm_real right);
/* screen_refresh / sleep (R1.8.7, docs/GM7_RUNNER.md, розділ 10). gm_present_hook — показ заднього буфера поза
 * автоматичним кадром (так само, як у кінці кадру; вміст буфера зберігається — D3DSWAPEFFECT_COPY раннера);
 * gm_sleep_hook — очікування в мкс. NULL — нічого (headless без реального часу). Лічильники — для знімків і тестів:
 * gm_refresh_count — показів через gm_present_hook (screen_refresh поза кадром), gm_sleep_us_total — сума sleep. */
extern void (*gm_present_hook)(void);
/* Зерно генератора на старті гри (gm_init). Раннер — System.Randomize від таймера; 0 — інструменти (R1.8.8) */
/* Розподіл пам'яті під таблиці рантайму: NULL — повідомлення й завершення (раніше — розіменування NULL; аудит 2026-12-16,
 * P1.4.9). gm_xrealloc(0, n, …) = malloc. */
void *gm_xrealloc(void *p, size_t n, const char *what);
void *gm_xcalloc(size_t n, size_t sz, const char *what);
extern unsigned gm_init_seed;
/* game_restart: нове зерно, як раннер (старт гри 0x5405dc → System.Randomize, docs/GM7_RUNNER.md). Платформа задає
 * джерело (таймер; інструменти — те саме фіксоване зерно; запис/відтворення — input_record.c); 0 — gm_init_seed.
 * gm_reseed_on_restart = 0 — записи вводу версії < 3 (зроблені до перезасівання) відтворюються як записано. */
extern unsigned (*gm_restart_seed_fn)(void);
extern int gm_reseed_on_restart;
extern void (*gm_sleep_hook)(long us);
extern long gm_refresh_count;
extern unsigned long gm_sleep_us_total;

/* --- віртуальна файлова система (vfs.c) --- */
void gm_vfs_put(const char *name, const char *data, unsigned long size);
int gm_vfs_take(const char *name, char *data, unsigned long size, unsigned long cap);
const char *gm_vfs_get(const char *name, unsigned long *size);
void gm_vfs_drop(const char *name);
extern void (*gm_vfs_persist_hook)(const char *name, const char *data, unsigned long size, int deleted);

/* --- математика --- */
void gm_ds_keep_strings(void);     /* builtins.c */
extern int gm_str_gc_stress;       /* налагодження: збирати рядки щокадру */
extern unsigned long gm_str_gc_runs;
gm_real gm_round(gm_real r);       /* банківське округлення */
/* (int)gm_round(r) — лише цілими операціями над бітами float (R1.9.2: rmHouse3Basement, gm_round 7.2 % EE — ≈ 7 тис.
 * викликів на кадр з INT() / COL() вбудованих функцій і merge_color; на EE кожне порівняння FPU перед розгалуженням —
 * затримка). Той самий результат, що (int)gm_round(r): для |r| ≥ 1 d = r − floor(r) у gm_round точне (лема
 * Стербенца, за будь-якого округлення FPU — і EE, і IEEE), тож банківське округлення модуля за бітами мантиси дає те
 * саме ціле; |r| < 0.5 (зокрема ±0, денормалізовані — EE їх обнуляє) → 0; |r| ≥ 2^30, inf, NaN — колишнім шляхом.
 * Перевірка: tools/gmlc/tests/test_round_exact.py (усі float з |r| < 2^30), PS2 DEBUG=1 — round_selftest на EE. */
static inline int gm_round_int(gm_real r) {
#ifdef GM_REAL_DOUBLE
    return (int)gm_round(r);
#else
    union { gm_real f; unsigned u; } b;
    unsigned e, m, ip;
    b.f = r;
    e = (b.u >> 23) & 0xFFu;
    if (e < 126u) return 0;
    if (e >= 157u) return (int)gm_round(r);
    m = (b.u & 0x7FFFFFu) | 0x800000u;
    if (e >= 150u) ip = m << (e - 150u);
    else {
        unsigned sh = 150u - e, fr = m & ((1u << sh) - 1u), half = 1u << (sh - 1u);
        ip = m >> sh;
        ip += (fr > half) | ((fr == half) & ip & 1u);
    }
    return (b.u >> 31) ? -(int)ip : (int)ip;
#endif
}
gm_real gm_deg2rad(gm_real d);
gm_real gm_deg2rad_dir(gm_real d);   /* lengthdir_x / _y: fmod(d, 360), далі радіани (раннер — d·π/180 у 80 бітах, без fmod) */
gm_real gm_dir_cos(gm_real d);       /* cos(gm_deg2rad_dir(d)) з таблицею на 256 кутів (R1.9.2) */
gm_real gm_dir_sin(gm_real d);       /* sin(gm_deg2rad_dir(d)) з пам'яттю двох останніх d (R1.9.6 п.5) */
gm_real gm_point_direction(gm_real x1, gm_real y1, gm_real x2, gm_real y2);
const char *gm_value_to_string(GMValue v);
gm_real gm_u64_to_real(unsigned long long u);   /* без double-хелперів libgcc на EE */
long long gm_real_to_i64(gm_real r);

/* --- діагностика --- */
void gm_unimplemented(const char *name, int *seen);
extern int gm_log_unimplemented;

#endif
