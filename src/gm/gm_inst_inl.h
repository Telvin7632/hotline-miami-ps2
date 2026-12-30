/*
 * gm_inst_inl.h — читання змінної інстанса в згенерованому коді: GM_IGET(in, var). Підключається наприкінці gm_ids.h.
 *
 * З -DGM_INST_INLINE (збірки рушія) — gm_iget_inl: для простих вбудованих полів пряме читання, і за сталого var (у
 * згенерованому коді він завжди сталий) компілятор згортає switch до одного завантаження поля; решта — gm_iget.
 * R1.9.1 (метро, семплювання всередині objSolid Draw на консолі: gm_iget ≈ 11 % — виклик і switch на кожне читання).
 * Кожен варіант — той самий вираз, що й відповідний case у gm_iget (runtime.c); тест tools/gmlc/tests/test_iget_inline.py
 * звіряє їх текстуально. Без макроса (тести транспілятора з власною моделлю інстанса, host_stub.c) — завжди gm_iget.
 */
#ifndef GM_INST_INL_H
#define GM_INST_INL_H

#ifdef GM_INST_INLINE
#include "gm_inst.h"

static inline GMValue gm_iget_inl(GMInstance *in, int var) {
    switch (var) {
    case GMV_x: return gm_num(in->x);
    case GMV_y: return gm_num(in->y);
    case GMV_xprevious: return gm_num(in->xprevious);
    case GMV_yprevious: return gm_num(in->yprevious);
    case GMV_xstart: return gm_num(in->xstart);
    case GMV_ystart: return gm_num(in->ystart);
    case GMV_hspeed: return gm_num(in->hspeed);
    case GMV_vspeed: return gm_num(in->vspeed);
    case GMV_direction: return gm_num(in->direction);
    case GMV_speed: return gm_num(in->speed);
    case GMV_friction: return gm_num(in->friction);
    case GMV_gravity: return gm_num(in->gravity);
    case GMV_gravity_direction: return gm_num(in->gravity_direction);
    case GMV_object_index: return gm_num((gm_real)in->object);
    case GMV_id: return gm_num((gm_real)in->id);
    case GMV_solid: return gm_num((gm_real)in->solid);
    case GMV_persistent: return gm_num((gm_real)in->persistent);
    case GMV_mask_index: return gm_num((gm_real)in->mask_index);
    case GMV_visible: return gm_num((gm_real)in->visible);
    case GMV_sprite_index: return gm_num((gm_real)in->sprite_index);
    case GMV_image_index: return gm_num(in->image_index);
    case GMV_image_speed: return gm_num(in->image_speed);
    case GMV_depth: return gm_num(in->depth);
    case GMV_image_xscale: return gm_num(in->image_xscale);
    case GMV_image_yscale: return gm_num(in->image_yscale);
    case GMV_image_angle: return gm_num(in->image_angle);
    case GMV_image_alpha: return gm_num(in->image_alpha);
    case GMV_image_blend: return gm_num((gm_real)in->image_blend);
    default: return gm_iget(in, var);
    }
}
#define GM_IGET(in, var) gm_iget_inl((in), (var))
#else
#define GM_IGET(in, var) gm_iget((in), (var))
#endif

/* ---- типізований доступ (gm_typed.h): значення — напевно число (tools/gmlc/typeinfer.py) ---- */
#include "gm_typed.h"
#ifdef GM_INST_INLINE
gm_real gmn_iget_var(GMInstance *in, int var);  /* runtime.c: змінна гри (var >= GM_INST_BUILTIN_COUNT); не присвоєна — помилка й 0 */
gm_real gmn_gget(int var);                      /* runtime.c: глобальна змінна гри, те саме */
static inline gm_real gmn_iget(GMInstance *in, int var) {
    if (var >= GM_INST_BUILTIN_COUNT) return gmn_iget_var(in, var);
    return gm_iget_inl(in, var).r;
}
/* Запис числа: змінна гри й вбудовані поля без побічних дій — напряму (ті самі присвоєння, що в gm_iset; звіряє
 * test_typeinfer.py), решта — gm_iset */
static inline void gmn_iset(GMInstance *in, int var, gm_real r) {
    if (var >= GM_INST_BUILTIN_COUNT) {
        in->vars[var - GM_INST_BUILTIN_COUNT] = gm_num(r);
        return;
    }
    switch (var) {
    case GMV_xprevious: in->xprevious = r; return;
    case GMV_yprevious: in->yprevious = r; return;
    case GMV_xstart: in->xstart = r; return;
    case GMV_ystart: in->ystart = r; return;
    case GMV_friction: in->friction = r; return;
    case GMV_gravity: in->gravity = r; return;
    case GMV_gravity_direction: in->gravity_direction = r; return;
    case GMV_image_index: in->image_index = r; return;
    case GMV_image_speed: in->image_speed = r; return;
    case GMV_depth: in->depth = r; return;
    case GMV_image_alpha: in->image_alpha = r; return;
    default: gm_iset(in, var, gm_num(r)); return;
    }
}
#else   /* тести транспілятора з власною моделлю інстанса (host_stub.c) */
static inline gm_real gmn_iget(GMInstance *in, int var) { return gm_iget(in, var).r; }
static inline gm_real gmn_gget(int var) { return gm_gget(var).r; }
static inline void gmn_iset(GMInstance *in, int var, gm_real r) { gm_iset(in, var, gm_num(r)); }
#endif

/* Ім'я, яке десь оголошено через globalvar, без «global.»: глобальна чи змінна інстанса — runtime.c, gm_globalvar */
extern unsigned char gm_globalvar[];
static inline gm_real gmn_dvget(GMInstance *in, int k, int var, int gvar) { return gm_globalvar[k] ? gmn_gget(gvar) : gmn_iget(in, var); }
static inline GMValue gm_dvget(GMInstance *in, int k, int var, int gvar) { return gm_globalvar[k] ? gm_gget(gvar) : GM_IGET(in, var); }

#endif
