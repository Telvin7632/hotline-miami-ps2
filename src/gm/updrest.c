/*
 * updrest.c — вбудовані функції накладки tools/gmlc/updated_rest.py (решта змін логіки Updated, D-73).
 *
 * hm_scored — змінна ворога: біти прийомів, за які очки вже нараховано. У порту вона переходить з ворога в оглушене тіло й назад, тож
 * бити того самого ворога дверима чи зброєю знову й знову очок не додає. Не присвоєна — жодного. Без Updated нічого не присвоюється.
 */
#include <string.h>

#include "gm_data.h"
#include "gm_ids.h"
#include "hm_tail.h"
#include "rt.h"

#define BI(name) HM_TAIL GMValue gmb_##name(GMCtx *ctx, int argc, const GMValue *argv)
#define UNUSED (void)ctx, (void)argc, (void)argv
#define NUM(k) ((k) < argc ? argv[k].r : (gm_real)0)

static HM_TAIL int on(void) { return gm_pad_layout == GM_LAYOUT_PS && gm_upd_rest; }
static HM_TAIL int var(const char *name) {
    int k;
    for (k = 0; k < GM_INST_VAR_COUNT; k++) if (gm_inst_var_names[k] && !strcmp(gm_inst_var_names[k], name)) return k;
    return -1;
}
static HM_TAIL int object(const char *name) {
    int k;
    for (k = 0; k < gm_object_count; k++) if (gm_objects[k].name && !strcmp(gm_objects[k].name, name)) return k;
    return -1;
}
static HM_TAIL int is_set(const GMInstance *in, int v) { return v >= GM_INST_BUILTIN_COUNT && !GM_IS_UNSET(in->vars[v - GM_INST_BUILTIN_COUNT]); }

/* hm_first(інстанс, біт): 1 — за цей прийом очок ще не було (і відтепер були) */
BI(hm_first) {
    static int v HM_BSS_TAIL = 0;
    GMInstance *in;
    int f = 0, bit = gm_round_int(NUM(1));
    UNUSED;
    if (!on()) return gm_num(1);
    if (!v) v = var("hm_scored");
    if (!(in = gm_instance_by_id(gm_round_int(NUM(0)))) || v < 0) return gm_num(1);
    if (is_set(in, v)) f = gm_round_int(gm_iget(in, v).r);
    if (f & bit) return gm_num(0);
    gm_iset(in, v, gm_num((gm_real)(f | bit)));
    return gm_num(1);
}
/* hm_flags_copy(звідки, куди): ворог став тілом, тіло — ворогом, ворог підібрав зброю (інший об'єкт) */
BI(hm_flags_copy) {
    static int v HM_BSS_TAIL = 0;
    GMInstance *a, *b;
    UNUSED;
    if (!on()) return GM_UNDEF;
    if (!v) v = var("hm_scored");
    a = gm_instance_by_id(gm_round_int(NUM(0))); b = gm_instance_by_id(gm_round_int(NUM(1)));
    if (a && b && v >= 0 && is_set(a, v)) gm_iset(b, v, gm_iget(a, v));
    return GM_UNDEF;
}

/* Підказки туторіалу (порт — глобальний масив 630, його читає лише 0x8238d0): 0 — прицілитись, 1 — добити, 2 — підняти зброю, 3 — кинути.
 * Кожну видно, доки гравець цього не зробив; прапорці живуть до вимкнення гри — контрольна точка порту їх не повертає. */
static unsigned char s_hint[4] HM_BSS_TAIL = {0};
static HM_TAIL int hints(void) { return on() && gm_rec_ver >= 17; }
BI(hm_hint) {
    int k = gm_round_int(NUM(0));
    UNUSED;
    return gm_num(!hints() || k < 0 || k > 3 || !s_hint[k] ? (gm_real)1 : (gm_real)0);
}
BI(hm_hint_did) {
    int k = gm_round_int(NUM(0));
    UNUSED;
    if (hints() && k >= 0 && k <= 3) s_hint[k] = 1;
    return GM_UNDEF;
}

/* Маска 10: патрони ворогів і зброї в кімнаті × 1.33 з округленням угору (порт 0x8ab0c0) — раз на objEffector, тобто на кімнату */
static HM_TAIL int more_ammo(GMInstance *in, void *ud) {
    int v = *(int *)ud;
    if (is_set(in, v)) {
        gm_real a = gm_iget(in, v).r * (gm_real)GMLIT(1.33);
        int i = (int)a;
        gm_iset(in, v, gm_num((gm_real)(a > (gm_real)i ? i + 1 : i)));
    }
    return 0;
}
static HM_TAIL int find_effector(GMInstance *in, void *ud) { *(GMInstance **)ud = in; return 1; }
BI(hm_mask_ammo) {
    static const char *const s_obj[] = { "objEnemy", "objMiscEnemy", "objWeapon" };
    GMInstance *eff = 0;
    int done = var("hm_ammo"), ammo = var("ammo"), k;
    UNUSED;
    if (!on() || done < 0 || ammo < 0) return GM_UNDEF;
    gm_any_instance_with(object("objEffector"), find_effector, &eff);
    if (!eff || is_set(eff, done)) return GM_UNDEF;
    gm_iset(eff, done, gm_num(1));
    for (k = 0; k < 3; k++) gm_any_instance_with(object(s_obj[k]), more_ammo, &ammo);
    return GM_UNDEF;
}
