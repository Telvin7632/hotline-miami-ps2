/*
 * card_demo.c — умовні Memory Card для hm_gssim: знімки екрана карт, значка й повідомлень (src/gm/card.c) без консолі. Справжня логіка
 * карт — src/platform/ps2/mc_save.c (tools/tests/test_mc_save.py).
 *
 *   --card СЛОТ1,СЛОТ2[,ПИТАННЯ]  слот: none | bad | full:КБ | free:КБ | save:РІВНІВ | ours:РІВНІВ | unread; питання — GM_CARD_ASK_* (0…4)
 *   --card-busy F0-F1             у ці кадри гри йде запис
 *   --card-fail F0-F1:КОД[:СЛОТ]  у ці кадри гри — повідомлення про невдачу (GM_CARD_E_*)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rt.h"
#include "card.h"
#include "card_demo.h"

static GMCardSlot s_sl[2];
static int s_ask, s_fail, s_fslot = -1, s_off;
static long s_b0 = -1, s_b1 = -1, s_f0 = -1, s_f1 = -1;
static long s_open = -1;   /* кадр, у якому відкрито екран */

static int d_ask(void) { int a = s_ask; s_ask = 0; return a; }
static void d_open(int on) { s_open = on ? gm_state.frame : -1; printf("[card] екран %s\n", on ? "відкрито" : "закрито"); }
static int d_slots(GMCardSlot out[2], int *cur, int *need) {
    int k;
    *cur = -1; *need = 44;
    for (k = 0; k < 2; k++) { out[k] = s_sl[k]; if (s_sl[k].ours && !s_off) *cur = k; }
    return s_open >= 0 && gm_state.frame > s_open + 3;
}
static int d_pick(int slot, int how) {
    printf("[card] вибір: слот %d, дія %d\n", slot, how);
    s_off = slot < 0;
    if (slot >= 0) { s_sl[0].ours = s_sl[1].ours = 0; s_sl[slot].ours = 1; }
    s_f1 = -1;
    return slot >= 0 && how == GM_CARD_LOAD;
}
static int d_busy(void) { return gm_state.frame >= s_b0 && gm_state.frame <= s_b1; }
static int d_failed(int *slot) { *slot = s_fslot; return gm_state.frame >= s_f0 && gm_state.frame <= s_f1 ? s_fail : GM_CARD_OK; }
static const GMCardOps s_ops = { d_ask, d_open, d_slots, d_pick, d_busy, d_failed };

static int slot_parse(GMCardSlot *s, const char *p) {
    static const char *const nm[] = { "none", "bad", "full", "free", "save", "unread", "ours" };
    int k, v = strchr(p, ':') ? atoi(strchr(p, ':') + 1) : 0;
    size_t n = strcspn(p, ":,");
    for (k = 0; k < 7; k++) if (strlen(nm[k]) == n && !strncmp(nm[k], p, n)) break;
    if (k == 7) return 0;
    s->ours = k == 6;
    s->st = k == 6 ? GM_CARD_SAVE : k;
    s->free_kb = s->levels = v;
    return 1;
}
int card_demo_arg(int argc, char **argv, int a) {
    const char *p = a + 1 < argc ? argv[a + 1] : "";
    if (!strcmp(argv[a], "--card")) {
        const char *q = strchr(p, ',');
        if (!q || !slot_parse(&s_sl[0], p) || !slot_parse(&s_sl[1], q + 1)) { fprintf(stderr, "--card СЛОТ1,СЛОТ2[,ПИТАННЯ]\n"); exit(2); }
        if ((q = strchr(q + 1, ',')) != 0) s_ask = atoi(q + 1);
        gm_card = &s_ops;
        return 1;
    }
    if (!strcmp(argv[a], "--card-busy")) { sscanf(p, "%ld-%ld", &s_b0, &s_b1); return 1; }
    if (!strcmp(argv[a], "--card-fail")) { sscanf(p, "%ld-%ld:%d:%d", &s_f0, &s_f1, &s_fail, &s_fslot); return 1; }
    return 0;
}
