/*
 * objgrid.c — сітка копії bbox списку за об'єктом для place_meeting (gm_any_collision, runtime.c).
 *
 * R1.9.6 п.5, od4 кадр 3419: scrCollisionLineExt — 711 place_meeting за кадр проти списків нащадків objSolid / objDoorV /
 * objWallSoftH, ≈45 рамок на виклик лінійного перегляду копії. Для списку з ≥ GM_OBG_MIN записів на OBG_QUERIES-му запиті
 * без дійсної сітки будується сітка комірок 1 << OBG_SHIFT (як сітка твердих у runtime.c): кожна дійсна рамка — у комірках
 * свого прямокутника, записи без рамки (неактивні, self, завеликі) — у вільному списку, що переглядається, як раніше.
 * Сітка дійсна лише для свого покоління копії (ObjBoxes.gen у runtime.c: +1 на кожне скидання копії), тож рамки в ній
 * завжди дійсні. Повтор запису в кількох комірках запиту відсіюється без міток: запис перевіряється лише в лівій верхній
 * комірці перетину свого прямокутника комірок з прямокутником комірок запиту (притискання до сітки монотонне, тож ця
 * комірка є в обох прямокутниках). Порядок перевірок інший, ніж у лінійного перегляду, але place_meeting бере булевий
 * результат, а перевірки (рамка, точна маска, лінивий bbox) не мають спостережних побічних дій. GM_SOLID_CHECK
 * (runtime.c, gm_any_collision) звіряє кожен результат з переглядом усіх інстансів.
 *
 * Окремий файл — не з міркувань логіки: код, доданий у runtime.c, змінював рішення GCC про вбудовування в інших функціях
 * (gm_frame, gm_any_collision) і зсував закріплений гарячий код (hot_funcs.txt).
 */
#include "rt.h"
#include "alloc_log.h"
#include "gm_data.h"

#include <stdlib.h>
#include <string.h>

#define OBG_SHIFT 6
#define OBG_SPAN_MAX 32
#define OBG_QUERIES 4

typedef struct {
    unsigned gen;                 /* покоління копії, для якого побудовано */
    int gok, nq;                  /* nq — запити без дійсної сітки від останньої побудови (лише евристика: коли будувати) */
    int gn, gw, gh, grw, grh;     /* gn — кількість записів на момент побудови */
    int nloose, gcells_cap, gitem_cap, gloose_cap;
    int *gstart, *gitem, *gloose;
} ObjGrid;
static ObjGrid *s_g;

static int obg_cx(const ObjGrid *m, int v) { return v < 0 ? 0 : (v >> OBG_SHIFT) >= m->gw ? m->gw - 1 : v >> OBG_SHIFT; }
static int obg_cy(const ObjGrid *m, int v) { return v < 0 ? 0 : (v >> OBG_SHIFT) >= m->gh ? m->gh - 1 : v >> OBG_SHIFT; }

/* Побудова з дійсної копії bx (n записів, lst — список об'єкта). Рамка заповнюється так само, як у лінійному перегляді
 * (лише для живих і не self). 0 — немає пам'яті (лишається лінійний перегляд). */
static int __attribute__((noinline, cold)) obg_build(ObjGrid *m, GMSolidBox *bx, GMInstance **lst, int n, GMInstance *self) {
    int i, cells, total = 0, cx0, cx1, cy0, cy1, x, y;
    m->grw = gm_state.width;
    m->grh = gm_state.height;
    m->gw = (m->grw > 0 ? (m->grw >> OBG_SHIFT) : 0) + 1;
    m->gh = (m->grh > 0 ? (m->grh >> OBG_SHIFT) : 0) + 1;
    cells = m->gw * m->gh;
    if (cells + 1 > m->gcells_cap) {
        int *nb = (int *)realloc(m->gstart, sizeof(int) * (size_t)(cells + 1));
        if (!nb) { gm_alloc_fail("object grid cells", (unsigned long)(cells + 1) * sizeof(int)); return 0; }
        m->gstart = nb;
        m->gcells_cap = cells + 1;
    }
    if (n > m->gloose_cap) {
        int *nb = (int *)realloc(m->gloose, sizeof(int) * (size_t)n);
        if (!nb) { gm_alloc_fail("object grid loose", (unsigned long)n * sizeof(int)); return 0; }
        m->gloose = nb;
        m->gloose_cap = n;
    }
    memset(m->gstart, 0, sizeof(int) * (size_t)(cells + 1));
    m->nloose = 0;
    for (i = 0; i < n; i++) {   /* 1) рамки й кількість на комірку (gstart[c + 1]); gr — запис у сітці */
        GMSolidBox *e = &bx[i];
        e->gr = 0;
        if (!e->ok) {
            GMInstance *t = lst[i];
            if (!t->active || t->inactive || t == self) { m->gloose[m->nloose++] = i; continue; }
            gm_update_bbox(t);
            e->l = t->bbox_left; e->r = t->bbox_right; e->t = t->bbox_top; e->b = t->bbox_bottom;
            e->ok = 1;
        }
        cx0 = obg_cx(m, e->l); cx1 = obg_cx(m, e->r); cy0 = obg_cy(m, e->t); cy1 = obg_cy(m, e->b);
        if (cx1 < cx0 || cy1 < cy0 || (cx1 - cx0 + 1) * (cy1 - cy0 + 1) > OBG_SPAN_MAX) { m->gloose[m->nloose++] = i; continue; }
        e->gr = 1;
        for (y = cy0; y <= cy1; y++)
            for (x = cx0; x <= cx1; x++) m->gstart[y * m->gw + x + 1]++;
        total += (cx1 - cx0 + 1) * (cy1 - cy0 + 1);
    }
    if (total > m->gitem_cap) {
        int *nb = (int *)realloc(m->gitem, sizeof(int) * (size_t)total);
        if (!nb) { gm_alloc_fail("object grid items", (unsigned long)total * sizeof(int)); return 0; }
        m->gitem = nb;
        m->gitem_cap = total;
    }
    for (i = 0; i < cells; i++) m->gstart[i + 1] += m->gstart[i];
    for (i = 0; i < n; i++) {   /* 2) заповнення; gstart[c] тимчасово — позиція запису в комірці c */
        const GMSolidBox *e = &bx[i];
        if (!e->gr) continue;
        cx0 = obg_cx(m, e->l); cx1 = obg_cx(m, e->r); cy0 = obg_cy(m, e->t); cy1 = obg_cy(m, e->b);
        for (y = cy0; y <= cy1; y++)
            for (x = cx0; x <= cx1; x++) m->gitem[m->gstart[y * m->gw + x]++] = i;
    }
    for (i = cells; i > 0; i--) m->gstart[i] = m->gstart[i - 1];   /* повернути початки комірок */
    m->gstart[0] = 0;
    m->gn = n;
    m->gok = 1;
    return 1;
}

int gm_obg_scan(int o, int n, GMInstance *self, GMSolidBox *bx, GMInstance **lst, unsigned gen) {
    ObjGrid *m;
    GMInstance *t;
    int al = self->bbox_left, ar = self->bbox_right, at = self->bbox_top, ab = self->bbox_bottom, i, j, x, y, hit = 0;
    int cx0, cx1, cy0, cy1;
    if (!s_g) {
        s_g = (ObjGrid *)calloc((size_t)gm_object_count, sizeof(ObjGrid));
        if (!s_g) { gm_alloc_fail("object grids", (unsigned long)gm_object_count * sizeof(ObjGrid)); return -1; }
    }
    m = &s_g[o];
    if (!m->gok || m->gen != gen || m->gn != n || m->grw != gm_state.width || m->grh != gm_state.height) {
        m->gok = 0;
        if (++m->nq < OBG_QUERIES || !obg_build(m, bx, lst, n, self)) return -1;
        m->gen = gen;
        m->nq = 0;
    }
    cx0 = obg_cx(m, al); cx1 = obg_cx(m, ar); cy0 = obg_cy(m, at); cy1 = obg_cy(m, ab);
    for (j = 0; j < m->nloose && !hit; j++) {   /* вільний список — тілом лінійного перегляду */
        GMSolidBox *e = &bx[i = m->gloose[j]];
        if (!e->ok) {
            t = lst[i];
            if (!t->active || t->inactive || t == self) continue;
            gm_update_bbox(t);
            e->l = t->bbox_left; e->r = t->bbox_right; e->t = t->bbox_top; e->b = t->bbox_bottom;
            e->ok = 1;
        }
        if (ar < e->l || e->r < al || ab < e->t || e->b < at) continue;
        t = lst[i];
        if (t == self || !t->active || t->inactive) continue;
        if (collision_precise(self, t)) hit = 1;
    }
    for (y = cy0; y <= cy1 && !hit; y++)
        for (x = cx0; x <= cx1 && !hit; x++) {
            int c = y * m->gw + x, end = m->gstart[c + 1];
            for (j = m->gstart[c]; j < end; j++) {
                const GMSolidBox *e = &bx[i = m->gitem[j]];
                if (ar < e->l || e->r < al || ab < e->t || e->b < at) continue;
                {   /* повтор: лише в лівій верхній комірці перетину */
                    int ex = obg_cx(m, e->l), ey = obg_cy(m, e->t);
                    if (x != (ex > cx0 ? ex : cx0) || y != (ey > cy0 ? ey : cy0)) continue;
                }
                t = lst[i];
                if (t == self || !t->active || t->inactive) continue;
                if (collision_precise(self, t)) { hit = 1; break; }
            }
        }
    return hit;
}
