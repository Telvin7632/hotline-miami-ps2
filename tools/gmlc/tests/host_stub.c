/*
 * host_stub.c — мінімальний ТЕСТОВИЙ рантайм для перевірки транспілятора на PC.
 * Не є рантаймом гри: інстанси — статичний масив, вбудовані функції — лише тестові (log, rnd).
 * Справжній рантайм — src/gm (R1.4).
 */
#include "gm_ids.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_INST 8
#define ARR_MAX 64

typedef struct {
    int var, i, j;
    GMValue v;
} ArrCell;

struct GMInstance {
    int id, object;
    GMValue vars[GM_INST_VAR_COUNT];
    ArrCell arr[ARR_MAX];
    int narr;
};

static struct GMInstance g_inst[MAX_INST];
static int g_ninst;
static GMValue g_glob[GM_GLOBAL_VAR_COUNT];
static ArrCell g_garr[ARR_MAX];
static int g_ngarr;
static int g_rnd;

GMInstance *stub_add_instance(int id, int object, double x) {
    struct GMInstance *in = &g_inst[g_ninst++];
    memset(in, 0, sizeof(*in));
    in->id = id;
    in->object = object;
    in->vars[GMV_x] = gm_num((gm_real)x);
    return in;
}

/* globalvar — як у runtime.c, розкладка exe: глобальна лише після виконання оголошення */
unsigned char gm_globalvar[GM_GLOBALVAR_COUNT];
void gm_globalvar_exec(int k) { gm_globalvar[k] = 1; }

void gm_runtime_error(const char *msg) { printf("ERR:%s\n", msg); }

GMValue gm_str_lit(int id) {
    GMValue v;
    v.r = 0;
    v.s = gm_strings[id];
    return v;
}

static GMValue *cell(ArrCell *a, int *n, int var, GMValue i, GMValue j) {
    int ii = (int)i.r, jj = (int)j.r, k;
    for (k = 0; k < *n; k++)
        if (a[k].var == var && a[k].i == ii && a[k].j == jj) return &a[k].v;
    a[*n].var = var;
    a[*n].i = ii;
    a[*n].j = jj;
    a[*n].v = GM_UNDEF;
    return &a[(*n)++].v;
}

GMValue gm_iget(GMInstance *inst, int var) { return inst->vars[var]; }
void gm_iset(GMInstance *inst, int var, GMValue v) { inst->vars[var] = v; }
GMValue gm_iget2(GMInstance *inst, int var, GMValue i, GMValue j) {
    if ((int)i.r == 0 && (int)j.r == 0) return inst->vars[var];   /* a ≡ a[0,0] */
    return *cell(inst->arr, &inst->narr, var, i, j);
}
void gm_iset2(GMInstance *inst, int var, GMValue i, GMValue j, GMValue v) {
    if ((int)i.r == 0 && (int)j.r == 0) { inst->vars[var] = v; return; }
    *cell(inst->arr, &inst->narr, var, i, j) = v;
}
GMValue gm_gget(int var) { return g_glob[var]; }
void gm_gset(int var, GMValue v) { g_glob[var] = v; }
GMValue gm_gget2(int var, GMValue i, GMValue j) { return *cell(g_garr, &g_ngarr, var, i, j); }
void gm_gset2(int var, GMValue i, GMValue j, GMValue v) { *cell(g_garr, &g_ngarr, var, i, j) = v; }

static GMInstance *resolve_one(GMCtx *ctx, GMValue obj) {
    int k, o = (int)obj.r;
    if (o == -1) return ctx->self;
    if (o == -2) return ctx->other;
    for (k = 0; k < g_ninst; k++)
        if (g_inst[k].id == o || g_inst[k].object == o) return &g_inst[k];
    gm_runtime_error("unknown instance");
    return ctx->self;
}
GMValue gm_fget(GMCtx *ctx, GMValue obj, int var) { return gm_iget(resolve_one(ctx, obj), var); }
void gm_fset(GMCtx *ctx, GMValue obj, int var, GMValue v) { gm_iset(resolve_one(ctx, obj), var, v); }
GMValue gm_fget2(GMCtx *ctx, GMValue obj, int var, GMValue i, GMValue j) { return gm_iget2(resolve_one(ctx, obj), var, i, j); }
void gm_fset2(GMCtx *ctx, GMValue obj, int var, GMValue i, GMValue j, GMValue v) { gm_iset2(resolve_one(ctx, obj), var, i, j, v); }

GMValue gm_arg(GMCtx *ctx, int n) { return n < ctx->argc ? ctx->argv[n] : GM_UNDEF; }
void gm_arg_set(GMCtx *ctx, int n, GMValue v) { if (n < ctx->argc) ((GMValue *)ctx->argv)[n] = v; }
GMValue gm_argi(GMCtx *ctx, GMValue n) { return gm_arg(ctx, (int)n.r); }
void gm_argi_set(GMCtx *ctx, GMValue n, GMValue v) { gm_arg_set(ctx, (int)n.r, v); }

GMValue gm_call_script(GMScriptFn fn, GMCtx *ctx, int argc, const GMValue *argv) {
    GMValue copy[16];
    GMCtx c = *ctx;
    int k;
    for (k = 0; k < argc && k < 16; k++) copy[k] = argv[k];
    c.argc = argc;
    c.argv = copy;
    return fn(&c);
}

static GMInstance *g_with_buf[64][MAX_INST];
static int g_with_depth;

void gm_with_begin(GMWith *w, GMCtx *ctx, GMValue target) {
    int k, t = (int)target.r;
    w->list = g_with_buf[g_with_depth++ & 63];
    w->count = 0;
    w->pos = 0;
    w->base = *ctx;
    if (t == -1) w->list[w->count++] = ctx->self;
    else if (t == -2) w->list[w->count++] = ctx->other;
    else
        for (k = 0; k < g_ninst; k++)
            if (t == -3 || g_inst[k].id == t || g_inst[k].object == t) w->list[w->count++] = &g_inst[k];
}

int gm_with_next(GMWith *w, GMCtx *out) {
    if (w->pos >= w->count) return 0;
    *out = w->base;
    out->other = w->base.self;
    out->self = w->list[w->pos++];
    return 1;
}

/* with <ціль> solid = <стала> — ті самі інстанси й той самий запис, що згенерований with */
void gm_with_set_solid(GMCtx *ctx, GMValue target, GMValue v) {
    GMWith w;
    GMCtx c;
    gm_with_begin(&w, ctx, target);
    while (gm_with_next(&w, &c)) gm_iset(c.self, GMV_solid, v);
}

/* ---- тестові вбудовані функції ---- */
GMValue gmb_log(GMCtx *ctx, int argc, const GMValue *argv) {
    (void)ctx;
    if (argc < 1) return GM_UNDEF;
    if (argv[0].s) printf("%s\n", argv[0].s);
    else if (argv[0].r == (gm_real)(long)argv[0].r) printf("%ld\n", (long)argv[0].r);
    else printf("%g\n", (double)argv[0].r);
    return GM_UNDEF;
}
GMValue gmb_rnd(GMCtx *ctx, int argc, const GMValue *argv) {
    (void)ctx; (void)argc; (void)argv;
    return gm_num((gm_real)++g_rnd);
}

/* Ізоляція тестових випадків: скидання лічильника rnd і змінних self. */
void stub_reset_case(GMCtx *ctx) {
    g_rnd = 0;
    memset(ctx->self->vars, 0, sizeof(ctx->self->vars));
    ctx->self->narr = 0;
    ctx->self->vars[GMV_x] = gm_num((gm_real)7);
}

/* main: згенерований runner (tests_main.c) викликає stub_run() */
extern void stub_run(GMCtx *ctx);
int main(void) {
    GMCtx ctx;
    GMInstance *self = stub_add_instance(100000, 9, 7.0);
    stub_add_instance(100001, 0, 1.0);
    stub_add_instance(100002, 0, 2.0);
    stub_add_instance(100003, 1, 3.0);
    ctx.self = self;
    ctx.other = self;
    ctx.argc = 0;
    ctx.argv = 0;
    stub_run(&ctx);
    return 0;
}
