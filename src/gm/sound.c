/*
 * sound.c — sound_* GameMaker 7.0 (R7). Саме програвання — платформа (gm_audio_hook), тут — поведінка, яку бачить код гри.
 *
 * Семантика — з раннера (0x57ee54…, 0x489ebc, 0x48a0d8, 0x48a16c) і вимірів DirectMusic тими самими викликами
 * (docs/GM7_RUNNER.md, розділ 12): звичайний звук (kind 0) — вторинний сегмент: кожен sound_play додає ще один голос, попередні не обриває;
 * sound_stop зупиняє всі; sound_isplaying — «чути зараз», тож після sound_play ще ≈ 110 мс повертає 0 і стільки ж — 1 після sound_stop.
 * Від sound_isplaying залежить послідовність випадкових чисел гри (choose(sndGlass1, sndGlass2)), тому час — у кадрах гри, а не з
 * пристрою: запис вводу відтворюється однаково на всіх платформах.
 */
#include "rt.h"
#include "gm_data.h"
#include "hm_tail.h"

void (*gm_audio_hook)(int op, int id, int val, const char *file) HM_BSS_TAIL = 0;
int gm_sound_timing HM_BSS_TAIL = 1;   /* 0 — запис вводу до версії 6: звуку не було, sound_isplaying завжди 0 */

typedef struct { int samples, rate, volume_mb; } SndInfo;
static const SndInfo s_info[] = {
#include "gm_sounds.inc"
};
#define N_INFO ((int)(sizeof s_info / sizeof s_info[0]))

/* Затримка DirectMusic від PlaySegmentEx / StopEx до «чути»: вимір 2026-12-20 (Windows 11): 92…115 мс, медіана 110.7 → 7 кадрів.
 * [?R7] залежить від звукової системи ПК гравця; DEVIATION(D-85): на PS2 звук лунає без неї */
#define SND_LATENCY 7
#define SND_FPS 60
#define SND_FOREVER 0x7FFFFFFFL

/* проміжки «чути» [on, off), за зростанням; сусідні зливаються */
#define MAX_SPAN 4
typedef struct { long on, off; } Span;
static struct { Span s[MAX_SPAN]; int n; } s_play[N_INFO];

static int snd_exists(int i) { return i >= 0 && i < gm_sound_count && i < N_INFO && gm_sound_names[i] != 0; }

static HM_TAIL void snd_start(int i, int loop) {
    long now = gm_state.frame, on = now + SND_LATENCY;
    long len = s_info[i].rate > 0 ? ((long)s_info[i].samples * SND_FPS + s_info[i].rate - 1) / s_info[i].rate : 0;
    long off = loop ? SND_FOREVER : on + len;
    Span *l;
    int k, j = 0;
    for (k = 0; k < s_play[i].n; k++) if (s_play[i].s[k].off > now) s_play[i].s[j++] = s_play[i].s[k];   /* минулі — геть */
    s_play[i].n = j;
    l = j ? &s_play[i].s[j - 1] : 0;
    if (l && (on <= l->off || j == MAX_SPAN)) { if (off > l->off) l->off = off; }
    else { s_play[i].s[j].on = on; s_play[i].s[j].off = off; s_play[i].n = j + 1; }
    if (gm_audio_hook) gm_audio_hook(loop ? GM_AUDIO_LOOP : GM_AUDIO_PLAY, i, 0, 0);
}

#define BI(name) HM_TAIL GMValue gmb_##name(GMCtx *ctx, int argc, const GMValue *argv)
#define IDX(k) (argc > (k) ? gm_round_int(argv[k].r) : -1)

BI(sound_play) {
    int i = IDX(0);
    (void)ctx;
    if (!snd_exists(i)) { gm_runtime_error("sound_play: sound does not exist"); return GM_UNDEF; }
    snd_start(i, 0);
    return GM_UNDEF;
}
BI(sound_loop) {
    int i = IDX(0);
    (void)ctx;
    if (!snd_exists(i)) { gm_runtime_error("sound_loop: sound does not exist"); return GM_UNDEF; }
    snd_start(i, 1);
    return GM_UNDEF;
}
BI(sound_stop) {
    int i = IDX(0), k;
    long end = gm_state.frame + SND_LATENCY;
    (void)ctx;
    if (!snd_exists(i)) { gm_runtime_error("sound_stop: sound does not exist"); return GM_UNDEF; }
    for (k = 0; k < s_play[i].n; k++) if (s_play[i].s[k].off > end) s_play[i].s[k].off = end;
    if (gm_audio_hook) gm_audio_hook(GM_AUDIO_STOP, i, 0, 0);
    return GM_UNDEF;
}
BI(sound_isplaying) {
    int i = IDX(0), k;
    long now = gm_state.frame;
    (void)ctx;
    if (!gm_sound_timing || !snd_exists(i)) return gm_num(0);
    for (k = 0; k < s_play[i].n; k++) if (now >= s_play[i].s[k].on && now < s_play[i].s[k].off) return gm_num(1);
    return gm_num(0);
}
BI(sound_exists) { (void)ctx; return gm_num(snd_exists(IDX(0)) ? (gm_real)1 : (gm_real)0); }
BI(sound_get_name) {   /* 0x48b750: неіснуючий — «<undefined>» */
    GMValue v;
    int i = IDX(0);
    (void)ctx;
    v.r = 0;
    v.s = snd_exists(i) ? gm_sound_names[i] : "<undefined>";
    return v;
}
/* Заміна звуку файлом з теки гри. scrLoadSounds (єдиний виклик) у грі закоментовано; файлів Sounds\*.wav немає — 0, як у раннері без файлу */
BI(sound_replace) { (void)ctx; (void)argc; (void)argv; return gm_num(0); }

/* Моно (D-86, накладка updated_menu.py): пункт меню гучності. Стан — поза global (нумерація глобальних входить у хеші стану) і поза
 * знімком game_save; між запусками — третій рядок volume.dat. */
int gm_menu_mono HM_BSS_TAIL = 1;
static int s_mono HM_BSS_TAIL = 0;
/* DEVIATION(D-89): меню як в Updated (накладка updated_menu.py); 0 — запис вводу до версії 10 (input_record.c) */
int gm_upd_menu HM_BSS_TAIL = 1;
static HM_TAIL int upd_menu(void) { return gm_pad_layout == GM_LAYOUT_PS && gm_upd_menu; }
BI(hm_upd_menu) { (void)ctx; (void)argc; (void)argv; return gm_num(upd_menu() ? (gm_real)1 : (gm_real)0); }
/* рядків у VOLUME: нове меню — MUSIC, SOUND; записи версій 7–9 — ще й BACK; exe — MUSIC, BACK */
BI(hm_vol_items) { (void)ctx; (void)argc; (void)argv; return gm_num(gm_pad_layout == GM_LAYOUT_PS && gm_menu_mono && !upd_menu() ? (gm_real)3 : (gm_real)2); }
BI(hm_mono) {   /* hm_mono() — 0 / 1; hm_mono(x) — задати */
    (void)ctx;
    if (argc) {
        s_mono = IDX(0) != 0;
        if (gm_audio_hook) gm_audio_hook(GM_AUDIO_MONO, 0, s_mono, "");
    }
    return gm_num((gm_real)s_mono);
}
/* Роздільність екрана — пункт OPTIONS (D-90, накладка updated_menu.py). Стан — поза global, як моно; між запусками — четвертий рядок
 * volume.dat: його читає платформа до ввімкнення GS (screen_mode.c), а не гра, — щоб режим не перемикався вже після старту. */
int gm_screen_item HM_BSS_TAIL = -1;
int gm_screen HM_BSS_TAIL = 0;
BI(hm_screen_item) { (void)ctx; (void)argc; (void)argv; return gm_num(gm_screen_item > 0 && upd_menu() ? (gm_real)1 : (gm_real)0); }
BI(hm_screen) { (void)ctx; (void)argc; (void)argv; return gm_num((gm_real)gm_screen); }
BI(hm_screen_next) { (void)ctx; (void)argc; (void)argv; gm_screen = !gm_screen; return gm_num((gm_real)gm_screen); }
