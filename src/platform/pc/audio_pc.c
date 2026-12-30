/*
 * audio_pc.c — звук на ПК (R7): модель SPU2 (2 МБ пам'яті, 48 голосів ADPCM, гаусів інтерполятор, блоковий вхід ядра 1, 16-бітні суми ядер) під snd_core.c.
 * Звучить так само, як має звучати PS2, і дає змогу перевіряти логіку IOP та підготовлені дані без консолі.
 */
#include "audio_pc.h"
#include "rt.h"
#include "../snd/snd_core.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    unsigned ssa, lsa, nax;
    int on, pitch, voll, volr, sp, h1, h2, flags;
    short hist[3], buf[28];
    int pos;                 /* відлік у buf */
} Voice;
static Voice s_v[SND_VOICES];
static unsigned s_endx[2];
static unsigned char *s_ram;
static short s_gauss[256][4];
static int s_ok;
static char s_dir[200];
static FILE *s_song;
static unsigned char s_mem[SND_MEM] __attribute__((aligned(64)));
/* блоковий вхід: DMA йде на блок попереду виводу, тож половина буфера звільняється, коли її останній блок ще звучить */
static const unsigned char *s_in;
static unsigned s_in_half, s_in_pos, s_in_frame;
static int s_in_vl, s_in_vr;
static short s_in_blk[2][2 * SND_BLK_FRAMES];
static unsigned char *s_bank;

static void gauss_init(void) {   /* та сама таблиця, що в tools/audio/hm_audio.c (nocash, Near) */
    double t[512], sum = 0;
    int n, p;
    for (n = 0; n < 512; n++) {
        double k = 0.5 + n, pi = 3.14159265358979323846;
        t[511 - n] = sin(pi * k * 2.048 / 1024) * ((cos(pi * k * 2.0 / 1023) - 1) * 0.50 + (cos(pi * k * 4.0 / 1023) - 1) * 0.08 + 1.0) / k;
    }
    for (n = 0; n < 512; n++) sum += t[n];
    for (n = 0; n < 512; n++) t[n] *= 0x7f80 * 128 / sum;
    for (p = 0; p < 256; p++) {
        double d = (t[p] + t[p + 256] + t[511 - p] + t[255 - p] - 0x7f80) / 4;
        s_gauss[255 - p][0] = (short)floor(t[p] - d + 0.5); s_gauss[255 - p][1] = (short)floor(t[p + 256] - d + 0.5);
        s_gauss[255 - p][2] = (short)floor(t[511 - p] - d + 0.5); s_gauss[255 - p][3] = (short)floor(t[255 - p] - d + 0.5);
    }
}
static int sat16(int v) { return v < -32768 ? -32768 : v > 32767 ? 32767 : v; }

static void decode(Voice *v) {   /* блок за nax → buf */
    static const int f0[5] = { 0, 60, 115, 98, 122 }, f1[5] = { 0, 0, -52, -55, -60 };
    const unsigned char *b = s_ram + (v->nax & (SND_SPU_SIZE - 16u));
    int f = b[0] >> 4, sh = b[0] & 15, i;
    if (f > 4) f = 4;
    v->flags = b[1];
    if (v->flags & 4) v->lsa = v->nax;
    for (i = 0; i < 28; i++) {
        int q = (b[2 + i / 2] >> ((i & 1) * 4)) & 15, s;
        if (q > 7) q -= 16;
        s = sat16(((q * 4096) >> sh) + ((v->h1 * f0[f] + v->h2 * f1[f] + 32) >> 6));
        v->h2 = v->h1; v->h1 = s;
        v->buf[i] = (short)s;
    }
    v->pos = 0;
}
static int voice_next(int k) {   /* відлік джерела; голос може закінчитись */
    Voice *v = &s_v[k];
    int s;
    if (v->pos == 28) {
        if (v->flags & 1) {
            s_endx[k / 24] |= 1u << (k % 24);
            v->nax = v->lsa;
            if (!(v->flags & 2)) { v->on = 0; return 0; }
        } else v->nax += 16;
        decode(v);
    }
    s = v->buf[v->pos++];
    return s;
}
static void spu_mix(short *out, int frames) {
    int n, k;
    for (n = 0; n < frames; n++) {
        int l[2] = { 0, 0 }, r[2] = { 0, 0 }, ml = 0, mr = 0;
        for (k = 0; k < SND_VOICES; k++) {
            Voice *v = &s_v[k];
            const short *g;
            int s, next;
            if (!v->on) continue;
            g = s_gauss[(v->sp >> 4) & 255];
            next = v->pos < 28 ? v->buf[v->pos] : 0;   /* четвертий відлік вікна; на межі блоку — див. нижче */
            if (v->pos == 28) { next = voice_next(k); if (v->on) v->pos--; }
            s = ((g[0] * v->hist[0]) >> 15) + ((g[1] * v->hist[1]) >> 15) + ((g[2] * v->hist[2]) >> 15) + ((g[3] * next) >> 15);
            l[k / 24] += (s * v->voll) >> 14;
            r[k / 24] += (s * v->volr) >> 14;
            v->sp += v->pitch;
            while (v->sp >= 4096 && v->on) {
                v->sp -= 4096;
                v->hist[0] = v->hist[1]; v->hist[1] = v->hist[2]; v->hist[2] = (short)voice_next(k);
            }
        }
        if (s_in) {
            ml = (s_in_blk[0][s_in_frame] * s_in_vl) >> 15;
            mr = (s_in_blk[0][SND_BLK_FRAMES + s_in_frame] * s_in_vr) >> 15;
            if (++s_in_frame == SND_BLK_FRAMES) {
                s_in_frame = 0;
                memcpy(s_in_blk[0], s_in_blk[1], SND_BLK);
                memcpy(s_in_blk[1], s_in + s_in_pos, SND_BLK);
                s_in_pos = (s_in_pos + SND_BLK) % (2 * s_in_half);
            }
        }
        out[2 * n] = (short)sat16(ml + sat16(l[0]) + sat16(l[1]));
        out[2 * n + 1] = (short)sat16(mr + sat16(r[0]) + sat16(r[1]));
    }
}

static void hw_voice(int k, unsigned addr, int pitch, int l, int r) { s_v[k].ssa = addr; s_v[k].pitch = pitch; s_v[k].voll = l; s_v[k].volr = r; }
static void hw_volume(int k, int l, int r) { s_v[k].voll = l; s_v[k].volr = r; }
static void hw_keyon(const unsigned m[2]) {
    int k;
    for (k = 0; k < SND_VOICES; k++) if ((m[k / 24] >> (k % 24)) & 1u) {
        Voice *v = &s_v[k];
        v->nax = v->lsa = v->ssa; v->h1 = v->h2 = 0; v->sp = 0; v->on = 1;
        v->hist[0] = v->hist[1] = v->hist[2] = 0;
        s_endx[k / 24] &= ~(1u << (k % 24));
        decode(v);
    }
}
static void hw_keyoff(const unsigned m[2]) { int k; for (k = 0; k < SND_VOICES; k++) if ((m[k / 24] >> (k % 24)) & 1u) s_v[k].on = 0; }
static void hw_endx(unsigned m[2]) { m[0] = s_endx[0]; m[1] = s_endx[1]; }
static void hw_write(unsigned spu, const void *d, unsigned n) { if (spu + n <= SND_SPU_SIZE) memcpy(s_ram + spu, d, n); }
static void hw_stream(void *buf, unsigned half) { s_in = (const unsigned char *)buf; s_in_half = half; s_in_pos = s_in_frame = 0; memset(s_in_blk, 0, sizeof s_in_blk); }
static int hw_stream_half(void) { return s_in_pos >= s_in_half; }
static void hw_stream_vol(int l, int r) { s_in_vl = l; s_in_vr = r; }
static int f_open(const char *rel) {
    char p[300];
    snprintf(p, sizeof p, "%s/%s", s_dir, rel);
    s_song = fopen(p, "rb");
    if (!s_song) fprintf(stderr, "[snd] немає %s\n", p);
    return s_song ? 0 : -1;
}
static int f_read(void *d, int n) { return (int)fread(d, 1, (size_t)n, s_song); }
static int f_seek(int pos) { return fseek(s_song, pos, SEEK_SET); }
static void f_close(void) { if (s_song) fclose(s_song); s_song = 0; }
static const SndHw s_hw = { hw_voice, hw_volume, hw_keyon, hw_keyoff, hw_endx, hw_write, hw_stream, hw_stream_half, hw_stream_vol, f_open, f_read, f_seek, f_close };

int au_init(const char *dir) {
    char p[256];
    FILE *f;
    long n;
    const SndBankHdr *h;
    snprintf(s_dir, sizeof s_dir, "%s", dir);
    snprintf(p, sizeof p, "%s/sfx.bin", dir);
    f = fopen(p, "rb");
    if (!f) { fprintf(stderr, "[snd] немає %s — без звуку (make -f Makefile.pc gen)\n", p); return 0; }
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    free(s_bank); free(s_ram);
    s_bank = (unsigned char *)malloc((size_t)n + 1);
    s_ram = (unsigned char *)calloc(1, SND_SPU_SIZE);
    if (!s_bank || !s_ram || (long)fread(s_bank, 1, (size_t)n, f) != n) { fclose(f); return 0; }
    fclose(f);
    h = (const SndBankHdr *)s_bank;
    if (n < (long)sizeof *h || h->magic != SND_BANK_MAGIC || h->version != SND_VERSION || h->data_size > SND_BANK_MAX || (long)(h->data_off + h->data_size) > n) {
        fprintf(stderr, "[snd] %s: не той формат — без звуку (make -f Makefile.pc gen)\n", p);
        return 0;
    }
    memcpy(s_ram + SND_SPU_BANK, s_bank + h->data_off, h->data_size);
    memset(s_v, 0, sizeof s_v);
    gauss_init();
    snd_init(&s_hw, (const SndEntry *)(h + 1), (int)h->count, s_mem);
    s_ok = 1;
    return 1;
}

/* шлях гри «…\Hotline.ogg» → music/Hotline.hms */
static void song_path(const char *file, char *o, size_t cap) {
    const char *b = file, *q;
    size_t n;
    for (q = file; *q; q++) if (*q == '\\' || *q == '/') b = q + 1;
    for (n = 0; b[n] && b[n] != '.'; n++) {}
    snprintf(o, cap, "music/%.*s.hms", (int)(n < 64 ? n : 64), b);
}
void au_hook(int op, int id, int val, const char *file) {
    char p[96];
    if (!s_ok) return;
    p[0] = 0;
    if (op == GM_AUDIO_MUSIC_PLAY) song_path(file ? file : "", p, sizeof p);
    snd_cmd(op, id, val, p);
}
void au_commit(void) { if (s_ok) snd_commit(); }
void au_mix(short *out, int frames) {
    while (frames > 0) {
        int n = frames < 480 ? frames : 480;   /* насос і читач — кожні 10 мс, як потоки IOP */
        if (!s_ok) { memset(out, 0, (size_t)n * 4); }
        else {
            while (snd_reader()) {}
            snd_pump();
            spu_mix(out, n);
        }
        out += 2 * n; frames -= n;
    }
}
void au_print_stats(const char *tag) {
    if (s_ok) printf("%s sound: plays %u, voices peak %u, steals %u, missing %u, songs %u, song errors %u, underruns %u\n", tag, snd_stats.plays,
                     snd_stats.voices_peak, snd_stats.steals, snd_stats.missing, snd_stats.songs, snd_stats.song_errors, snd_stats.underruns);
}

/* ---- --wav ---- */
static FILE *s_wav;
static unsigned long s_wav_n, s_sleep_seen;
int au_wav_open(const char *path) {
    static const unsigned char z[44];
    s_wav = fopen(path, "wb");
    if (s_wav) fwrite(z, 1, sizeof z, s_wav);
    s_wav_n = 0;
    return s_wav != 0;
}
void au_wav_frame(void) {
    static short b[2 * 4800];
    unsigned long slept = gm_sleep_us_total - s_sleep_seen;
    long n = AU_RATE / 60 + (long)(slept / 1000ul * (AU_RATE / 1000));
    if (!s_wav) return;
    s_sleep_seen = gm_sleep_us_total;
    while (n > 0) {
        int k = n < 4800 ? (int)n : 4800;
        au_mix(b, k);
        fwrite(b, 4, (size_t)k, s_wav);   /* ПК — little-endian */
        s_wav_n += (unsigned long)k; n -= k;
    }
}
static void put32(unsigned char *p, unsigned long v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24); }
void au_wav_close(void) {
    unsigned char h[44] = "RIFF....WAVEfmt ";
    if (!s_wav) return;
    put32(h + 4, 36 + s_wav_n * 4);
    put32(h + 16, 16); h[20] = 1; h[22] = 2; put32(h + 24, AU_RATE); put32(h + 28, AU_RATE * 4); h[32] = 4; h[34] = 16;
    memcpy(h + 36, "data", 4); put32(h + 40, s_wav_n * 4);
    fseek(s_wav, 0, SEEK_SET);
    fwrite(h, 1, sizeof h, s_wav);
    fclose(s_wav);
    s_wav = 0;
}
