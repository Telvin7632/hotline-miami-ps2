/*
 * hmsnd.c — модуль IOP: ефекти й музика (R7). Логіка — src/platform/snd/snd_core.c (перевіряється на ПК), тут — SPU2 через libsd, файли через
 * ioman (host:, mass:, cdrom0:) і виклики з EE. EE лише передає команди раз на кадр; музику модуль читає сам.
 *
 * Потоки: виклики EE (38), насос музики (40), читач файла (64 — найнижчий: чекає на мережу чи USB).
 * М'ютекс s_mus — лише музика: копія половини буфера триває мілісекунди й не має затримувати запуск ефектів.
 */
#include "irx_imports.h"

#include "../../snd/snd_core.h"
#include "../../snd/snd_rpc.h"
#include "../../snd/dev_path.h"

IRX_ID("hmsnd", 1, 0);

#define CORES 2
#define SPU_DMA_CH 0
#define MUS_CORE 1
static int s_mus, s_fd = -1, s_ready;
static char s_base[64];
static unsigned char *s_mem;   /* SND_MEM: черга й буфер музики; під час INIT — буфер банку */
static struct { SndBankHdr h; SndEntry e[SND_MAX_IDS]; } s_bank __attribute__((aligned(64)));
static unsigned char s_rpc_buf[256] __attribute__((aligned(64)));
static unsigned char s_reply[64] __attribute__((aligned(64)));
static SifRpcDataQueue_t s_q;
static SifRpcServerData_t s_srv;

/* ---------------- SPU2 ---------------- */
#define V(v) (SD_VOICE((v) / 24, (v) % 24))
static void hw_volume(int v, int l, int r) {
    sceSdSetParam(V(v) | SD_VPARAM_VOLL, l);
    sceSdSetParam(V(v) | SD_VPARAM_VOLR, r);
}
static void hw_voice(int v, unsigned addr, int pitch, int l, int r) {
    hw_volume(v, l, r);
    sceSdSetParam(V(v) | SD_VPARAM_PITCH, pitch);
    sceSdSetAddr(V(v) | SD_VADDR_SSA, addr);
    /* без огинаючої: миттєва атака, повний рівень утримання, миттєве згасання на KOFF (StopEx з прапорцями 0) */
    sceSdSetParam(V(v) | SD_VPARAM_ADSR1, SD_SET_ADSR1(SD_ADSR_AR_LINEARi, 0, 0xf, 0xf));
    sceSdSetParam(V(v) | SD_VPARAM_ADSR2, SD_SET_ADSR2(SD_ADSR_SR_LINEARi, 0x7f, SD_ADSR_RR_LINEARd, 0));
}
static void hw_switch(int reg, const unsigned m[2]) {
    int c;
    for (c = 0; c < CORES; c++) if (m[c]) sceSdSetSwitch(c | reg, m[c]);
}
static void hw_keyon(const unsigned m[2]) { hw_switch(SD_SWITCH_KON, m); }
static void hw_keyoff(const unsigned m[2]) { hw_switch(SD_SWITCH_KOFF, m); }
static void hw_endx(unsigned m[2]) { int c; for (c = 0; c < CORES; c++) m[c] = sceSdGetSwitch(c | SD_SWITCH_ENDX); }
static void hw_write(unsigned spu, const void *d, unsigned n) {
    sceSdVoiceTrans(SPU_DMA_CH, SD_TRANS_WRITE | SD_TRANS_MODE_DMA, (u8 *)d, (u32 *)spu, n);
    sceSdVoiceTransStatus(SPU_DMA_CH, 1);   /* чекати кінця */
}
/* Музика — блоковий вхід ядра 1 (AutoDMA): libsd сам у перериванні перемикає половини й ніколи не зупиняється */
static void hw_stream(void *buf, unsigned half) {
    int r = sceSdBlockTrans(MUS_CORE, SD_TRANS_WRITE | SD_TRANS_LOOP, (u8 *)buf, half * 2, 0);
    if (r < 0) printf("[hmsnd] ERROR block transfer (%d)\n", r);
}
static int hw_stream_half(void) { return (int)(sceSdBlockTransStatus(MUS_CORE, 0) >> 24) & 1; }
static void hw_stream_vol(int l, int r) {
    sceSdSetParam(MUS_CORE | SD_PARAM_BVOLL, l);
    sceSdSetParam(MUS_CORE | SD_PARAM_BVOLR, r);
}
static void spu_setup(void) {
    int c;
    sceSdInit(0);
    for (c = 0; c < CORES; c++) {
        sceSdSetCoreAttr(c | SD_CORE_EFFECT_ENABLE, 0);   /* ревербератор не писатиме в кінець пам'яті, де банк ефектів */
        sceSdSetSwitch(c | SD_SWITCH_KOFF, 0xFFFFFF);
        sceSdSetSwitch(c | SD_SWITCH_PMON, 0);
        sceSdSetSwitch(c | SD_SWITCH_NON, 0);
        sceSdSetSwitch(c | SD_SWITCH_VMIXL, 0xFFFFFF);
        sceSdSetSwitch(c | SD_SWITCH_VMIXR, 0xFFFFFF);
        sceSdSetSwitch(c | SD_SWITCH_VMIXEL, 0);
        sceSdSetSwitch(c | SD_SWITCH_VMIXER, 0);
        sceSdSetParam(c | SD_PARAM_EVOLL, 0);
        sceSdSetParam(c | SD_PARAM_EVOLR, 0);
        sceSdSetParam(c | SD_PARAM_BVOLL, 0);
        sceSdSetParam(c | SD_PARAM_BVOLR, 0);
        /* вихід ядра 0 іде в ядро 1 зовнішнім входом (AVOL) */
        sceSdSetParam(c | SD_PARAM_AVOLL, c ? 0x7FFF : 0);
        sceSdSetParam(c | SD_PARAM_AVOLR, c ? 0x7FFF : 0);
        sceSdSetParam(c | SD_PARAM_MMIX, c ? 0xFFC : 0xFF0);
        sceSdSetParam(c | SD_PARAM_MVOLL, 0x3FFF);
        sceSdSetParam(c | SD_PARAM_MVOLR, 0x3FFF);
    }
}

/* ---------------- файли ---------------- */
static int f_open(const char *rel) {
    char p[160];
    dev_join(p, sizeof p, s_base, rel);
    s_fd = open(p, O_RDONLY);
    if (s_fd < 0) printf("[hmsnd] cannot open %s (%d)\n", p, s_fd);
    return s_fd < 0 ? -1 : 0;
}
static int f_read(void *d, int n) {   /* драйвер може віддавати частинами */
    int got = 0;
    while (got < n) {
        int r = read(s_fd, (u8 *)d + got, n - got);
        if (r <= 0) break;
        got += r;
    }
    return got;
}
static int f_seek(int pos) { return lseek(s_fd, pos, SEEK_SET); }
static void f_close(void) { if (s_fd >= 0) close(s_fd); s_fd = -1; }
static const SndHw s_hw = { hw_voice, hw_volume, hw_keyon, hw_keyoff, hw_endx, hw_write, hw_stream, hw_stream_half, hw_stream_vol, f_open, f_read, f_seek, f_close };

static unsigned now_ms(void) {
    iop_sys_clock_t t;
    u32 s, us;
    GetSystemTime(&t);
    SysClock2USec(&t, &s, &us);
    return s * 1000u + us / 1000u;
}

/* ---------------- потоки ---------------- */
static void pump_thread(void *a) {
    unsigned last = now_ms();
    (void)a;
    for (;;) {
        unsigned t = now_ms();
        if (t - last > snd_stats.pump_gap) snd_stats.pump_gap = t - last;
        last = t;
        WaitSema(s_mus);
        snd_pump();
        SignalSema(s_mus);
        DelayThread(20000);
    }
}
static void reader_thread(void *a) {
    (void)a;
    for (;;) if (!snd_reader()) DelayThread(10000);
}
static int start_thread(void (*fn)(void *), int prio, int stack) {
    iop_thread_t t;
    int id;
    t.attr = TH_C; t.option = 0; t.thread = fn; t.stacksize = stack; t.priority = prio;
    id = CreateThread(&t);
    if (id > 0) StartThread(id, 0);
    return id;
}

static int load_bank(SndInitRes *r) {
    unsigned left, spu = SND_SPU_BANK;
    if (f_open("sfx.bin")) return -1;
    if (f_read(&s_bank.h, sizeof s_bank.h) != sizeof s_bank.h || s_bank.h.magic != SND_BANK_MAGIC || s_bank.h.version != SND_VERSION ||
        s_bank.h.count > SND_MAX_IDS || s_bank.h.data_size > SND_BANK_MAX) { f_close(); return -2; }
    if (f_read(s_bank.e, (int)(s_bank.h.count * sizeof s_bank.e[0])) != (int)(s_bank.h.count * sizeof s_bank.e[0])) { f_close(); return -3; }
    f_seek((int)s_bank.h.data_off);
    for (left = s_bank.h.data_size; left; ) {
        unsigned n = left < SND_MEM ? left : SND_MEM;
        if (f_read(s_mem, (int)n) != (int)n) { f_close(); return -3; }
        hw_write(spu, s_mem, n);
        spu += n; left -= n;
    }
    f_close();
    r->bank_bytes = s_bank.h.data_size;
    return 0;
}

static void *rpc(int fn, void *buf, int size) {
    (void)size;
    if (fn == SND_RPC_INIT) {
        SndInitRes *r = (SndInitRes *)s_reply;
        unsigned t0 = now_ms();
        memset(r, 0, sizeof *r);
        if (!s_ready) {
            memcpy(s_base, ((SndInitArg *)buf)->base, sizeof s_base);
            s_base[sizeof s_base - 1] = 0;
            if (!s_mem) { s_mem = (unsigned char *)AllocSysMemory(ALLOC_FIRST, SND_MEM, 0); if (s_mem) spu_setup(); }
            r->result = s_mem ? load_bank(r) : -4;
            if (r->result == 0) {
                snd_init(&s_hw, s_bank.e, (int)s_bank.h.count, s_mem);
                start_thread(pump_thread, 40, 0x1000);
                start_thread(reader_thread, 64, 0x2000);
                s_ready = 1;
            }
        }
        r->load_ms = now_ms() - t0;
        r->iop_free = QueryTotalFreeMemSize();
        return s_reply;
    }
    if (fn == SND_RPC_CMD && s_ready) {
        const SndPacket *p = (const SndPacket *)buf;
        unsigned k;
        for (k = 0; k < p->n && k < SND_PKT_CMDS; k++) {
            const SndCmd *c = &p->cmd[k];
            if (c->op >= SND_MUSIC_PLAY) {
                WaitSema(s_mus);
                snd_cmd(c->op, c->id, c->val, p->path);
                SignalSema(s_mus);
            } else if (c->op) snd_cmd(c->op, c->id, c->val, 0);
        }
        snd_commit();
        memcpy(s_reply, &snd_stats, sizeof snd_stats);
    }
    return s_reply;
}
static void rpc_thread(void *a) {
    (void)a;
    sceSifInitRpc(0);
    sceSifSetRpcQueue(&s_q, GetThreadId());
    sceSifRegisterRpc(&s_srv, SND_RPC_ID, rpc, s_rpc_buf, 0, 0, &s_q);
    sceSifRpcLoop(&s_q);
}

int _start(int argc, char **argv) {
    iop_sema_t s;
    (void)argc; (void)argv;
    s.attr = 0; s.option = 0; s.initial = 1; s.max = 1;
    s_mus = CreateSema(&s);
    if (s_mus < 0 || start_thread(rpc_thread, 38, 0x1800) <= 0) return MODULE_NO_RESIDENT_END;
    return MODULE_RESIDENT_END;
}
