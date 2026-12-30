/*
 * pad_ps2.c — DualShock 2 (libpad) → GMPad у форматі XInput (як GMXInput.dll у грі, external.c).
 *
 * Розкладка (D-71): стіки 0..255 → ±32767 (Y інвертується: у XInput догори додатна),
 * L2/R2 → LT/RT (тиск 0..255 у режимі pressure, інакше 0/255), L1/R1 → LB/RB, ×/○/□/△ → A/B/X/Y,
 * START/SELECT → START/BACK, L3/R3, хрестовина → D-pad. Вібрація: лівий мотор XInput (низькочастотний)
 * → великий мотор DS2 (0..255), правий → малий (лише вмик./вимк.).
 *
 * Ініціалізація — покроково, по одній команді за кадр, коли порт у стані STABLE:
 * padSetMainMode (один раз, не щокадру) → padEnterPressMode → padSetActAlign.
 */
#include <tamtypes.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <libpad.h>
#include <stdio.h>
#include <string.h>

#include "rt.h"
#include "plat_ps2.h"

static char s_pad_buf[256] __attribute__((aligned(64)));
static int s_step;                 /* 0 — режим, 1 — тиск, 2 — мотори, 3 — готово */
static int s_press;                /* режим тиску увімкнено */
static int s_rumble_big, s_rumble_small, s_rumble_sent_big = -1, s_rumble_sent_small = -1;

static void rumble(int ctrl, gm_real left, gm_real right) {
    (void)ctrl;
    s_rumble_big = left <= 0 ? 0 : left >= 65535 ? 255 : (int)(left * (255.0f / 65535.0f));
    /* DEVIATION(D-68): малий мотор DS2 лише вмик./вимк., правий мотор XInput має 0..65535 */
    s_rumble_small = right > 0 ? 1 : 0;
}

int pad_ps2_init(void) {
    int r;
    SifInitRpc(0);
    r = SifLoadModule("rom0:SIO2MAN", 0, NULL);
    if (r < 0) printf("[pad] SIO2MAN: %d\n", r);
    r = SifLoadModule("rom0:PADMAN", 0, NULL);
    if (r < 0) printf("[pad] PADMAN: %d\n", r);
    padInit(0);
    if (padPortOpen(0, 0, s_pad_buf) == 0) { printf("[pad] padPortOpen failed\n"); return -1; }
    gm_rumble_hook = rumble;
    return 0;
}

static int axis(unsigned char raw) {
    int v = ((int)raw - 128) * 32767 / 127;
    return v > 32767 ? 32767 : v < -32768 ? -32768 : v;
}

void pad_ps2_poll(void) {
    struct padButtonStatus st;
    GMPad p;
    int state = padGetState(0, 0);
    unsigned b;
    memset(&p, 0, sizeof p);
    if (state != PAD_STATE_STABLE && state != PAD_STATE_FINDCTP1) {
        if (state == PAD_STATE_DISCONN || state == PAD_STATE_ERROR) {
            s_step = 0;
            s_press = 0;
            s_rumble_sent_big = -1;
            s_rumble_sent_small = -1;
        }
        gm_pad = p;   /* connected = 0 */
        return;
    }
    if (state == PAD_STATE_STABLE && s_step < 3) {
        if (s_step == 0) {
            if (padSetMainMode(0, 0, PAD_MMODE_DUALSHOCK, PAD_MMODE_LOCK) == 1) s_step = 1;
        } else if (s_step == 1) {
            if (padInfoPressMode(0, 0) != 1) s_step = 2;
            else if (padEnterPressMode(0, 0) == 1) { s_press = 1; s_step = 2; }
        } else {
            static const char align[6] = { 0, 1, (char)0xff, (char)0xff, (char)0xff, (char)0xff };
            if (padSetActAlign(0, 0, align) == 1) {
                s_step = 3;
                printf("[pad] dualshock2 analog=1 pressure=%d\n", s_press);
            }
        }
    }
    /* padRead копіює лише довжину поточного режиму (молодший напівбайт mode — кількість 16-бітних слів даних):
     * цифровий режим (перші кадри до padSetMainMode, PS1 FINDCTP1) — лише кнопки, без стіків і тиску.
     * Решта st без memset — сміття зі стека (аудит 2026-12-16, P0.6). */
    memset(&st, 0, sizeof st);
    if (padRead(0, 0, &st) == 0) { gm_pad = p; return; }
    b = 0xffffu ^ st.btns;
    p.connected = 1;
    if ((st.mode & 0x0F) >= 3) {   /* є 4 байти стіків */
        p.lx = axis(st.ljoy_h);
        p.ly = -axis(st.ljoy_v);
        p.rx = axis(st.rjoy_h);
        p.ry = -axis(st.rjoy_v);
        if (p.ly > 32767) p.ly = 32767;
        if (p.ry > 32767) p.ry = 32767;
    }
    if (s_press && (st.mode & 0x0F) >= 9) {   /* режим тиску (0x79): 12 байтів тиску після стіків */
        p.lt = st.l2_p;
        p.rt = st.r2_p;
    } else {
        p.lt = (b & PAD_L2) ? 255 : 0;
        p.rt = (b & PAD_R2) ? 255 : 0;
    }
    if (b & PAD_UP) p.buttons |= 0x0001;
    if (b & PAD_DOWN) p.buttons |= 0x0002;
    if (b & PAD_LEFT) p.buttons |= 0x0004;
    if (b & PAD_RIGHT) p.buttons |= 0x0008;
    if (b & PAD_START) p.buttons |= 0x0010;
    if (b & PAD_SELECT) p.buttons |= 0x0020;
    if (b & PAD_L3) p.buttons |= 0x0040;
    if (b & PAD_R3) p.buttons |= 0x0080;
    if (b & PAD_L1) p.buttons |= 0x0100;
    if (b & PAD_R1) p.buttons |= 0x0200;
    if (b & PAD_L2) p.buttons |= GM_PAD_L2;   /* цифрові L2/R2 — для розкладки PS (padmap_core.c) */
    if (b & PAD_R2) p.buttons |= GM_PAD_R2;
    if (b & PAD_CROSS) p.buttons |= 0x1000;
    if (b & PAD_CIRCLE) p.buttons |= 0x2000;
    if (b & PAD_SQUARE) p.buttons |= 0x4000;
    if (b & PAD_TRIANGLE) p.buttons |= 0x8000;
    gm_pad = p;
    if (s_step == 3 && (s_rumble_big != s_rumble_sent_big || s_rumble_small != s_rumble_sent_small)) {
        char act[6] = { (char)s_rumble_small, (char)s_rumble_big, 0, 0, 0, 0 };
        if (padSetActDirect(0, 0, act) == 1) { s_rumble_sent_big = s_rumble_big; s_rumble_sent_small = s_rumble_small; }
    }
}
