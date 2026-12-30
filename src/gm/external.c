/*
 * external.c — external_define / external_call: емуляція DLL, які використовує гра.
 *
 *   GMXInput.dll    — геймпад XInput → стан, який заповнює платформа (gm_pad): DualShock 2 / SDL
 *   bgm.dll         — музика (обгортка BASS) → gm_audio_hook (R7), тут — облік стану й контракти
 *   steam, AlienInMiami, vcapture, cleanmem, Oddio — без ефекту (DEVIATION D-47)
 *
 * Контракти взято з обгорток у скриптах гри (bgm_*.gml, dllinit.gml, leftthumb_x.gml ...):
 * функції повертають ненульове значення при успіху; bgm_Error повертає рядок.
 * [?R7] Операції над неіснуючим id (напр. перший bgm_Stop у sxeasy_play) — успіх без ефекту:
 * оригінал не показує помилок при запуску, отже справжній bgm.dll поводився так само.
 */
#include "rt.h"
#include "hm_tail.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

GMPad gm_pad;   /* заповнює платформа щокадру */

void (*gm_music_hook)(const char *op, const char *file, int id) = 0;
void (*gm_rumble_hook)(int ctrl, gm_real left, gm_real right) = 0;

typedef GMValue (*ExtFn)(int argc, const GMValue *argv);
typedef struct { char dll[32]; char name[48]; ExtFn fn; int returns_string; } ExtDef;

#define MAX_EXT 512
static ExtDef s_ext[MAX_EXT];
static int s_next = 1;

static GMValue s_empty_string(void) { GMValue v; v.r = 0; v.s = ""; return v; }

/* ---------------- GMXInput ---------------- */
#define A(k) ((k) < argc ? argv[k].r : (gm_real)0)
/* Код гри бачить стан після розкладки (padmap.c, D-71), а не фізичний gm_pad. */
#define VP (gm_padmap_virtual())
static GMValue x_checkButton(int argc, const GMValue *argv) {
    unsigned m = (unsigned)gm_round_int(A(1));   /* через int: від'ємне дійсне → unsigned напряму — UB */
    return gm_num((gm_real)((VP->buttons & m) != 0));
}
static GMValue x_getButtonState(int argc, const GMValue *argv) { (void)argc; (void)argv; return gm_num((gm_real)VP->buttons); }
static GMValue x_getCtrlState(int argc, const GMValue *argv) { (void)argc; (void)argv; return gm_num((gm_real)gm_pad.connected); }
static GMValue x_leftThumbX(int argc, const GMValue *argv) { (void)argc; (void)argv; return gm_num((gm_real)VP->lx); }
static GMValue x_leftThumbY(int argc, const GMValue *argv) { (void)argc; (void)argv; return gm_num((gm_real)VP->ly); }
static GMValue x_rightThumbX(int argc, const GMValue *argv) { (void)argc; (void)argv; return gm_num((gm_real)VP->rx); }
static GMValue x_rightThumbY(int argc, const GMValue *argv) { (void)argc; (void)argv; return gm_num((gm_real)VP->ry); }
static GMValue x_leftTrigger(int argc, const GMValue *argv) { (void)argc; (void)argv; return gm_num((gm_real)VP->lt); }
static GMValue x_rightTrigger(int argc, const GMValue *argv) { (void)argc; (void)argv; return gm_num((gm_real)VP->rt); }
static GMValue x_setRumble(int argc, const GMValue *argv) {
    if (gm_rumble_hook) gm_rumble_hook((int)A(0), A(1), A(2));
    return gm_num(1);
}

/* ---------------- bgm.dll (музика) ---------------- */
#define MAX_SONGS 64
static struct { char file[96]; int loaded, playing, paused; } s_song[MAX_SONGS];
static int song_by_name(const char *f) {
    int k;
    for (k = 1; k < MAX_SONGS; k++) if (s_song[k].loaded && strcmp(s_song[k].file, f) == 0) return k;
    return 0;
}
static int song_arg(int argc, const GMValue *argv) {   /* ...ById(id) або ...ByFname(name) */
    if (argc && argv[0].s) return song_by_name(argv[0].s);
    return gm_round_int(A(0));
}
static void music(const char *op, int id) {
    if (gm_music_hook) gm_music_hook(op, (id > 0 && id < MAX_SONGS) ? s_song[id].file : "", id);
}
static void audio(int op, int id, int val) { if (gm_audio_hook) gm_audio_hook(op, id, val, s_song[id].file); }
static GMValue b_ok(int argc, const GMValue *argv) { (void)argc; (void)argv; return gm_num(1); }
static GMValue b_load(int argc, const GMValue *argv) {
    const char *f = (argc && argv[0].s) ? argv[0].s : "";
    int k;
    /* bgm_LoadStream щоразу створює новий потік BASS, навіть для того самого файлу: sxeasy_play вантажить і вмикає нову пісню,
     * а потім вивантажує попередню — зі спільним номером це вимкнуло б щойно ввімкнену */
    for (k = 1; k < MAX_SONGS && s_song[k].loaded; k++) {}
    if (k == MAX_SONGS) return gm_num(0);
    memset(&s_song[k], 0, sizeof s_song[k]);
    memcpy(s_song[k].file, f, strlen(f) < sizeof s_song[k].file ? strlen(f) : sizeof s_song[k].file - 1);   /* решта — нулі */
    s_song[k].loaded = 1;
    music("load", k);
    return gm_num((gm_real)k);
}
static GMValue b_play(int argc, const GMValue *argv) {
    int k = song_arg(argc, argv);
    if (k <= 0 || k >= MAX_SONGS || !s_song[k].loaded) return gm_num(0);
    s_song[k].playing = 1; s_song[k].paused = 0;
    music("play", k);
    audio(GM_AUDIO_MUSIC_PLAY, k, argc > 1 && argv[1].r != 0);   /* BASS_ChannelPlay(…, restart) — з початку */
    return gm_num(1);
}
static GMValue b_stop(int argc, const GMValue *argv) {
    int k = song_arg(argc, argv);
    if (k <= 0 || k >= MAX_SONGS || !s_song[k].loaded) return gm_num(1);   /* no-op [?R7] */
    s_song[k].playing = 0;
    music("stop", k);
    audio(GM_AUDIO_MUSIC_STOP, k, 0);
    return gm_num(1);
}
static GMValue b_pause(int argc, const GMValue *argv) {
    int k = song_arg(argc, argv);
    if (k <= 0 || k >= MAX_SONGS || !s_song[k].loaded) return gm_num(1);   /* no-op [?R7] */
    s_song[k].paused = 1; music("pause", k); audio(GM_AUDIO_MUSIC_PAUSE, k, 0); return gm_num(1);
}
static GMValue b_unpause(int argc, const GMValue *argv) {
    int k = song_arg(argc, argv);
    if (k <= 0 || k >= MAX_SONGS || !s_song[k].loaded) return gm_num(1);   /* no-op [?R7] */
    s_song[k].paused = 0; music("unpause", k); audio(GM_AUDIO_MUSIC_RESUME, k, 0); return gm_num(1);
}
static GMValue b_unload(int argc, const GMValue *argv) {
    int k = song_arg(argc, argv);
    if (k <= 0 || k >= MAX_SONGS || !s_song[k].loaded) return gm_num(1);   /* no-op [?R7] */
    music("unload", k); audio(GM_AUDIO_MUSIC_STOP, k, 0); s_song[k].loaded = 0;
    s_song[k].playing = 0; s_song[k].paused = 0;   /* вивантажена пісня не грає (bgm_IsPlaying після Unload) [?R7] */
    return gm_num(1);
}
/* Пісня рівня для Restart у меню паузи (D-73, накладка updated.py): порт запам'ятовує назву пісні, що грає на назві глави, і
 * після Restart вмикає її, якщо зараз грає інша. hm_level_song(id) — запам'ятати; hm_level_song(id, 1) — увімкнути,
 * повертає нове global.currentsong. */
#define LEVEL_SONG (s_song[0].file)   /* місце 0 інакше не використовується: id пісень — від 1 */
HM_TAIL GMValue gmb_hm_level_song(GMCtx *ctx, int argc, const GMValue *argv) {
    int cur = argc ? gm_round_int(A(0)) : 0, k;
    GMValue f, play[2];
    (void)ctx;
    if (cur <= 0 || cur >= MAX_SONGS || !s_song[cur].loaded) cur = 0;
    if (argc < 2) {
        if (cur) memcpy(LEVEL_SONG, s_song[cur].file, sizeof LEVEL_SONG);
        else LEVEL_SONG[0] = 0;
        return GM_UNDEF;
    }
    if (!LEVEL_SONG[0] || (cur && s_song[cur].playing && !strcmp(s_song[cur].file, LEVEL_SONG))) return argv[0];
    f = gm_num((gm_real)cur);
    if (cur) { b_stop(1, &f); if (strcmp(s_song[cur].file, LEVEL_SONG)) b_unload(1, &f); }
    f.s = LEVEL_SONG;
    play[0] = b_load(1, &f);
    play[1] = gm_num(1);   /* цикл — як sxeasy_play */
    k = gm_round_int(play[0].r);
    b_play(2, play);
    return gm_num((gm_real)k);
}
static GMValue b_isplaying(int argc, const GMValue *argv) {
    int k = song_arg(argc, argv);
    return gm_num((gm_real)(k > 0 && k < MAX_SONGS && s_song[k].playing && !s_song[k].paused));
}
static GMValue b_isloaded(int argc, const GMValue *argv) {
    int k = song_arg(argc, argv);
    return gm_num((gm_real)(k > 0 && k < MAX_SONGS && s_song[k].loaded));
}
static GMValue b_zero(int argc, const GMValue *argv) { (void)argc; (void)argv; return gm_num(0); }
/* bgm_SetAttr(пісня, назва, рядок): назва — без урахування регістру (bgm.dll 0x6d741a70), число — atoi (дріб відкидається), гучність 0…100
 * іде в BASS_ChannelSetAttributes; BASS 2.3 типово — лінійна шкала. Інші атрибути гра не задає. */
static HM_TAIL GMValue b_setattr(int argc, const GMValue *argv) {
    const char *a = (argc > 1 && argv[1].s) ? argv[1].s : "", *n = "cvolume";
    int k = song_arg(argc, argv), v;
    while (*a && (*a | 32) == *n) { a++; n++; }
    if (*a || *n) return gm_num(1);
    if (k <= 0 || k >= MAX_SONGS || !s_song[k].loaded) return gm_num(1);   /* no-op [?R7] */
    v = argc > 2 ? (argv[2].s ? atoi(argv[2].s) : (int)argv[2].r) : 0;
    if (v < 0 || v > 100) return gm_num(0);
    audio(GM_AUDIO_MUSIC_VOL, k, v);
    return gm_num(1);
}
static HM_TAIL GMValue b_close(int argc, const GMValue *argv) {   /* BASS_Free: усі потоки зникають */
    int k;
    (void)argc; (void)argv;
    for (k = 1; k < MAX_SONGS; k++)
        if (s_song[k].loaded) { audio(GM_AUDIO_MUSIC_STOP, k, 0); s_song[k].loaded = s_song[k].playing = s_song[k].paused = 0; }
    return gm_num(1);
}
static GMValue b_error(int argc, const GMValue *argv) { (void)argc; (void)argv; return s_empty_string(); }

typedef struct { const char *dll, *name; ExtFn fn; int str; } Emu;
static const Emu s_emu[] = {
    {"gmxinput", "checkButton", x_checkButton, 0}, {"gmxinput", "getButtonState", x_getButtonState, 0},
    {"gmxinput", "getCtrlState", x_getCtrlState, 0}, {"gmxinput", "leftThumbX", x_leftThumbX, 0},
    {"gmxinput", "leftThumbY", x_leftThumbY, 0}, {"gmxinput", "rightThumbX", x_rightThumbX, 0},
    {"gmxinput", "rightThumbY", x_rightThumbY, 0}, {"gmxinput", "leftTrigger", x_leftTrigger, 0},
    {"gmxinput", "rightTrigger", x_rightTrigger, 0}, {"gmxinput", "setRumble", x_setRumble, 0},
    {"bgm", "bgm_Init", b_ok, 0}, {"bgm", "bgm_Close", b_close, 0}, {"bgm", "bgm_Error", b_error, 1},
    {"bgm", "bgm_SetReportErrors", b_ok, 0},
    {"bgm", "bgm_Load", b_load, 0}, {"bgm", "bgm_LoadStream", b_load, 0}, {"bgm", "bgm_LoadSample", b_load, 0},
    {"bgm", "bgm_LoadMod", b_load, 0}, {"bgm", "bgm_LoadNetStream", b_load, 0},
    {"bgm", "bgm_PlayById", b_play, 0}, {"bgm", "bgm_PlayByFname", b_play, 0},
    {"bgm", "bgm_StopById", b_stop, 0}, {"bgm", "bgm_StopByFname", b_stop, 0},
    {"bgm", "bgm_PauseById", b_pause, 0}, {"bgm", "bgm_PauseByFname", b_pause, 0},
    {"bgm", "bgm_UnpauseById", b_unpause, 0}, {"bgm", "bgm_UnpauseByFname", b_unpause, 0},
    {"bgm", "bgm_UnloadById", b_unload, 0}, {"bgm", "bgm_UnloadByFname", b_unload, 0},
    {"bgm", "bgm_IsPlayingById", b_isplaying, 0}, {"bgm", "bgm_IsPlayingByFname", b_isplaying, 0},
    {"bgm", "bgm_IsLoadedById", b_isloaded, 0}, {"bgm", "bgm_IsLoadedByFname", b_isloaded, 0},
    {"bgm", "bgm_FadeVolById", b_ok, 0}, {"bgm", "bgm_FadeVolByFname", b_ok, 0},
    {"bgm", "bgm_VolIsFadingById", b_zero, 0}, {"bgm", "bgm_VolIsFadingByFname", b_zero, 0},
    {"bgm", "bgm_SetAttrById", b_setattr, 0}, {"bgm", "bgm_SetAttrByFname", b_setattr, 0},
};

static void dll_key(const char *path, char *out, size_t n) {
    const char *p = path, *q;
    size_t k = 0;
    for (q = path; *q; q++) if (*q == '\\' || *q == '/') p = q + 1;
    for (; *p && *p != '.' && k + 1 < n; p++) out[k++] = (char)((*p >= 'A' && *p <= 'Z') ? *p + 32 : *p);
    out[k] = 0;
}

#define BI(name) GMValue gmb_##name(GMCtx *ctx, int argc, const GMValue *argv)

BI(external_define) {   /* external_define(dll, name, calltype, restype, argnumb, ...) */
    ExtDef *d, tmp;
    int i;
    size_t k;
    (void)ctx;
    memset(&tmp, 0, sizeof tmp);
    dll_key((argc > 0 && argv[0].s) ? argv[0].s : "", tmp.dll, sizeof tmp.dll);
    strncpy(tmp.name, (argc > 1 && argv[1].s) ? argv[1].s : "", sizeof tmp.name - 1);
    tmp.returns_string = argc > 3 && !argv[3].s && gm_round(argv[3].r) == 1;   /* ty_string */
    for (i = 1; i < s_next; i++)
        if (strcmp(s_ext[i].dll, tmp.dll) == 0 && strcmp(s_ext[i].name, tmp.name) == 0) return gm_num((gm_real)i);
    if (s_next >= MAX_EXT) return gm_num(-1);
    d = &s_ext[s_next];
    *d = tmp;
    for (k = 0; k < sizeof s_emu / sizeof s_emu[0]; k++)
        if (strcmp(s_emu[k].dll, d->dll) == 0 && strcmp(s_emu[k].name, d->name) == 0) d->fn = s_emu[k].fn;
    return gm_num((gm_real)s_next++);
}

BI(external_call) {
    int h = argc ? gm_round_int(argv[0].r) : 0;
    ExtDef *d;
    (void)ctx;
    if (h <= 0 || h >= s_next) { gm_runtime_error("external_call: invalid function"); return GM_UNDEF; }
    d = &s_ext[h];
    if (d->fn) return d->fn(argc - 1, argv + 1);
    /* DEVIATION(D-47): Steam, AlienFX, vcapture, cleanmem, Oddio — без ефекту на PS2 */
    return d->returns_string ? s_empty_string() : gm_num(1);
}

BI(external_free) { (void)ctx; (void)argc; (void)argv; return GM_UNDEF; }
BI(window_handle) { (void)ctx; (void)argc; (void)argv; return gm_num(1); }
