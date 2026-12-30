/*
 * mc_ps2.c — запуск Memory Card на консолі (D-91): модулі IOP, читання збереження до ввімкнення GS (роздільність — у volume.dat),
 * утриманий SELECT. Сама логіка збереження — mc_save.c (перевіряється на ПК: tools/tests/test_mc_save.py).
 */
#include <tamtypes.h>
#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <delaythread.h>
#include <libmc.h>
#include <libpad.h>
#include <stdio.h>
#include <string.h>

#include "rt.h"
#include "plat_ps2.h"
#include "hm_tail.h"
#include "mc_save.h"

#define MC_RPC_ID 0x80000400   /* mcserv */

/* mcInit чекає на mcserv без обмеження часу: немає модуля — консоль зависла б на старті. Тож спершу своя перевірка. */
static HM_TAIL int server_up(void) {
    static SifRpcClientData_t cd __attribute__((aligned(64)));
    int k;
    memset(&cd, 0, sizeof cd);
    for (k = 0; k < 50; k++) {
        if (SifBindRpc(&cd, MC_RPC_ID, 0) < 0) return 0;
        if (cd.server) return 1;
        DelayThread(10000);
    }
    return 0;
}

/* D-90: телевізор не показує 240p — утриманий під час запуску SELECT повертає 480i, назавжди. Геймпад готовий за 0.1–0.5 с. */
static HM_TAIL int select_held(void) {
    static struct padButtonStatus st __attribute__((aligned(64)));
    int k, state, held = 0;
    for (k = 0; k < 60; k++) {
        state = padGetState(0, 0);
        if (state == PAD_STATE_STABLE || state == PAD_STATE_FINDCTP1) {
            memset(&st, 0, sizeof st);
            /* рівно SELECT і тричі поспіль: до першого опитування буфер порожній — «натиснуто все» */
            if (padRead(0, 0, &st) != 0 && st.btns != 0) {
                if ((0xffffu ^ st.btns) != PAD_SELECT) return 0;
                if (++held == 3) return 1;
            }
        }
        DelayThread(16000);
    }
    return 0;
}

/* Екран карт (D-96, src/gm/card.c) */
static HM_TAIL int card_pick(int slot, int how) {
    int r = mc_save_pick(slot, how);
    printf("[mc] pick slot=%d how=%d r=%d\n", slot + 1, how, r);
    if (r == 1) gm_screen = plat_gs_saved_240p() == 1;   /* роздільність — з нового volume.dat; перемкне plat_gs_screen_sync */
    return r;
}
static const GMCardOps s_card_ops = { mc_save_ask, mc_save_open, mc_save_slots, card_pick, mc_save_busy, mc_save_failed };

HM_TAIL void mc_save_boot(int use_card) {
    if (use_card) {
        int a = SifLoadModule("rom0:MCMAN", 0, NULL), b = SifLoadModule("rom0:MCSERV", 0, NULL);
        if (!server_up()) printf("[mc] ERROR no mcserv (mcman %d, mcserv %d)\n", a, b);
        else if (mcInit(MC_TYPE_MC) < 0) printf("[mc] ERROR mcInit\n");
        else {
            mc_save_load();
            gm_card = &s_card_ops;
        }
    }
    if (plat_gs_saved_240p() == 1 && select_held()) { printf("[ps2] SELECT held: 480i\n"); mc_save_480i(); }
}
