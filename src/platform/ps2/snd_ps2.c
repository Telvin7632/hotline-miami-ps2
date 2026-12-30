/*
 * snd_ps2.c — звук на PS2, бік EE (R7). Уся робота — на IOP (iop/hmsnd.c): тут команди gm_audio_hook складаються в чергу, а раз на кадр іде
 * один виклик без очікування (SIF_RPC_M_NOWAIT). Якщо попередній ще не завершився, черга чекає наступного кадру.
 */
#include <tamtypes.h>
#include <kernel.h>
#include <sifrpc.h>
#include <delaythread.h>
#include <stdio.h>
#include <string.h>

#include "rt.h"
#include "hm_tail.h"
#include "snd_ps2.h"
#include "../snd/snd_core.h"
#include "../snd/snd_rpc.h"
#include "../snd/dev_path.h"
#include "boot_dev.h"

extern unsigned char hm_irx_libsd[], hm_irx_libsd_end[], hm_irx_hmsnd[], hm_irx_hmsnd_end[];

#define QUEUE 256
typedef struct {
    SifRpcClientData_t cd __attribute__((aligned(64)));
    SndPacket pkt __attribute__((aligned(64)));
    unsigned char reply[64] __attribute__((aligned(64)));
    SndCmd q[QUEUE];
    char path[96];
    int n, on, idle;
    volatile int wait;       /* 1 — банк ще читається, 2 — прочитано: далі on (snd_ps2_flush, головний потік), −1 — звуку не буде */
    const char *argv0;
    unsigned sent, late, lost;   /* викликів; кадрів, коли IOP ще був зайнятий; команд, що не вмістились */
} SndState;
static SndState s_s HM_BSS_TAIL;

static HM_TAIL void audio_hook(int op, int id, int val, const char *file) {
    SndCmd *c;
    if (!s_s.on && (s_s.wait <= 0 || op == GM_AUDIO_PLAY)) return;
    if (op == GM_AUDIO_MUSIC_PLAY) {   /* «…\Hotline.ogg» → «music/Hotline.hms»; у пакеті — один шлях, тож невідправлена попередня пісня зникає */
        const char *b = file, *p;
        int k, n;
        for (k = 0; k < s_s.n; k++) if (s_s.q[k].op == SND_MUSIC_PLAY) s_s.q[k].op = 0;
        for (p = file; *p; p++) if (*p == '\\' || *p == '/') b = p + 1;
        memcpy(s_s.path, "music/", 6);
        for (n = 6; *b && *b != '.' && n < 90; ) s_s.path[n++] = *b++;
        memcpy(s_s.path + n, ".hms", 5);
    }
    if (op == GM_AUDIO_MUSIC_VOL && s_s.n && s_s.q[s_s.n - 1].op == SND_MUSIC_VOL && s_s.q[s_s.n - 1].id == id) s_s.n--;   /* лише остання */
    if (s_s.n == QUEUE) { s_s.lost++; return; }
    c = &s_s.q[s_s.n++];
    c->op = (unsigned char)op; c->val = (unsigned char)val; c->id = (short)id;
}

HM_TAIL void snd_ps2_flush(void) {
    int n, k;
    if (s_s.wait == 2) s_s.wait = 0, s_s.on = 1;
    if (!s_s.on || (s_s.n == 0 && ++s_s.idle < 60)) return;   /* без команд — раз на секунду, заради лічильників */
    if (SifCheckStatRpc(&s_s.cd)) { s_s.late++; return; }
    n = s_s.n < SND_PKT_CMDS ? s_s.n : SND_PKT_CMDS;
    s_s.pkt.n = (unsigned)n;
    memcpy(s_s.pkt.path, s_s.path, sizeof s_s.pkt.path);
    memcpy(s_s.pkt.cmd, s_s.q, (unsigned)n * sizeof s_s.q[0]);
    for (k = n; k < s_s.n; k++) s_s.q[k - n] = s_s.q[k];
    s_s.n -= n;
    s_s.idle = 0;
    s_s.sent++;
    SifCallRpc(&s_s.cd, SND_RPC_CMD, SIF_RPC_M_NOWAIT, &s_s.pkt, sizeof s_s.pkt, s_s.reply, sizeof s_s.reply, 0, 0);
}

HM_TAIL void snd_ps2_log(long frame) {
    const volatile SndStats *t = (const volatile SndStats *)((u32)s_s.reply | 0x20000000u);   /* відповідь пише DMA — повз кеш */
    if (!s_s.on) return;
    printf("[snd] f=%ld plays=%u voices=%u peak=%u steals=%u missing=%u song=%d songs=%u song_err=%u chunks=%u underruns=%u gap=%u sent=%u late=%u lost=%u\n", frame,
           t->plays, t->voices, t->voices_peak, t->steals, t->missing, t->song, t->songs, t->song_errors, t->chunks, t->underruns, t->pump_gap, s_s.sent, s_s.late, s_s.lost);
}

static HM_TAIL int rpc_init(SndInitRes *out) {
    memset(s_s.reply, 0, sizeof s_s.reply);
    if (SifCallRpc(&s_s.cd, SND_RPC_INIT, 0, &s_s.pkt, 64, s_s.reply, sizeof s_s.reply, 0, 0) < 0) return -10;
    memcpy(out, (const void *)((u32)s_s.reply | 0x20000000u), sizeof *out);
    return out->result;
}

HM_TAIL void snd_ps2_open(const char *argv0) {
    char *base = ((SndInitArg *)&s_s.pkt)->base;
    int k;
    memset(&s_s, 0, sizeof s_s);
    s_s.argv0 = argv0;
    if (!dev_base(base, sizeof ((SndInitArg *)0)->base, argv0, 0)) printf("[snd] ERROR path too long: %s\n", argv0);
    boot_irx("libsd", hm_irx_libsd, hm_irx_libsd_end);   /* вже є інший LIBSD — hmsnd візьме його */
    if (!boot_irx("hmsnd", hm_irx_hmsnd, hm_irx_hmsnd_end)) return;
    for (k = 0; k < 100; k++) {
        if (SifBindRpc(&s_s.cd, SND_RPC_ID, 0) < 0) return;
        if (s_s.cd.server) break;
        DelayThread(10000);
    }
    if (!s_s.cd.server) { printf("[snd] ERROR rpc bind timeout\n"); return; }
    s_s.wait = 1;
    gm_audio_hook = audio_hook;
}

HM_TAIL void snd_ps2_bank(void) {
    SndInitRes r;
    const char *argv0 = s_s.argv0;
    char *base = ((SndInitArg *)&s_s.pkt)->base;
    int k, rc, kind = dev_kind(argv0);
    if (!s_s.wait) return;
    rc = rpc_init(&r);
    if (kind == DEV_USB || kind == DEV_OTHER)
        for (k = 1; k < 40 && rc == -1; k++) {   /* флешка з'являється за 1–5 с; їх може бути дві — mass0: і mass1: по черзі */
            DelayThread(250000);
            dev_base(base, sizeof ((SndInitArg *)0)->base, argv0, k & 1);
            rc = rpc_init(&r);
        }
    printf("[snd] init %s rc=%d bank_kb=%u load_ms=%u iop_free_kb=%u\n", base, rc, r.bank_bytes / 1024u, r.load_ms, r.iop_free / 1024u);
    if (rc != 0) { s_s.wait = -1; return; }
    memset(s_s.reply, 0, sizeof s_s.reply);
    FlushCache(0);
    s_s.wait = 2;
}

HM_TAIL void snd_ps2_init(const char *argv0) {
    snd_ps2_open(argv0);
    snd_ps2_bank();
    if (s_s.wait == 2) s_s.wait = 0, s_s.on = 1;
    if (!s_s.on) gm_audio_hook = 0;
}
