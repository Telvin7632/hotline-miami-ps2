/* snd_core.c — голоси ефектів і буфер музики (snd_core.h). Збирається для IOP (без float і без libc, крім memcpy / memset) і для ПК. */
#include "snd_core.h"

#ifdef _IOP
#include <sysclib.h>
#else
#include <string.h>
#endif

SndStats snd_stats;
static const SndHw *s_hw;
static const SndEntry *s_tab;
static int s_count;
static int s_mono;   /* 1 — обидва канали кожного джерела порівну в обидва виходи: (L + R) / 2 */

/* ---------------- ефекти ---------------- */
/* гучність голосу, що несе лівий (right = 0) чи правий канал стереоджерела */
static int pan_l(int vol, int right) { return s_mono ? vol / 2 : right ? 0 : vol; }
static int pan_r(int vol, int right) { return s_mono ? vol / 2 : right ? vol : 0; }

typedef struct { int snd, vl, vr, loop; unsigned seq; } Inst;   /* vl < 0 — вільний запис */
static Inst s_inst[SND_VOICES];
static unsigned char s_used[SND_VOICES];
static unsigned s_seq, s_on[2], s_off[2], s_fresh[2];   /* s_fresh — запущені останнім commit: ENDX ще може бути від попереднього звуку */

static void mask_set(unsigned m[2], int v) { m[v / 24] |= 1u << (v % 24); }
static int mask_has(const unsigned m[2], int v) { return (m[v / 24] >> (v % 24)) & 1u; }

static void inst_free(Inst *in) {
    s_used[in->vl] = 0;
    if (in->vr >= 0) s_used[in->vr] = 0;
    in->vl = -1;
}
static void inst_kill(Inst *in) {
    int k, v[2];
    v[0] = in->vl; v[1] = in->vr;
    for (k = 0; k < 2; k++)
        if (v[k] >= 0) { mask_set(s_off, v[k]); s_on[v[k] / 24] &= ~(1u << (v[k] % 24)); }
    inst_free(in);
}
static void reap(void) {   /* звільнити голоси, що дограли */
    unsigned e[2];
    int k;
    s_hw->endx(e);
    for (k = 0; k < SND_VOICES; k++) {
        Inst *in = &s_inst[k];
        if (in->vl < 0 || in->loop || mask_has(s_on, in->vl) || mask_has(s_fresh, in->vl)) continue;
        if (mask_has(e, in->vl) && (in->vr < 0 || mask_has(e, in->vr))) inst_free(in);
    }
}
static int free_voices(void) {
    int v, n = 0;
    for (v = 0; v < SND_VOICES; v++) if (!s_used[v]) n++;
    return n;
}
static int take_voice(void) {
    int v;
    for (v = 0; v < SND_VOICES; v++) if (!s_used[v]) { s_used[v] = 1; return v; }
    return -1;
}
static void sfx_start(int id, int loop) {
    const SndEntry *e = (id >= 0 && id < s_count) ? &s_tab[id] : 0;
    unsigned l = e ? (loop ? e->loop_l : e->once_l) : SND_NONE, r = e ? (loop ? e->loop_r : e->once_r) : SND_NONE;
    int need = r != SND_NONE ? 2 : 1, k;
    Inst *in = 0;
    if (l == SND_NONE) { snd_stats.missing++; return; }
    if (e->flags & SND_F_ONE)
        for (k = 0; k < SND_VOICES; k++) if (s_inst[k].vl >= 0 && s_inst[k].snd == id) inst_kill(&s_inst[k]);
    while (free_voices() < need) {   /* голосів бракує: витіснити найстаріший звук без циклу (в оригіналі — 64 голоси на кожен звук) */
        Inst *old = 0;
        for (k = 0; k < SND_VOICES; k++)
            if (s_inst[k].vl >= 0 && !s_inst[k].loop && (!old || (int)(s_inst[k].seq - old->seq) < 0)) old = &s_inst[k];
        if (!old) return;
        inst_kill(old);
        snd_stats.steals++;
    }
    for (k = 0; k < SND_VOICES; k++) if (s_inst[k].vl < 0) { in = &s_inst[k]; break; }
    if (!in) return;
    in->snd = id; in->loop = loop; in->seq = s_seq++;
    in->vl = take_voice();
    in->vr = need == 2 ? take_voice() : -1;
    if (need == 2) s_hw->voice(in->vl, SND_SPU_BANK + l, e->pitch, pan_l(e->vol, 0), pan_r(e->vol, 0));
    else s_hw->voice(in->vl, SND_SPU_BANK + l, e->pitch, e->vol, e->vol);
    mask_set(s_on, in->vl);
    if (in->vr >= 0) { s_hw->voice(in->vr, SND_SPU_BANK + r, e->pitch, pan_l(e->vol, 1), pan_r(e->vol, 1)); mask_set(s_on, in->vr); }
    snd_stats.plays++;
}

/* ---------------- музика ---------------- */
/* Запит і стан розділені номером s_want_seq: команда лише змінює запит, файл відкриває читач, дані подає насос. */
static char s_path[2][96];              /* шлях запиту; половина, яку читає читач, під час запису не змінюється */
static volatile unsigned s_want_seq;    /* зростає з кожною зміною запиту; 0 — ще нічого */
static volatile int s_want_on, s_want_loop;
static int s_song_id, s_song_vol, s_paused;
static unsigned char *s_fifo, *s_buf;            /* черга; буфер із двох половин, який грає залізо */
static volatile unsigned s_fifo_w, s_fifo_r;     /* подано читачем / забрано насосом, у шматках */
static volatile unsigned s_rd_seq;               /* запит, дані якого зараз у черзі */
static volatile int s_rd_ok, s_rd_eof;           /* файл відкрито; даних більше не буде (кінець пісні без циклу або обрив читання) */
static SndSongHdr s_hdr;
static unsigned s_rd_blk;                        /* читач: наступний блок пісні */
static unsigned s_play_seq;                      /* насос: запит, що грає (0 — тиша) */
static int s_half, s_drain, s_wait;

static void music_vol(void) {
    int v = s_paused ? 0 : (int)s_hdr.vol100 * s_song_vol / 100;
    s_hw->stream_vol(v, v);
}
/* Тиша одразу: гучність 0. Буфер стирається, а наступна пісня почнеться не раніше, ніж за два виклики насоса: залізо тримає в собі ще
 * два блоки (11 мс) старої. */
static void music_silence(void) {
    if (!s_play_seq) return;
    s_hw->stream_vol(0, 0);
    memset(s_buf, 0, 2u * SND_CHUNK);
    s_play_seq = 0;
    s_wait = 2;
    snd_stats.song = 0;
}

void snd_init(const SndHw *hw, const SndEntry *table, int count, void *mem) {
    int k;
    s_hw = hw; s_tab = table; s_count = count;
    s_fifo = (unsigned char *)mem; s_buf = s_fifo + SND_CHUNKS * SND_CHUNK;
    memset(&snd_stats, 0, sizeof snd_stats);
    memset(s_used, 0, sizeof s_used);
    for (k = 0; k < SND_VOICES; k++) s_inst[k].vl = -1;
    s_seq = 0; s_mono = 0;
    for (k = 0; k < 2; k++) s_on[k] = s_off[k] = s_fresh[k] = 0;
    s_want_seq = 0; s_want_on = 0; s_rd_seq = 0; s_rd_ok = 0; s_rd_eof = 0; s_fifo_w = s_fifo_r = 0; s_play_seq = 0; s_song_id = 0; s_paused = 0;
    s_half = 0; s_wait = 0;
    memset(s_buf, 0, 2u * SND_CHUNK);
    s_hw->stream_vol(0, 0);
    s_hw->stream(s_buf, SND_CHUNK);
}

void snd_cmd(int op, int id, int val, const char *path) {
    int k;
    switch (op) {
    case SND_PLAY: case SND_LOOP: reap(); sfx_start(id, op == SND_LOOP); break;
    case SND_STOP:
        for (k = 0; k < SND_VOICES; k++) if (s_inst[k].vl >= 0 && s_inst[k].snd == id) inst_kill(&s_inst[k]);
        break;
    case SND_MUSIC_PLAY:   /* bgm_Play: з початку; гучність нового потоку BASS — 100 */
        music_silence();
        for (k = 0; path && path[k] && k < 95; k++) s_path[(s_want_seq + 1) & 1][k] = path[k];
        s_path[(s_want_seq + 1) & 1][k] = 0;
        s_want_loop = val; s_want_on = 1; s_paused = 0;
        s_song_id = id; s_song_vol = 100;
        s_want_seq++;
        break;
    /* решта — лише для поточної пісні: sxeasy_play вивантажує попередню вже після запуску нової */
    case SND_MUSIC_STOP: if (id == s_song_id) { music_silence(); s_want_on = 0; s_song_id = 0; s_want_seq++; } break;
    case SND_MUSIC_VOL: if (id == s_song_id) { s_song_vol = val; if (s_play_seq) music_vol(); } break;
    case SND_MONO:   /* ефекти — одразу, й ті, що вже грають */
        s_mono = val != 0;
        for (k = 0; k < SND_VOICES; k++) {
            const Inst *in = &s_inst[k];
            if (in->vl < 0 || in->vr < 0) continue;
            s_hw->volume(in->vl, pan_l(s_tab[in->snd].vol, 0), pan_r(s_tab[in->snd].vol, 0));
            s_hw->volume(in->vr, pan_l(s_tab[in->snd].vol, 1), pan_r(s_tab[in->snd].vol, 1));
        }
        break;   /* музика — з наступної половини буфера: насос зводить канали під час копіювання */
    case SND_MUSIC_PAUSE: case SND_MUSIC_RESUME:
        if (id != s_song_id) break;
        s_paused = op == SND_MUSIC_PAUSE;   /* те, що вже в буфері (до 0.34 с), на паузі губиться; у Hotline Miami паузи музики немає */
        if (s_play_seq) music_vol();
        break;
    }
}

void snd_commit(void) {
    int n = 0, v;
    for (v = 0; v < 2; v++) s_off[v] &= ~s_on[v];   /* витіснений і відразу запущений голос: досить KON */
    if (s_off[0] | s_off[1]) s_hw->keyoff(s_off);
    if (s_on[0] | s_on[1]) s_hw->keyon(s_on);
    for (v = 0; v < 2; v++) { s_fresh[v] = s_on[v]; s_on[v] = s_off[v] = 0; }
    reap();
    for (v = 0; v < SND_VOICES; v++) n += s_used[v];
    snd_stats.voices = (unsigned)n;
    if (snd_stats.voices > snd_stats.voices_peak) snd_stats.voices_peak = snd_stats.voices;
}

static const unsigned char *fifo_at(unsigned k) { return s_fifo + (k % SND_CHUNKS) * SND_CHUNK; }
static void buf_fill(int half, const unsigned char *chunk) {   /* chunk = 0 — тиша */
    unsigned char *d = s_buf + (unsigned)half * SND_CHUNK;
    if (!chunk) { memset(d, 0, SND_CHUNK); return; }
    if (s_mono) {
        const short *s = (const short *)(const void *)chunk;
        short *o = (short *)(void *)d;
        unsigned b, i;
        for (b = 0; b < SND_CHUNK / SND_BLK; b++, s += SND_BLK / 2u, o += SND_BLK / 2u)
            for (i = 0; i < SND_BLK_FRAMES; i++) o[i] = o[SND_BLK_FRAMES + i] = (short)((s[i] + s[SND_BLK_FRAMES + i]) >> 1);
    } else memcpy(d, chunk, SND_CHUNK);
    snd_stats.chunks++;
}

void snd_pump(void) {
    int half = s_hw->stream_half(), flip = half != s_half;
    if (s_play_seq && s_play_seq != s_want_seq) music_silence();
    s_half = half;
    if (!s_play_seq) {
        if (s_wait) { s_wait--; return; }
        /* старт — коли готові два шматки (або вся коротка пісня): перший — у вільну половину, зазвучить, щойно залізо до неї дійде */
        if (!s_want_on || s_rd_seq != s_want_seq || s_paused || s_fifo_w - s_fifo_r < (s_rd_eof ? 1u : 2u)) return;
        buf_fill(!half, fifo_at(s_fifo_r));
        s_fifo_r++;
        s_play_seq = s_want_seq; s_drain = 0;
        music_vol();
        snd_stats.songs++;
        snd_stats.song = s_song_id;
        return;
    }
    if (!flip) return;
    /* залізо перейшло в половину half: друга вільна */
    if (s_paused) buf_fill(!half, 0);
    else if (s_fifo_w != s_fifo_r) { buf_fill(!half, fifo_at(s_fifo_r)); s_fifo_r++; }
    else {
        buf_fill(!half, 0);
        if (!s_rd_eof) snd_stats.underruns++;                              /* файл не встиг: тиша замість старих даних */
        else if (++s_drain > 1) { music_silence(); s_want_on = 0; }        /* пісня без циклу дограла */
    }
}

/* Читач: відкриває файл нового запиту й тримає чергу повною. Повертає 1, якщо зробив крок (є сенс викликати ще раз одразу). */
int snd_reader(void) {
    static unsigned char sec[SND_SONG_DATA] __attribute__((aligned(64)));
    unsigned seq = s_want_seq, off;
    unsigned char *c;
    if (seq != s_rd_seq) {
        if (s_rd_ok) s_hw->close();
        s_rd_ok = 0; s_rd_eof = 0;
        s_fifo_w = s_fifo_r = 0;
        s_rd_blk = 0;
        if (s_want_seq != seq) return 1;   /* поки файл закривався, прийшла нова команда: s_path[seq & 1] уже не про неї («cannot open host:», play26) */
        if (s_want_on) {
            if (s_hw->open(s_path[seq & 1u]) != 0) snd_stats.song_errors++;
            else if (s_hw->read(sec, SND_SONG_DATA) != SND_SONG_DATA || (memcpy(&s_hdr, sec, sizeof s_hdr), s_hdr.magic) != SND_SONG_MAGIC ||
                     s_hdr.version != SND_SONG_VERSION || s_hdr.blocks == 0) { s_hw->close(); snd_stats.song_errors++; }
            else s_rd_ok = 1;
        }
        s_rd_seq = seq;
        return 1;
    }
    if (!s_rd_ok || s_rd_eof || s_fifo_w - s_fifo_r >= SND_CHUNKS) return 0;
    c = s_fifo + (s_fifo_w % SND_CHUNKS) * SND_CHUNK;
    for (off = 0; off < SND_CHUNK; ) {   /* по 16 КБ: між читаннями видно, чи пісню не змінено */
        unsigned n = SND_CHUNK - off, left;
        int got;
        if (s_want_seq != seq) return 1;
        if (s_rd_blk >= s_hdr.blocks) {
            if (!s_want_loop) { memset(c + off, 0, SND_CHUNK - off); s_rd_eof = 1; break; }
            s_hw->seek(SND_SONG_DATA);
            s_rd_blk = 0;
        }
        left = (s_hdr.blocks - s_rd_blk) * SND_BLK;
        if (n > 16384u) n = 16384u;
        if (n > left) n = left;
        got = s_hw->read(c + off, (int)n);
        if (got != (int)n) {   /* обрізаний файл або обрив зв'язку: дограти те, що є */
            if (got < 0) got = 0;
            memset(c + off + got, 0, SND_CHUNK - off - (unsigned)got);
            snd_stats.song_errors++;
            s_rd_eof = 1;
            break;
        }
        off += n;
        s_rd_blk += n / SND_BLK;
    }
    s_fifo_w++;
    return 1;
}
