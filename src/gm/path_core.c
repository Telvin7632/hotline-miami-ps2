/*
 * path_core.c — шляхи й сітка mp_grid за раннером GM 7.0 (docs/GM7_RUNNER.md, розділи 4 і 7). Адреси функцій
 * раннера — у коментарях; код раннера не копіюється, лише алгоритм.
 */
#include "path_core.h"
#include "alloc_log.h"
#include "hm_tail.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef GM_REAL_DOUBLE
#define R_SIN sin
#define R_COS cos
#define R_SQRT sqrt
#define R_FABS fabs
#define PI_R 3.14159265358979323846
#else
#define R_SIN sinf
#define R_COS cosf
#define R_SQRT sqrtf
#define R_FABS fabsf
#define PI_R 3.14159265358979323846f
#endif

void (*gm_path_error_hook)(const char *msg);

static void path_error(const char *msg) {
    if (gm_path_error_hook) gm_path_error_hook(msg);
}
static void path_oom(const char *msg, unsigned long bytes) {   /* R1.9.3: спільний журнал відмов + помилка шляху */
    gm_alloc_fail(msg, bytes);
    path_error(msg);
}

/* ---------------------------------------------------------------------- */
/* Таблиця шляхів (0x4abeec path_add, 0x4abde4 існування, 0x4abed0 доступ)  */
/* ---------------------------------------------------------------------- */
static GMPath **s_paths;
static int s_npaths, s_cap_paths;

void gm_paths_init(int slots) {
    int k;
    for (k = 0; k < s_npaths; k++)
        if (s_paths[k]) { free(s_paths[k]->pts); free(s_paths[k]->nodes); free(s_paths[k]); }
    free(s_paths);
    s_paths = 0;
    s_npaths = s_cap_paths = 0;
    if (slots > 0) {
        s_paths = (GMPath **)calloc((size_t)slots, sizeof(*s_paths));   /* ресурси гри: у HM порожні */
        if (s_paths) s_npaths = s_cap_paths = slots;
        else gm_alloc_fail("path table", (unsigned long)slots * sizeof(*s_paths));
    }
}

/* Конструктор шляху раннера (0x4aafc0): kind = 0, closed = 1, precision = 4, точок немає.
 * Номер — лічильник шляхів до збільшення, тобто після slots ресурсів гри (у HM перший path_add дає 1). */
int gm_path_add(void) {
    GMPath *p;
    if (s_npaths == s_cap_paths) {
        int cap = s_cap_paths ? s_cap_paths * 2 : 64;
        GMPath **n = (GMPath **)realloc(s_paths, sizeof(*n) * (size_t)cap);
        if (!n) { path_oom("path_add: out of memory", (unsigned long)cap * sizeof(*n)); return -1; }
        s_paths = n;
        s_cap_paths = cap;
    }
    p = (GMPath *)calloc(1, sizeof(*p));
    if (!p) { path_oom("path_add: out of memory", (unsigned long)sizeof(*p)); return -1; }
    p->closed = 1;
    p->precision = 4;
    s_paths[s_npaths] = p;
    return s_npaths++;
}

GMPath *gm_path_get(int id) { return (id >= 0 && id < s_npaths) ? s_paths[id] : 0; }

/* R1.9.3: живі шляхи та їхня пам'ять (гра не викликає path_delete) */
unsigned long gm_path_mem(int *count) {
    unsigned long b = (unsigned long)s_cap_paths * sizeof(*s_paths);
    int k, n = 0;
    for (k = 0; k < s_npaths; k++) {
        const GMPath *p = s_paths[k];
        if (!p) continue;
        n++;
        b += sizeof(*p) + (unsigned long)p->cap_pts * sizeof(*p->pts) + (unsigned long)p->cap_nodes * sizeof(*p->nodes);
    }
    if (count) *count = n;
    return b;
}
int gm_path_count(void) { return s_npaths; }

/* ---------------------------------------------------------------------- */
/* Вузли керування й довжина (0x4aaf9c → 0x4aaae0 / 0x4aacf4, 0x4aa9f4)     */
/* ---------------------------------------------------------------------- */
static int push_node(GMPath *p, GMPathPoint pt) {
    if (p->nnodes == p->cap_nodes) {
        int cap = p->cap_nodes ? p->cap_nodes * 2 : 16;
        GMPathNode *n = (GMPathNode *)realloc(p->nodes, sizeof(*n) * (size_t)cap);
        if (!n) { path_oom("path: out of memory", (unsigned long)cap * sizeof(*n)); return 0; }
        p->nodes = n;
        p->cap_nodes = cap;
    }
    p->nodes[p->nnodes].p = pt;
    p->nodes[p->nnodes].dist = 0;
    p->nnodes++;
    return 1;
}

static void path_update(GMPath *p) {
    int k;
    p->nnodes = 0;
    p->length = 0;
    if (p->kind == 1 && p->npts > 0) {
        /* [?R3] Крива (0x4aacf4) не розібрана. У HM недосяжна: kind = 1 ставиться лише в Create на щойно
         * створеному (порожньому) шляху, а mp_grid_path, що додає точки, скидає kind у 0. Не вигадуємо —
         * повідомляємо й будуємо як прямий. */
        path_error("curved path with points is not implemented (GM7 runner 0x4aacf4 not reversed)");
    }
    if (p->npts <= 0) return;
    for (k = 0; k < p->npts; k++) if (!push_node(p, p->pts[k])) return;
    if (p->closed && !push_node(p, p->pts[0])) return;
    /* довжина: перший вузол — 0, далі накопичена відстань (0x4aa9f4) */
    for (k = 1; k < p->nnodes; k++) {
        gm_real dx = p->nodes[k].p.x - p->nodes[k - 1].p.x, dy = p->nodes[k].p.y - p->nodes[k - 1].p.y;
        p->length = R_SQRT(dx * dx + dy * dy) + p->length;
        p->nodes[k].dist = p->length;
    }
}

void gm_path_set_kind(GMPath *p, int kind) { p->kind = (kind < 0 || kind > 1) ? 0 : kind; path_update(p); }   /* 0x4aa9b0 */
void gm_path_set_closed(GMPath *p, int closed) { p->closed = closed ? 1 : 0; path_update(p); }                 /* 0x4aa9cc */
void gm_path_set_precision(GMPath *p, int prec) {                                                             /* 0x4aa9d8 */
    p->precision = prec < 0 ? 0 : prec > 8 ? 8 : prec;
    path_update(p);
}
void gm_path_clear(GMPath *p) { p->npts = 0; path_update(p); }   /* 0x4ab098 */

static int path_push_pt(GMPath *p, gm_real x, gm_real y, gm_real speed) {
    if (p->npts == p->cap_pts) {
        int cap = p->cap_pts ? p->cap_pts * 2 : 16;
        GMPathPoint *n = (GMPathPoint *)realloc(p->pts, sizeof(*n) * (size_t)cap);
        if (!n) { path_oom("path: out of memory", (unsigned long)cap * sizeof(*n)); return 0; }
        p->pts = n;
        p->cap_pts = cap;
    }
    p->pts[p->npts].x = x;
    p->pts[p->npts].y = y;
    p->pts[p->npts].speed = speed;
    p->npts++;
    return 1;
}

void gm_path_add_point(GMPath *p, gm_real x, gm_real y, gm_real speed) {   /* 0x4ab1c0 */
    if (path_push_pt(p, x, y, speed)) path_update(p);
}

void gm_path_reverse(GMPath *p) {   /* 0x4ab74c */
    int a, b;
    for (a = 0, b = p->npts - 1; a < b; a++, b--) {
        GMPathPoint t = p->pts[a];
        p->pts[a] = p->pts[b];
        p->pts[b] = t;
    }
    path_update(p);
}

/* Точка на шляху (0x4ab330): без вузлів — (0, 0, 100); один вузол або довжина 0 — перший вузол; позиція
 * обмежується 0…1; на кінцях — перший / останній вузол; інакше відрізок i — перший, для якого
 * d < dist[i+1] (i не більше n−2), і лінійна інтерполяція x0 + (x1 − x0)·(d − dist[i]) / (dist[i+1] − dist[i]). */
GMPathPoint gm_path_point_at(const GMPath *p, gm_real pos) {
    GMPathPoint r;
    const GMPathNode *a, *b;
    gm_real d, seg;
    int i, n = p->nnodes;
    r.x = 0;
    r.y = 0;
    r.speed = 100;
    if (n <= 0) return r;
    if (n == 1 || p->length == 0) return p->nodes[0].p;
    if (pos < 0) pos = 0;
    if (pos > 1) pos = 1;
    if (pos == 0) return p->nodes[0].p;
    if (pos == 1) return p->nodes[n - 1].p;
    d = p->length * pos;
    for (i = 0; i < n - 2 && d >= p->nodes[i + 1].dist; i++) {}
    a = &p->nodes[i];
    b = &p->nodes[i + 1];
    r = a->p;
    d = d - a->dist;
    seg = b->dist - a->dist;
    if (seg == 0) return r;
    r.x = (b->p.x - a->p.x) * d / seg + r.x;
    r.y = (b->p.y - a->p.y) * d / seg + r.y;
    r.speed = (b->p.speed - a->p.speed) * d / seg + r.speed;
    return r;
}

/* ---------------------------------------------------------------------- */
/* Крок руху за шляхом (раннер 0x4ada80)                                    */
/* ---------------------------------------------------------------------- */
int gm_path_motion_step(GMPathMotion *m, gm_real *nx, gm_real *ny) {
    const GMPath *p;
    GMPathPoint pt, p0;
    gm_real angle, s, c, t, x, y;
    int res = GM_PATH_MOVED;
    if (m->index < 0) return 0;
    p = gm_path_get(m->index);
    if (!p || !(p->length > 0) || m->speed == 0 || m->scale == 0) return 0;
    angle = PI_R * m->orientation / 180;
    pt = gm_path_point_at(p, m->position);
    /* зсув позиції: speed точки / (100 · scale), далі · path_speed / довжина — порядок операцій раннера */
    t = pt.speed / (100 * m->scale);
    m->position = m->speed * t / p->length + m->position;
    if (m->position >= 1 || m->position <= 0) {
        res |= GM_PATH_END;
        switch (m->endaction) {
        case 1:   /* продовжити з початку */
            m->position = m->position < 0 ? m->position + 1 : m->position - 1;
            break;
        case 2: { /* продовжити з кінця: зсув початку на (кінець − початок), повернутий і масштабований */
            GMPathPoint e = gm_path_point_at(p, 1), b = gm_path_point_at(p, 0);
            gm_real dx = e.x - b.x, dy = e.y - b.y, hx, hy;
            s = R_SIN(angle);
            c = R_COS(angle);
            hx = (c * dx + s * dy) * m->scale;
            hy = (c * dy - s * dx) * m->scale;
            if (m->position < 0) { m->xstart -= hx; m->ystart -= hy; m->position += 1; }
            else { m->xstart += hx; m->ystart += hy; m->position -= 1; }
            break;
        }
        case 3:   /* розворот */
            if (m->position < 0) { m->position = -m->position; m->speed = R_FABS(m->speed); }
            else { m->position = 2 - m->position; m->speed = -R_FABS(m->speed); }
            break;
        default:  /* зупинка (0 і будь-яке інше значення) */
            m->position = 1;
            m->index = -1;
            break;
        }
    }
    /* нова позиція: точка відносно першої, поворот на orientation (x' = cos·x + sin·y, y' = cos·y − sin·x —
     * раннер; у OpenGMK знак sin протилежний), масштаб, зсув на path_xstart / path_ystart */
    pt = gm_path_point_at(p, m->position);
    p0 = gm_path_point_at(p, 0);
    x = pt.x - p0.x;
    y = pt.y - p0.y;
    s = R_SIN(angle);
    c = R_COS(angle);
    *nx = (c * x + s * y) * m->scale + m->xstart;
    *ny = (c * y - s * x) * m->scale + m->ystart;
    return res;
}

/* ---------------------------------------------------------------------- */
/* Сітка mp_grid (0x55c010 створення, 0x55b630 інстанс, 0x55b7b4 шлях)      */
/* ---------------------------------------------------------------------- */
static GMGrid **s_grids;
static int s_ngrids;

/* Номер — перший порожній слот таблиці, інакше новий у кінці (0x55c010). Комірки — нулі. */
int gm_grid_create(int left, int top, int hcells, int vcells, int cellwidth, int cellheight) {
    GMGrid *g;
    int id;
    size_t n;
    for (id = 0; id < s_ngrids && s_grids[id]; id++) {}
    if (id == s_ngrids) {
        GMGrid **t = (GMGrid **)realloc(s_grids, sizeof(*t) * (size_t)(s_ngrids + 1));
        if (!t) { path_oom("mp_grid_create: out of memory", (unsigned long)(s_ngrids + 1) * sizeof(*t)); return -1; }
        s_grids = t;
        s_grids[s_ngrids++] = 0;
    }
    g = (GMGrid *)calloc(1, sizeof(*g));
    n = (hcells > 0 && vcells > 0) ? (size_t)hcells * (size_t)vcells : 0;
    if (!g || (n && !(g->cells = (int *)calloc(n, sizeof(int))))) {
        free(g);
        path_oom("mp_grid_create: out of memory", (unsigned long)(sizeof(*g) + n * sizeof(int)));
        return -1;
    }
    g->left = left;
    g->top = top;
    g->hcells = hcells;
    g->vcells = vcells;
    g->cellwidth = cellwidth;
    g->cellheight = cellheight;
    s_grids[id] = g;
    return id;
}

GMGrid *gm_grid_get(int id) { return (id >= 0 && id < s_ngrids) ? s_grids[id] : 0; }

/* R1.9.3: живі сітки та їхня пам'ять (гра не викликає mp_grid_destroy — сітки лише накопичуються) */
unsigned long gm_grid_mem(int *count) {
    unsigned long b = (unsigned long)s_ngrids * sizeof(*s_grids);
    int k, n = 0;
    for (k = 0; k < s_ngrids; k++) {
        const GMGrid *g = s_grids[k];
        if (!g) continue;
        n++;
        b += sizeof(*g);
        if (g->cells) b += (unsigned long)g->hcells * (unsigned long)g->vcells * sizeof(int);
    }
    if (count) *count = n;
    return b;
}

/* game_restart: комірки сіток, до яких уже ніхто не звернеться. Слот лишається зайнятим — номери наступних сіток ті самі, що
 * й у раннері. Сітка 0 лишається цілою: після перезапуску global.grid = 0. */
HM_TAIL void gm_grids_drop(void) {
    int k;
    for (k = 1; k < s_ngrids; k++) {
        if (!s_grids[k]) continue;
        free(s_grids[k]->cells);
        s_grids[k]->cells = 0;
    }
}

/* Межі — ціле ділення з відкиданням дробу до нуля (idiv), а не floor: docs/GM7_RUNNER.md, розділ 3. */
void gm_grid_add_bbox(GMGrid *g, int bl, int bt, int br, int bb, int prec,
                      int (*hit)(void *ud, int x1, int y1, int x2, int y2), void *ud) {
    int x0, x1, y0, y1, x, y;
    if (g->cellwidth == 0 || g->cellheight == 0 || !g->cells) return;
    x0 = (bl - g->left) / g->cellwidth;
    if (x0 < 0) x0 = 0;
    x1 = (br - g->left) / g->cellwidth;
    if (x1 >= g->hcells) x1 = g->hcells - 1;
    y0 = (bt - g->top) / g->cellheight;
    if (y0 < 0) y0 = 0;
    y1 = (bb - g->top) / g->cellheight;
    if (y1 >= g->vcells) y1 = g->vcells - 1;
    for (x = x0; x <= x1; x++)
        for (y = y0; y <= y1; y++) {
            int *cell = &g->cells[x * g->vcells + y];
            if (!prec) { *cell = -1; continue; }
            if (*cell < 0) continue;
            if (hit(ud, x * g->cellwidth + g->left, y * g->cellheight + g->top,
                    (x + 1) * g->cellwidth + g->left - 1, (y + 1) * g->cellheight + g->top - 1)) *cell = -1;
        }
}

static int *s_queue;
static int s_queue_cap;

/* Хвиля (пошук у ширину) і побудова шляху: docs/GM7_RUNNER.md, розділ 4. */
int gm_grid_path(GMGrid *g, GMPath *p, int xs, int ys, int xg, int yg, int diag) {
    int sx, sy, gx, gy, head = 0, tail = 0, found = 0, x, y, k, n;
    int *cells = g->cells, vc = g->vcells, hc = g->hcells;
    if (!cells || g->cellwidth <= 0 || g->cellheight <= 0) return 0;
    if (xs < g->left || xs >= g->left + hc * g->cellwidth || ys < g->top || ys >= g->top + vc * g->cellheight)
        return 0;
    sx = (xs - g->left) / g->cellwidth;
    sy = (ys - g->top) / g->cellheight;
    if (cells[sx * vc + sy] < 0) return 0;
    if (xg < g->left || xg >= g->left + hc * g->cellwidth || yg < g->top || yg >= g->top + vc * g->cellheight)
        return 0;
    gx = (xg - g->left) / g->cellwidth;
    gy = (yg - g->top) / g->cellheight;
    if (cells[gx * vc + gy] < 0) return 0;

    n = hc * vc;
    if (s_queue_cap < n) {
        int *q = (int *)realloc(s_queue, sizeof(int) * (size_t)n);
        if (!q) { path_oom("mp_grid_path: out of memory", (unsigned long)n * sizeof(int)); return 0; }
        s_queue = q;
        s_queue_cap = n;
    }
    /* R1.9.6 п.5 (od4 кадр 3420: scrChase — 7.5 мс на один mp_grid_path): у черзі — координати (x << 16 | y), а не індекс
     * комірки (без ділення cur / vc, cur % vc на кожну комірку — на EE десятки тактів), сусіди — зсувом індексу, межі —
     * один раз на комірку. Порядок черги, умова «вільний» і записи — ті самі, що й у хвилі раннера; для сітки зі
     * стороною > 65535 комірок координати беруться діленням (packed = 0). */
    {
        int packed = hc <= 65535 && vc <= 65535;
#define QPUT(X, Y) (packed ? (int)(((unsigned)(X) << 16) | (unsigned)(Y)) : (X) * vc + (Y))
        cells[sx * vc + sy] = 1;
        s_queue[tail++] = QPUT(sx, sy);   /* кожна комірка потрапляє в чергу не більше одного разу */
        while (head < tail) {
            int q = s_queue[head++], cur, d, fl, fr, fu, fd, fdl, ful, fdr, fur, xl, xr, yu, yd;
            if (packed) { x = (int)((unsigned)q >> 16); y = q & 0xFFFF; }
            else { x = q / vc; y = q % vc; }
            if (x == gx && y == gy) { found = 1; break; }
            cur = x * vc + y;
            d = cells[cur] + 1;
            /* «вільний» — у межах сітки й рівно 0; обчислюється для всіх восьми сусідів до будь-якого запису */
            xl = x > 0; xr = x < hc - 1; yu = y > 0; yd = y < vc - 1;
            fl = xl && cells[cur - vc] == 0;
            fr = xr && cells[cur + vc] == 0;
            fu = yu && cells[cur - 1] == 0;
            fd = yd && cells[cur + 1] == 0;
            fdl = xl && yd && cells[cur - vc + 1] == 0;
            ful = xl && yu && cells[cur - vc - 1] == 0;
            fdr = xr && yd && cells[cur + vc + 1] == 0;
            fur = xr && yu && cells[cur + vc - 1] == 0;
#define MARK(OFF, X, Y) do { cells[cur + (OFF)] = d; s_queue[tail++] = QPUT(X, Y); } while (0)
            if (fl) MARK(-vc, x - 1, y);
            if (fr) MARK(vc, x + 1, y);
            if (fu) MARK(-1, x, y - 1);
            if (fd) MARK(1, x, y + 1);
            if (diag) {   /* діагональ — лише коли обидві суміжні ортогональні комірки вільні */
                if (fdl && fd && fl) MARK(-vc + 1, x - 1, y + 1);
                if (ful && fu && fl) MARK(-vc - 1, x - 1, y - 1);
                if (fdr && fd && fr) MARK(vc + 1, x + 1, y + 1);
                if (fur && fu && fr) MARK(vc - 1, x + 1, y - 1);
            }
#undef MARK
        }
        if (packed)   /* індекси для обнулення нижче */
            for (k = 0; k < tail; k++) s_queue[k] = (int)((unsigned)s_queue[k] >> 16) * vc + (s_queue[k] & 0xFFFF);
#undef QPUT
    }

    if (found) {
        p->npts = 0;
        p->kind = 0;
        p->closed = 0;
        path_push_pt(p, (gm_real)xg, (gm_real)yg, 100);
        x = gx;
        y = gy;
        while (x != sx || y != sy) {
            static const int ord[8][2] = { {-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, 1}, {1, 1}, {-1, -1}, {1, -1} };
            int c = cells[x * vc + y], m = diag ? 8 : 4;
            for (k = 0; k < m; k++) {
                int nx = x + ord[k][0], ny = y + ord[k][1];
                if (nx >= 0 && nx < hc && ny >= 0 && ny < vc && cells[nx * vc + ny] == c - 1) { x = nx; y = ny; break; }
            }
            if (k == m) break;   /* хвиля гарантує попередника; захист від зациклення */
            if (x != sx || y != sy)
                path_push_pt(p, (gm_real)(x * g->cellwidth + g->left + g->cellwidth / 2),
                             (gm_real)(y * g->cellheight + g->top + g->cellheight / 2), 100);
        }
        path_push_pt(p, (gm_real)xs, (gm_real)ys, 100);
        gm_path_reverse(p);
    }
    /* після пошуку службові значення (> 0) обнуляються — лише ті, що побували в черзі */
    for (k = 0; k < tail; k++) cells[s_queue[k]] = 0;
    return found;
}
