/*
 * hm_audio.c — підготовка звуку гри для SPU2 (R7): WAV ефектів → банк ADPCM, PCM музики 44.1 → 48 кГц без стиснення.
 * Запускає tools/gmlc/pack_audio.py; формати — src/platform/snd/snd_format.h.
 *
 *   hm_audio sfx СПИСОК банк.bin       — СПИСОК: рядки «індекс мБ ефекти разово цикл файл.wav»; count — найбільший індекс + 1
 *   hm_audio sfx-updated СПИСОК банк.bin — те саме з рівнями Updated (D-88, типово): моно −3.01 дБ, стерео 0; повтор звуку обриває попередній
 *   hm_audio song вихід.hms < пісня.ogg — Ogg Vorbis 44100 Гц стерео (декодер stb_vorbis.c) або сирий PCM s16le стерео 44100 Гц
 *   hm_audio pcm вихід.raw < пісня.ogg — лише декодер (s16le), для тестів
 *   hm_audio render in.wav ефекти out.raw — лише модель синтезатора оригіналу (s16 стерео 22050), для тестів
 *   hm_audio fir                       — компенсація інтерполятора SPU2: частота, інтерполятор, разом (дБ)
 *
 * Модель оригіналу (docs/GM7_RUNNER.md, розділ 12; виміряно на справжньому DirectMusic):
 *   - синтезатор 22050 Гц; джерело 44100 — кожен другий відлік без фільтра (накладання спектра — частина звучання);
 *   - моно → 0.4414 (−7.10 дБ) на канал, стерео → 0.6235 (−4.10 дБ); гучність ресурсу — соті децибела;
 *   - chorus / flanger — DMO DirectSound з типовими параметрами.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "../../src/platform/snd/snd_format.h"
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include "stb_vorbis.c"
#undef L   /* stb_vorbis.c лишає ці макроси після себе */
#undef C
#undef R

#define PI 3.14159265358979323846
#define SYNTH_RATE 22050
#define GAIN_MONO   0.4414   /* −7.10 дБ, вимір */
#define GAIN_STEREO 0.6235   /* −4.10 дБ, вимір */
/* Updated (OpenAL, D-88): вимір tools/audio/win/openal_level.cs — моно −3.01 дБ на канал, стерео 0 дБ */
#define UPD_MONO    0.7071
#define UPD_STEREO  1.0
static int s_upd;   /* команда sfx-updated */
#define PEAK 30000.0         /* пік відліків після нормування: запас на похибку ADPCM */

static void die(const char *m, const char *a) { fprintf(stderr, "hm_audio: %s %s\n", m, a ? a : ""); exit(1); }
static void *xalloc(size_t n) { void *p = calloc(1, n ? n : 1); if (!p) die("немає пам'яті", 0); return p; }

/* ---------------- інтерполятор SPU2 і його компенсація ---------------- */
#define FIR_M 16
#define FIR_N (2 * FIR_M + 1)
#define COMP_MAX_NU 0.35   /* повна компенсація до 0.35 частоти джерела (7.7 кГц для ефектів), вище — сталий підйом */
static double s_gauss[512], s_fir[FIR_N];

/* Таблиця 4-точкового гаусового інтерполятора SPU (nocash, Near); s_gauss[511 − n] — відстань n / 256 відліку */
static void gauss_init(void) {
    double sum = 0;
    int n;
    for (n = 0; n < 512; n++) {
        double k = 0.5 + n, s = sin(PI * k * 2.048 / 1024), t = (cos(PI * k * 2.0 / 1023) - 1) * 0.50, u = (cos(PI * k * 4.0 / 1023) - 1) * 0.08;
        s_gauss[511 - n] = s * (t + u + 1.0) / k;
    }
    for (n = 0; n < 512; n++) sum += s_gauss[n];
    for (n = 0; n < 512; n++) s_gauss[n] *= 128.0 / sum;
}
/* середній (за фазами) коефіцієнт передачі на частоті nu (частка частоти джерела), G(0) = 1 */
static double gauss_gain(double nu) {
    double g = 0;
    int n;
    for (n = 0; n < 512; n++) g += s_gauss[511 - n] * cos(2 * PI * nu * (n + 0.5) / 256);
    return g / 128;
}
static double fir_gain(double nu) {
    double g = s_fir[FIR_M];
    int k;
    for (k = 1; k <= FIR_M; k++) g += 2 * s_fir[FIR_M + k] * cos(2 * PI * nu * k);
    return g;
}
static void fir_init(void) {
    enum { NF = 2048 };
    double sum = 0;
    int k, j;
    gauss_init();
    for (k = 0; k <= FIR_M; k++) {
        double c = 0, w = 0.5 + 0.5 * cos(PI * k / (FIR_M + 1));
        for (j = 0; j <= NF; j++) {
            double nu = 0.5 * j / NF, h = 1.0 / gauss_gain(nu < COMP_MAX_NU ? nu : COMP_MAX_NU);
            c += h * cos(2 * PI * nu * k) * ((j == 0 || j == NF) ? 0.5 : 1.0) / NF;
        }
        s_fir[FIR_M + k] = s_fir[FIR_M - k] = c * w;
    }
    for (k = 0; k < FIR_N; k++) sum += s_fir[k];
    for (k = 0; k < FIR_N; k++) s_fir[k] /= sum;
}
/* wrap — цикл (sound_loop): сусідами краю є інший кінець */
static double *fir_apply(const double *x, long n, int wrap) {
    double *y = (double *)xalloc((size_t)n * sizeof *y);
    long i;
    int k;
    for (i = 0; i < n; i++) {
        double s = 0;
        for (k = -FIR_M; k <= FIR_M; k++) {
            long j = i + k;
            if (j < 0 || j >= n) { if (!wrap || n == 0) continue; j = ((j % n) + n) % n; }
            s += s_fir[FIR_M + k] * x[j];
        }
        y[i] = s;
    }
    return y;
}

/* ---------------- ADPCM ---------------- */
static const int F0[5] = { 0, 60, 115, 98, 122 }, F1[5] = { 0, 0, -52, -55, -60 };
static int clamp16(int v) { return v < -32768 ? -32768 : v > 32767 ? 32767 : v; }
/* nf — скільки фільтрів дозволено (1 — лише без передбачення: перший блок не залежить від попередніх відліків, тож цикл
 * і повторний старт голосу декодуються однаково) */
static void enc_block(const short *x, int *h1, int *h2, int nf, unsigned char *out, int flags) {
    double best = 1e300;
    int f, bf = 0, bs = 0, b1 = 0, b2 = 0, i;
    unsigned char bq[28];
    memset(bq, 0, sizeof bq);
    for (f = 0; f < nf; f++) {
        int p1 = *h1, p2 = *h2, m = 0, sh = 12, s;
        for (i = 0; i < 28; i++) {
            int r = abs(x[i] - ((p1 * F0[f] + p2 * F1[f] + 32) >> 6));
            if (r > m) m = r;
            p2 = p1; p1 = x[i];
        }
        while (sh > 0 && m > (7 << (12 - sh)) + (1 << (12 - sh)) / 2) sh--;
        for (s = sh > 0 ? sh - 1 : 0; s <= sh + 1 && s <= 12; s++) {
            int q1 = *h1, q2 = *h2, st = 1 << (12 - s);
            double e = 0;
            unsigned char q[28];
            for (i = 0; i < 28 && e < best; i++) {
                int pr = (q1 * F0[f] + q2 * F1[f] + 32) >> 6, d = x[i] - pr, c, v;
                c = d >= 0 ? (d + st / 2) / st : -((-d + st / 2) / st);
                c = c < -8 ? -8 : c > 7 ? 7 : c;
                v = clamp16(pr + c * st);
                e += (double)(x[i] - v) * (x[i] - v);
                q[i] = (unsigned char)(c & 15);
                q2 = q1; q1 = v;
            }
            if (e < best) { best = e; bf = f; bs = s; b1 = q1; b2 = q2; memcpy(bq, q, sizeof bq); }
        }
    }
    out[0] = (unsigned char)(bf << 4 | bs);
    out[1] = (unsigned char)flags;
    for (i = 0; i < 14; i++) out[2 + i] = (unsigned char)(bq[2 * i] | bq[2 * i + 1] << 4);
    *h1 = b1; *h2 = b2;
}
static short to16(double v) { return (short)clamp16((int)floor(v + 0.5)); }
/* блок b сигналу x[n]; за кінцем — тиша або (wrap) початок */
static void get_block(const double *x, long n, double g, long b, int wrap, short *o) {
    int i;
    for (i = 0; i < 28; i++) {
        long j = b * 28 + i;
        if (j >= n) { if (!wrap) { o[i] = 0; continue; } j %= n; }
        o[i] = to16(x[j] * g);
    }
}
/* Цикл без стику: довжину доводимо до цілого числа блоків, рівномірно розтягуючи останні span відліків на ≤ 27; сусіди краю — з початку. Решта сигналу — без змін. */
static double *loop_fit(double *x, long *n, long span) {
    long pad = (28 - *n % 28) % 28, n0, i, j;
    double *y;
    if (!pad) return x;
    if (span > *n) span = *n;
    n0 = *n - span;
    y = (double *)xalloc((size_t)(*n + pad) * sizeof *y);
    memcpy(y, x, (size_t)n0 * sizeof *y);
    for (j = 0; j < span + pad; j++) {
        double t = n0 + (double)j * span / (span + pad), a, v = 0;
        long b = (long)floor(t);
        a = t - b;
        if (a < 1e-9) { y[n0 + j] = x[b]; continue; }
        for (i = -15; i <= 16; i++) {   /* sinc × Ханн, 32 точки */
            double d = i - a;
            v += x[((b + i) % *n + *n) % *n] * sin(PI * d) / (PI * d) * (0.5 + 0.5 * cos(PI * d / 16.5));
        }
        y[n0 + j] = v;
    }
    *n += pad;
    free(x);
    return y;
}
static double peak_of(const double *x, long n) { double m = 0; long i; for (i = 0; i < n; i++) if (fabs(x[i]) > m) m = fabs(x[i]); return m; }

/* ---------------- WAV і модель синтезатора ---------------- */
typedef struct { double *l, *r; long n; int stereo; } Sig;
static unsigned rd32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24; }

static Sig synth_wav(const char *path) {
    FILE *f = fopen(path, "rb");
    unsigned char *d, *pcm = 0;
    long n, p = 12, nb = 0, i, k, step;
    int ch = 0, bits = 0;
    unsigned rate = 0;
    Sig s;
    if (!f) die("немає файлу", path);
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    d = (unsigned char *)xalloc((size_t)n + 8);
    if ((long)fread(d, 1, (size_t)n, f) != n || n < 44 || memcmp(d, "RIFF", 4)) die("не WAV:", path);
    fclose(f);
    while (p + 8 <= n) {
        long c = (long)rd32(d + p + 4);
        if (!memcmp(d + p, "fmt ", 4)) { ch = d[p + 10]; rate = rd32(d + p + 12); bits = d[p + 22]; if ((d[p + 8] | d[p + 9] << 8) != 1) die("не PCM:", path); }
        if (!memcmp(d + p, "data", 4)) { pcm = d + p + 8; nb = c < n - p - 8 ? c : n - p - 8; }
        p += 8 + c + (c & 1);
    }
    if (!pcm || bits != 16 || (ch != 1 && ch != 2) || (rate != 44100 && rate != 22050)) die("непідтримуваний формат:", path);
    step = rate / SYNTH_RATE;
    n = nb / 2 / ch;
    s.n = (n + step - 1) / step;
    s.stereo = ch == 2;
    s.l = (double *)xalloc((size_t)s.n * sizeof(double));
    s.r = (double *)xalloc((size_t)s.n * sizeof(double));
    for (i = 0; i < s.n; i++)
        for (k = 0; k < 2; k++) {
            const unsigned char *q = pcm + (i * step * ch + (ch == 2 ? k : 0)) * 2;
            (k ? s.r : s.l)[i] = (short)(q[0] | q[1] << 8);
        }
    free(d);
    return s;
}

/* DMO chorus / flanger з типовими параметрами (DirectSound): затримка = (delay мс + 2 відліки) ± delay · depth / 2 · sin(LFO), лінійна
 * інтерполяція; зворотний зв'язок — з фіксованої затримки ⌊delay⌋ + 2; вихід 50 / 50. Модель звірено з виходом самих DMO (docs/GM7_RUNNER.md).
 * DEVIATION(D-84): фаза LFO — від початку звуку; в оригіналі LFO йде безперервно, і фаза кожного програвання випадкова. */
static void effect(Sig *s, double delay_ms, double depth, double fb, double freq, double phase_r, int dry_delay, long tail) {
    long n = s->n + tail, i;
    int c;
    double d0 = delay_ms * SYNTH_RATE / 1000.0;
    long dfb = (long)d0 + 2;
    for (c = 0; c < 2; c++) {
        double *x = c ? s->r : s->l, *line = (double *)xalloc((size_t)n * sizeof *line), *o = (double *)xalloc((size_t)n * sizeof *o);
        for (i = 0; i < n; i++) {
            double in = i < s->n ? x[i] : 0, t = i - (d0 + 2.0 + d0 * depth * 0.5 * sin(2 * PI * freq * i / SYNTH_RATE + (c ? phase_r : 0)));
            long j = (long)floor(t);
            double a = t - j, w = (j >= 0 ? line[j] * (1 - a) : 0) + (j + 1 >= 0 ? line[j + 1] * a : 0), dry;
            line[i] = in + (i >= dfb ? fb * line[i - dfb] : 0);   /* зворотний зв'язок — з фіксованої затримки, LFO на нього не діє */
            dry = i >= dry_delay && i - dry_delay < s->n ? x[i - dry_delay] : 0;
            o[i] = 0.5 * dry + 0.5 * w;
        }
        free(line); free(x);
        if (c) s->r = o; else s->l = o;
    }
    s->n = n;
    s->stereo = 1;
}
static double apply_fx(Sig *s, int fx, const char *path) {   /* повертає рівень синтезатора: він визначається файлом, а не ефектом */
    double g = s_upd ? (s->stereo ? UPD_STEREO : UPD_MONO) : s->stereo ? GAIN_STEREO : GAIN_MONO;
    if (fx & ~5) die("непідтримуваний ефект:", path);
    if (fx & 1) effect(s, 16.0, 0.10, 0.25, 1.1, PI / 2, 0, 1600);
    if (fx & 4) effect(s, 2.0, 1.00, -0.50, 0.25, 0, 2, 400);
    return g;
}

/* ---------------- банк ефектів ---------------- */
static unsigned char *s_data;
static unsigned s_size, s_cap;
static unsigned emit(const double *x, long n, double g, int loop, unsigned blocks) {
    unsigned need = (blocks + (loop ? 0 : 1)) * 16, b, off, k;
    int h1 = 0, h2 = 0;
    short pcm[28];
    unsigned char *o = (unsigned char *)xalloc(need);
    for (b = 0; b < blocks; b++) {
        get_block(x, n, g, (long)b, loop, pcm);
        enc_block(pcm, &h1, &h2, b ? 5 : 1, o + b * 16, loop ? (b == 0 ? 4 : 0) | 2 | (b + 1 == blocks ? 1 : 0) : 0);
    }
    if (!loop) o[blocks * 16 + 1] = 1;   /* блок тиші: останні відліки даних встигають вийти з буфера інтерполятора */
    for (k = 0; k + need <= s_size; k += 16) if (!memcmp(s_data + k, o, need)) { free(o); return k; }   /* однакові звуки — один раз */
    while (s_size + need > s_cap) { s_cap = s_cap ? s_cap * 2 : 1u << 20; s_data = (unsigned char *)realloc(s_data, s_cap); if (!s_data) die("немає пам'яті", 0); }
    off = s_size;
    memcpy(s_data + off, o, need);
    s_size += need;
    free(o);
    return off;
}

static int cmd_sfx(const char *list, const char *out) {
    FILE *f = fopen(list, "r");
    char line[1024], path[900];
    static SndEntry e[4096];
    SndBankHdr h;
    int idx, mb, fx, once, loop, top = -1, k;
    unsigned pad;
    static const unsigned char zero[64];
    if (!f) die("немає списку", list);
    fir_init();
    for (k = 0; k < 4096; k++) { memset(&e[k], 0, sizeof e[k]); e[k].once_l = e[k].once_r = e[k].loop_l = e[k].loop_r = SND_NONE; }
    while (fgets(line, sizeof line, f)) {
        Sig s;
        double *l, *r, *ll, *lr, pk, g, lev, v;
        long ln;
        if (sscanf(line, "%d %d %d %d %d %899[^\n]", &idx, &mb, &fx, &once, &loop, path) != 6 || idx < 0 || idx >= 4096) die("рядок списку:", line);
        s = synth_wav(path);
        e[idx].samples = (unsigned)s.n;
        lev = apply_fx(&s, fx, path);
        l = fir_apply(s.l, s.n, loop && !once);
        r = fir_apply(s.r, s.n, loop && !once);
        ll = lr = 0;
        ln = s.n;
        if (loop) {
            long n2 = s.n;
            ll = loop_fit(fir_apply(s.l, s.n, 1), &ln, s.n);
            lr = loop_fit(fir_apply(s.r, s.n, 1), &n2, s.n);
        }
        pk = peak_of(l, s.n);
        if (s.stereo && peak_of(r, s.n) > pk) pk = peak_of(r, s.n);
        g = pk > 0 ? PEAK / pk : 1.0;
        v = SND_VOL_MAX * SND_HEADROOM * lev * pow(10.0, mb / 2000.0) / g;
        if (v > SND_VOL_MAX) {   /* рівень — точний, а викиди компенсації (їх згладив би інтерполятор) обріже emit: sndBigExplosion, 4 відліки з 203 тисяч */
            g *= v / SND_VOL_MAX;
            v = SND_VOL_MAX;
            if (pk * g > 1.2 * 32767) die("гучність поза шкалою:", path);
        }
        e[idx].blocks = (unsigned)((s.n + 27) / 28);
        e[idx].pitch = (unsigned short)floor(SYNTH_RATE * 4096.0 / 48000.0 + 0.5);
        e[idx].vol = (unsigned short)floor(v + 0.5);
        e[idx].flags = (s.stereo ? SND_F_STEREO : 0u) | (s_upd ? SND_F_ONE : 0u);
        if (once) { e[idx].once_l = emit(l, s.n, g, 0, e[idx].blocks); if (s.stereo) e[idx].once_r = emit(r, s.n, g, 0, e[idx].blocks); }
        if (loop) { e[idx].loop_l = emit(ll, ln, g, 1, e[idx].blocks); if (s.stereo) e[idx].loop_r = emit(lr, ln, g, 1, e[idx].blocks); }
        if (idx > top) top = idx;
        free(l); free(r); free(ll); free(lr); free(s.l); free(s.r);
    }
    fclose(f);
    memset(&h, 0, sizeof h);
    h.magic = SND_BANK_MAGIC; h.version = SND_VERSION; h.count = (unsigned)(top + 1); h.spu_rate = 48000;
    h.data_off = ((unsigned)sizeof h + h.count * (unsigned)sizeof e[0] + 63u) & ~63u;
    pad = (64u - s_size % 64u) % 64u;   /* DMA SPU2 — шматками по 64 байти */
    h.data_size = s_size + pad;
    f = fopen(out, "wb");
    if (!f) die("не записати", out);
    fwrite(&h, sizeof h, 1, f);
    fwrite(e, sizeof e[0], h.count, f);
    fwrite(zero, 1, h.data_off - sizeof h - h.count * sizeof e[0], f);
    fwrite(s_data, 1, s_size, f);
    fwrite(zero, 1, pad, f);
    if (fclose(f)) die("не записати", out);
    printf("%u\n", h.data_size);
    return 0;
}

/* ---------------- музика ---------------- */
/* PCM 16 біт 48 кГц — частота блокового входу SPU2. Перетворення 44.1 → 48 кГц — sinc із вікном Кайзера: рівно до 20 кГц, дзеркальний спектр
 * (вище 24.1 кГц) −100 дБ. Пісня — цикл: сусідами краю є інший кінець, а частоту підібрано так, щоб вийшло ціле число блоків по 256
 * відліків (зсув ≤ 128 відліків на пісню: 0.004 % для найкоротшої). */
#define RS_HW 40      /* відліків джерела з кожного боку */
#define RS_OS 2048    /* точок таблиці на відлік */
static double bessel_i0(double x) { double s = 1, t = 1; int k; for (k = 1; k < 60; k++) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; } return s; }
static double *resample(const double *x, long n, long *blocks) {
    static double w[RS_HW * RS_OS + 2];
    long m = (long)floor(n * (48000.0 / 44100.0) / SND_BLK_FRAMES + 0.5), i;
    double *y;
    int k;
    if (m < 1) m = 1;
    *blocks = m;
    m *= SND_BLK_FRAMES;
    for (k = 0; k <= RS_HW * RS_OS + 1; k++) {
        double d = (double)k / RS_OS, u = d / RS_HW;
        w[k] = u < 1 ? (k ? sin(PI * d) / (PI * d) : 1.0) * bessel_i0(10.06 * sqrt(1 - u * u)) / bessel_i0(10.06) : 0;
    }
    y = (double *)xalloc((size_t)m * sizeof *y);
    for (i = 0; i < m; i++) {
        double t = (double)i * n / m, s = 0, sw = 0;
        long b = (long)floor(t);
        for (k = -RS_HW + 1; k <= RS_HW; k++) {
            double p = fabs(b + k - t) * RS_OS, c;
            int q = (int)p;
            long j = b + k;
            if (q > RS_HW * RS_OS) continue;
            c = w[q] + (p - q) * (w[q + 1] - w[q]);
            if (j < 0 || j >= n) j = (j % n + n) % n;
            s += c * x[j];
            sw += c;
        }
        y[i] = s / sw;
    }
    return y;
}
/* Весь stdin: пісня Ogg Vorbis розкодовується, інше — вже PCM. Повертає відліки s16 обох каналів упереміш, *n — їх кількість */
static short *read_pcm(size_t *count) {
    unsigned char *in = 0;
    size_t cap = 0, n = 0, r, m = 0;
    short *o;
    stb_vorbis *v;
    stb_vorbis_info inf;
    float b[2 * 4096];
    int err = 0, k, got;
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    for (;;) {
        if (n + 65536 > cap) { cap = cap ? cap * 2 : 1u << 22; in = (unsigned char *)realloc(in, cap); if (!in) die("немає пам'яті", 0); }
        r = fread(in + n, 1, 65536, stdin);
        if (!r) break;
        n += r;
    }
    if (n < 4 || memcmp(in, "OggS", 4)) { *count = n / 2; return (short *)in; }
    v = stb_vorbis_open_memory(in, (int)n, &err, 0);
    if (!v) { fprintf(stderr, "stb_vorbis: %d\n", err); die("не розкодувати Ogg Vorbis", 0); }
    inf = stb_vorbis_get_info(v);
    if (inf.sample_rate != 44100 || inf.channels != 2) die("пісня мусить бути 44100 Гц стерео", 0);
    cap = (size_t)stb_vorbis_stream_length_in_samples(v) * 2 + 8192;
    o = (short *)xalloc(cap * sizeof *o);
    while ((got = stb_vorbis_get_samples_float_interleaved(v, 2, b, 2 * 4096)) > 0) {
        if (m + (size_t)got * 2 > cap) { cap *= 2; o = (short *)realloc(o, cap * sizeof *o); if (!o) die("немає пам'яті", 0); }
        for (k = 0; k < got * 2; k++) o[m++] = (short)clamp16((int)lrintf(b[k] * 32768.0f));
    }
    if (stb_vorbis_get_error(v) != VORBIS__no_error) die("пошкоджений Ogg Vorbis", 0);
    stb_vorbis_close(v);
    free(in);
    *count = m;
    return o;
}
static int cmd_song(const char *out) {
    short *in, blk[2 * SND_BLK_FRAMES];
    size_t n = 0;
    double *y[2], *x, pk, g;
    long ns, nb = 0, i, b;
    int c;
    unsigned char sec[SND_SONG_DATA];
    SndSongHdr h;
    FILE *f;
    in = read_pcm(&n);
    ns = (long)(n / 2);
    if (ns < 28) die("порожній PCM:", out);
    x = (double *)xalloc((size_t)ns * sizeof *x);
    for (c = 0; c < 2; c++) {
        for (i = 0; i < ns; i++) x[i] = in[2 * i + c];
        y[c] = resample(x, ns, &nb);
    }
    free(in); free(x);
    /* шкала — на всю розрядність (між відліками джерела піки бувають вищі за 32767); рівень повертає гучність входу */
    pk = peak_of(y[0], nb * SND_BLK_FRAMES);
    if (peak_of(y[1], nb * SND_BLK_FRAMES) > pk) pk = peak_of(y[1], nb * SND_BLK_FRAMES);
    g = pk > 0 ? 32767.0 / pk : 1.0;
    if (g < SND_HEADROOM) die("пік удвічі вищий за повну шкалу:", out);
    memset(&h, 0, sizeof h);
    h.magic = SND_SONG_MAGIC; h.version = SND_SONG_VERSION; h.blocks = (unsigned)nb; h.samples = (unsigned)ns; h.rate = 48000;
    h.vol100 = (unsigned)floor(SND_MUS_MAX * SND_HEADROOM / g + 0.5);
    memset(sec, 0, sizeof sec);
    memcpy(sec, &h, sizeof h);
    f = fopen(out, "wb");
    if (!f) die("не записати", out);
    fwrite(sec, 1, sizeof sec, f);
    for (b = 0; b < nb; b++) {
        for (c = 0; c < 2; c++) for (i = 0; i < (long)SND_BLK_FRAMES; i++) blk[c * (int)SND_BLK_FRAMES + i] = to16(y[c][b * SND_BLK_FRAMES + i] * g);
        fwrite(blk, 1, SND_BLK, f);
    }
    if (fclose(f)) die("не записати", out);
    printf("%u %u %u\n", h.blocks, h.samples, h.vol100);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 4 && !strcmp(argv[1], "sfx")) return cmd_sfx(argv[2], argv[3]);
    if (argc == 4 && !strcmp(argv[1], "sfx-updated")) { s_upd = 1; return cmd_sfx(argv[2], argv[3]); }
    if (argc == 3 && !strcmp(argv[1], "song")) return cmd_song(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "pcm")) {
        size_t n = 0;
        short *o = read_pcm(&n);
        FILE *f = fopen(argv[2], "wb");
        if (!f || fwrite(o, sizeof *o, n, f) != n || fclose(f)) die("не записати", argv[2]);
        return 0;
    }
    if (argc == 5 && !strcmp(argv[1], "render")) {
        Sig s = synth_wav(argv[2]);
        FILE *f = fopen(argv[4], "wb");
        long i;
        apply_fx(&s, atoi(argv[3]), argv[2]);
        if (!f) die("не записати", argv[4]);
        for (i = 0; i < s.n; i++) { short o[2]; o[0] = to16(s.l[i]); o[1] = to16(s.r[i]); fwrite(o, 2, 2, f); }
        return fclose(f) ? 1 : 0;
    }
    if (argc == 2 && !strcmp(argv[1], "fir")) {
        int i;
        fir_init();
        for (i = 0; i <= 10; i++) { double nu = i * 0.05; printf("%.2f %.2f %.2f\n", nu, 20 * log10(gauss_gain(nu)), 20 * log10(gauss_gain(nu) * fir_gain(nu))); }
        return 0;
    }
    fprintf(stderr, "hm_audio sfx СПИСОК банк.bin | song вихід.hms < пісня.ogg | render in.wav ефекти out.raw | fir\n");
    return 2;
}
