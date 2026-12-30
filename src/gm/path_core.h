/*
 * path_core.h — шляхи (path_*) і сітка пошуку шляху (mp_grid_*) раннера GM 7.0 без залежності від даних гри
 * (тестується окремо: tools/gmlc/tests/test_paths.py). Семантика — docs/GM7_RUNNER.md, розділи 4 і 7
 * (реверс HotlineMiami_Original.exe); інтеграція з інстансами — paths.c.
 */
#ifndef GM_PATH_CORE_H
#define GM_PATH_CORE_H

#include "gm.h"

typedef struct { gm_real x, y, speed; } GMPathPoint;
typedef struct { GMPathPoint p; gm_real dist; } GMPathNode;   /* вузол керування: точка + відстань від початку */

typedef struct {
    GMPathPoint *pts;
    int npts, cap_pts;
    GMPathNode *nodes;
    int nnodes, cap_nodes;
    int kind;        /* 0 — прямі відрізки, 1 — крива */
    int closed;
    int precision;   /* 0…8 */
    gm_real length;
} GMPath;

/* --- таблиця шляхів: перші slots номерів — ресурси гри (у HM — 1 порожній слот), далі path_add --- */
void gm_paths_init(int slots);
int gm_path_add(void);                       /* номер нового шляху (лічильник до збільшення) */
GMPath *gm_path_get(int id);                 /* 0 — не існує */
unsigned long gm_path_mem(int *count);       /* R1.9.3: байти всіх живих шляхів, *count — їх кількість */
int gm_path_count(void);                     /* скільки номерів зайнято (налагодження) */

void gm_path_set_kind(GMPath *p, int kind);          /* поза 0…1 → 0 */
void gm_path_set_closed(GMPath *p, int closed);
void gm_path_set_precision(GMPath *p, int prec);     /* обмеження 0…8 */
void gm_path_clear(GMPath *p);
void gm_path_add_point(GMPath *p, gm_real x, gm_real y, gm_real speed);
void gm_path_reverse(GMPath *p);
GMPathPoint gm_path_point_at(const GMPath *p, gm_real pos);   /* 0 — початок, 1 — кінець */

/* --- рух інстанса за шляхом (крок раннера 0x4ada80) --- */
typedef struct {
    int index;                 /* path_index */
    gm_real position, speed, scale, orientation;
    int endaction;
    gm_real xstart, ystart;    /* path_xstart / path_ystart (у GML недоступні) */
} GMPathMotion;
/* Крок шляху. 0 — шлях не рухає інстанс (нема шляху, довжина 0, path_speed = 0); інакше біт 1 — нова позиція
 * в *nx, *ny, біт 2 — кінець шляху (подія End of Path). Поля m змінюються, як у раннері. */
#define GM_PATH_MOVED 1
#define GM_PATH_END 2
int gm_path_motion_step(GMPathMotion *m, gm_real *nx, gm_real *ny);

/* --- сітка mp_grid --- */
typedef struct {
    int left, top, cellwidth, cellheight, hcells, vcells;
    int *cells;               /* [x * vcells + y]: −1 зайнято, 0 вільно, > 0 — службове під час пошуку */
} GMGrid;

int gm_grid_create(int left, int top, int hcells, int vcells, int cellwidth, int cellheight);   /* −1 — немає пам'яті */
GMGrid *gm_grid_get(int id);
void gm_grids_drop(void);   /* game_restart: звільнити комірки втрачених сіток (оголошено і в rt.h) */
unsigned long gm_grid_mem(int *count);   /* R1.9.3: байти всіх живих сіток, *count — їх кількість */
/* Позначити комірки, які покриває bbox інстанса (bbox_* — цілі, включно). prec = 0 — усі комірки діапазону;
 * prec = 1 — лише ті, де hit(ud, x1, y1, x2, y2) для прямокутника комірки дає 1 (вже зайняті не перевіряються). */
void gm_grid_add_bbox(GMGrid *g, int bbox_left, int bbox_top, int bbox_right, int bbox_bottom, int prec,
                      int (*hit)(void *ud, int x1, int y1, int x2, int y2), void *ud);
/* mp_grid_path: 1 — шлях знайдено й записано в p; 0 — p не змінено. Координати — уже округлені. */
int gm_grid_path(GMGrid *g, GMPath *p, int xstart, int ystart, int xgoal, int ygoal, int allowdiag);

/* помилка «крива з точками» (kind = 1): у HM недосяжна — див. path_core.c */
extern void (*gm_path_error_hook)(const char *msg);

#endif
