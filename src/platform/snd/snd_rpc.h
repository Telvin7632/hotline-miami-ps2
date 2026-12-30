/* snd_rpc.h — виклики EE → IOP (snd_ps2.c ↔ iop/hmsnd.c), R7. */
#ifndef SND_RPC_H
#define SND_RPC_H

#define SND_RPC_ID   0x484D5344   /* «HMSD» */
#define SND_RPC_INIT 1            /* SndInitArg → SndInitRes: банк ефектів у пам'ять SPU2 (блокує, доки завантажиться) */
#define SND_RPC_CMD  2            /* SndPacket → SndStats: команди кадру */

#define SND_PKT_CMDS 36
typedef struct { unsigned char op, val; short id; } SndCmd;   /* op — SND_* (snd_core.h); 0 — порожня */
typedef struct {            /* 256 байтів */
    unsigned int n, pad[3];
    char path[96];          /* файл для SND_MUSIC_PLAY (щонайбільше одна на пакет), відносно теки гри */
    SndCmd cmd[SND_PKT_CMDS];
} SndPacket;
typedef struct { char base[64]; } SndInitArg;   /* префікс шляхів: «host:», «mass:/HM/» */
typedef struct { int result; unsigned bank_bytes, load_ms, iop_free; } SndInitRes;   /* 0 — гаразд; −1 немає sfx.bin; −2 не той формат; −3 обрив читання */

#endif
