/* debug_objlog.c — журнал створення (+) і знищення (−) інстансів з кадром, id і позицією (debug_objlog.h).
 * Рядки ASCII (консоль IOP у PCSX2 відкидає кирилицю): [obj] f=КАДР +|-ОБ'ЄКТ id=ID x=X y=Y */
#include "debug_objlog.h"
#include "rt.h"
#include "gm_data.h"

#include <stdio.h>
#include <string.h>

static char s_spec[256];

static int match(int obj) {
    int depth;
    if (!strcmp(s_spec, "all")) return 1;
    for (depth = 0; obj >= 0 && obj < gm_object_count && depth < 32; depth++) {
        const char *n = gm_objects[obj].name, *p = s_spec;
        size_t len = n ? strlen(n) : 0;
        while (n && (p = strstr(p, n)) != 0) {
            if ((p == s_spec || p[-1] == ',') && (p[len] == 0 || p[len] == ',')) return 1;
            p += len;
        }
        obj = gm_objects[obj].parent;
    }
    return 0;
}

static void hook(int created, const GMInstance *in) {
    if (!match(in->object)) return;
    printf("[obj] f=%ld %c%s id=%d x=%d y=%d\n", gm_state.frame, created ? '+' : '-', gm_objects[in->object].name, in->id,
           (int)in->x, (int)in->y);
}

void ol_parse(const char *spec) {
    strncpy(s_spec, spec, sizeof s_spec - 1);
    s_spec[sizeof s_spec - 1] = 0;
    gm_inst_log_hook = hook;
}
