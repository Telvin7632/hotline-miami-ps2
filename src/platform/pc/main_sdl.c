/*
 * main_sdl.c — PC-вікно нового рушія: SDL2 + OpenGL 2.1, 60 кадрів/с, геймпад або клавіатура.
 *
 *   build/pc/hm_sdl [--scale 0.75] [--room rmName] [--fullscreen]
 *
 * Геймпад (SDL GameController) → GMPad у форматі XInput (як GMXInput.dll у грі).
 * Клавіатура, якщо геймпада немає (DEVIATION D-49, лише для PC-налагодження):
 *   WASD — лівий стік, IJKL — правий стік (приціл), Space — атака, E або Q — підбір/кидок, Shift — дальній огляд
 *   (у розкладці PS — R1, L1, L2; у розкладці exe — RT, LT / RB, LB), Enter — A (×), Backspace — B (○), Tab — BACK,
 *   R — START, стрілки — D-pad, F — клік R3 (lock-on). Esc — вихід.
 */
#include <SDL2/SDL.h>
#include "gl_ext.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gm_platform.h"
#include "rt.h"
#include "script_input.h"
#include "input_record.h"
#include "audio_pc.h"

const unsigned char *gm_masks;
const unsigned char *gm_masks_z;
extern unsigned char gm_key_held[256], gm_key_pressed[256], gm_key_released[256];
int plat_gl_load_textures(const char *path);
void plat_gl_set_window(int w, int h, int ref_w, int ref_h);
void plat_gl_present_save(void);
void plat_gl_present_restore(void);

static SDL_GameController *s_pad;

/* Знімки кадрів для перевірки рендера: --shot 600:build/shot_menu.ppm (можна кілька) */
#define MAX_SHOTS 16
static long s_shot_frame[MAX_SHOTS];
static char s_shot_path[MAX_SHOTS][256];
static int s_nshots, s_autoA;
static long s_exit_after = -1;
static long s_goto_frame = -1;
static char s_goto_room[64];
static const char *s_gset[8];
static int s_ngset;

static void save_ppm(const char *path, int w, int h) {
    unsigned char *px = (unsigned char *)malloc((size_t)w * h * 3);
    FILE *f;
    int y;
    if (!px) { fprintf(stderr, "[sdl] знімок %s: немає пам'яті\n", path); return; }
    glReadBuffer(GL_BACK);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px);
    f = fopen(path, "wb");
    if (f) {
        fprintf(f, "P6\n%d %d\n255\n", w, h);
        for (y = h - 1; y >= 0; y--) fwrite(px + (size_t)y * w * 3, 1, (size_t)w * 3, f);
        fclose(f);
        printf("[sdl] знімок кадру %ld → %s\n", gm_state.frame, path);
    }
    free(px);
}

/* ---- screen_refresh / sleep (R1.8.7, docs/GM7_RUNNER.md, розділ 10) ---- */
static SDL_Window *s_win;
static int s_hidden;
static long s_rshot_n[MAX_SHOTS];
static char s_rshot_p[MAX_SHOTS][256];
static int s_nrshots;
/* Показ, як у раннері: без очікування vsync (синхронізацію в HM не ввімкнено) і зі збереженням вмісту буфера */
static void audio_commit(void);
static void sdl_present(void) {
    int w, h, k;
    audio_commit();
    SDL_GL_GetDrawableSize(s_win, &w, &h);
    for (k = 0; k < s_nrshots; k++) if (s_rshot_n[k] == gm_refresh_count) save_ppm(s_rshot_p[k], w, h);
    plat_gl_present_save();
    SDL_GL_SetSwapInterval(0);
    SDL_GL_SwapWindow(s_win);
    SDL_GL_SetSwapInterval(1);
    plat_gl_present_restore();
    SDL_PumpEvents();
}
/* Як раннер (0x49c650): від 2000 мкс — сон (мкс − 1000) / 1000 мс, далі очікування до кінця з обробкою подій вікна.
 * Прихований режим — без очікування (як і темп кадру в main). */
static void sdl_sleep(long us) {
    Uint64 freq = SDL_GetPerformanceFrequency(), end = SDL_GetPerformanceCounter() + (Uint64)us * freq / 1000000u;
    if (s_hidden) return;
    audio_commit();
    if (us >= 2000) SDL_Delay((Uint32)((us - 1000) / 1000));
    while (SDL_GetPerformanceCounter() < end) SDL_PumpEvents();
}

static unsigned char *load_file(const char *path) {
    FILE *f = fopen(path, "rb");
    long n;
    unsigned char *p;
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    if (n < 0) { fclose(f); return 0; }   /* ftell не вдався: інакше malloc(0) і fread на (size_t)-1 */
    fseek(f, 0, SEEK_SET);
    p = (unsigned char *)malloc((size_t)n + 1);
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) { free(p); p = 0; }
    fclose(f);
    return p;
}

/* ---- звук: мікшер audio_pc.c у потоці SDL; команди гри — під блокуванням пристрою ---- */
static SDL_AudioDeviceID s_audio;
static void audio_cb(void *u, Uint8 *out, int bytes) { (void)u; au_mix((short *)(void *)out, bytes / 4); }
static void audio_hook(int op, int id, int val, const char *file) {
    if (!s_audio) return;
    SDL_LockAudioDevice(s_audio);
    au_hook(op, id, val, file);
    SDL_UnlockAudioDevice(s_audio);
}
static void audio_commit(void) {
    if (!s_audio) return;
    SDL_LockAudioDevice(s_audio);
    au_commit();
    SDL_UnlockAudioDevice(s_audio);
}
static void audio_open(void) {
    SDL_AudioSpec want, got;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) { printf("[sdl] без звуку: %s\n", SDL_GetError()); return; }
    if (!au_init("build/game")) return;
    memset(&want, 0, sizeof want);
    want.freq = AU_RATE; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = 512; want.callback = audio_cb;
    s_audio = SDL_OpenAudioDevice(0, 0, &want, &got, 0);   /* 0 — SDL сам перетворює формат пристрою */
    if (!s_audio) { printf("[sdl] без звуку: %s\n", SDL_GetError()); return; }
    gm_audio_hook = audio_hook;
    SDL_PauseAudioDevice(s_audio, 0);
}

static void music_log(const char *op, const char *file, int id) {
    if (!strcmp(op, "play")) printf("[sdl] music play #%d %s\n", id, file);
}
static void rumble(int ctrl, gm_real l, gm_real r) {
    (void)ctrl;
    if (s_pad) SDL_GameControllerRumble(s_pad, (Uint16)(l > 65535 ? 65535 : l < 0 ? 0 : l),
                                        (Uint16)(r > 65535 ? 65535 : r < 0 ? 0 : r), 100);
}

/* SDL scancode → GM vk */
static int vk_of(SDL_Keycode k) {
    if (k >= 'a' && k <= 'z') return (int)(k - 32);
    if (k >= '0' && k <= '9') return (int)k;
    switch (k) {
    case SDLK_LEFT: return 37; case SDLK_UP: return 38; case SDLK_RIGHT: return 39; case SDLK_DOWN: return 40;
    case SDLK_RETURN: return 13; case SDLK_ESCAPE: return 27; case SDLK_SPACE: return 32; case SDLK_TAB: return 9;
    case SDLK_BACKSPACE: return 8; case SDLK_LSHIFT: case SDLK_RSHIFT: return 16;
    case SDLK_LCTRL: case SDLK_RCTRL: return 17; case SDLK_LALT: case SDLK_RALT: return 18;
    default: return 0;
    }
}

static void read_pad(void) {
    const Uint8 *ks = SDL_GetKeyboardState(0);
    GMPad p;
    memset(&p, 0, sizeof p);
    p.connected = 1;
    if (s_pad) {
        static const struct { SDL_GameControllerButton b; unsigned m; } map[] = {
            {SDL_CONTROLLER_BUTTON_A, 0x1000}, {SDL_CONTROLLER_BUTTON_B, 0x2000}, {SDL_CONTROLLER_BUTTON_X, 0x4000},
            {SDL_CONTROLLER_BUTTON_Y, 0x8000}, {SDL_CONTROLLER_BUTTON_START, 0x10}, {SDL_CONTROLLER_BUTTON_BACK, 0x20},
            {SDL_CONTROLLER_BUTTON_LEFTSTICK, 0x40}, {SDL_CONTROLLER_BUTTON_RIGHTSTICK, 0x80},
            {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, 0x100}, {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, 0x200},
            {SDL_CONTROLLER_BUTTON_DPAD_UP, 1}, {SDL_CONTROLLER_BUTTON_DPAD_DOWN, 2},
            {SDL_CONTROLLER_BUTTON_DPAD_LEFT, 4}, {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, 8}};
        size_t k;
        for (k = 0; k < sizeof map / sizeof map[0]; k++)
            if (SDL_GameControllerGetButton(s_pad, map[k].b)) p.buttons |= map[k].m;
        p.lx = SDL_GameControllerGetAxis(s_pad, SDL_CONTROLLER_AXIS_LEFTX);
        p.ly = -SDL_GameControllerGetAxis(s_pad, SDL_CONTROLLER_AXIS_LEFTY) - 1;   /* XInput: Y догори */
        p.rx = SDL_GameControllerGetAxis(s_pad, SDL_CONTROLLER_AXIS_RIGHTX);
        p.ry = -SDL_GameControllerGetAxis(s_pad, SDL_CONTROLLER_AXIS_RIGHTY) - 1;
        p.lt = SDL_GameControllerGetAxis(s_pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) * 255 / 32767;
        p.rt = SDL_GameControllerGetAxis(s_pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) * 255 / 32767;
        if (p.lt > 30) p.buttons |= GM_PAD_L2;   /* XINPUT_GAMEPAD_TRIGGER_THRESHOLD = 30 */
        if (p.rt > 30) p.buttons |= GM_PAD_R2;
    }
    /* DEVIATION(D-49): клавіатура як геймпад — лише для налагодження на PC */
    if (ks[SDL_SCANCODE_A]) p.lx = -32767;
    if (ks[SDL_SCANCODE_D]) p.lx = 32767;
    if (ks[SDL_SCANCODE_W]) p.ly = 32767;
    if (ks[SDL_SCANCODE_S]) p.ly = -32767;
    if (ks[SDL_SCANCODE_J]) p.rx = -32767;
    if (ks[SDL_SCANCODE_L]) p.rx = 32767;
    if (ks[SDL_SCANCODE_I]) p.ry = 32767;
    if (ks[SDL_SCANCODE_K]) p.ry = -32767;
    if (gm_pad_layout == GM_LAYOUT_PS) {   /* дії — на кнопках PS (padmap_core.c): тригери фізичного стану там не читаються */
        if (ks[SDL_SCANCODE_SPACE]) p.buttons |= GM_PAD_RB;
        if (ks[SDL_SCANCODE_E] || ks[SDL_SCANCODE_Q]) p.buttons |= GM_PAD_LB;
        if (ks[SDL_SCANCODE_LSHIFT]) p.buttons |= GM_PAD_L2;
    } else {
        if (ks[SDL_SCANCODE_SPACE]) p.rt = 255;
        if (ks[SDL_SCANCODE_E]) p.lt = 255;
        if (ks[SDL_SCANCODE_Q]) p.buttons |= GM_PAD_RB;
        if (ks[SDL_SCANCODE_LSHIFT]) p.buttons |= GM_PAD_LB;
    }
    if (ks[SDL_SCANCODE_RETURN]) p.buttons |= 0x1000;
    if (ks[SDL_SCANCODE_BACKSPACE]) p.buttons |= 0x2000;
    if (ks[SDL_SCANCODE_TAB]) p.buttons |= 0x20;
    if (ks[SDL_SCANCODE_R]) p.buttons |= 0x10;
    if (ks[SDL_SCANCODE_F]) p.buttons |= 0x80;
    if (ks[SDL_SCANCODE_UP]) p.buttons |= 1;
    if (ks[SDL_SCANCODE_DOWN]) p.buttons |= 2;
    if (ks[SDL_SCANCODE_LEFT]) p.buttons |= 4;
    if (ks[SDL_SCANCODE_RIGHT]) p.buttons |= 8;
    gm_pad = p;
}

static char *dup_arg(const char *a) {
    size_t n = strlen(a) + 1;
    char *c = (char *)malloc(n);
    if (c) memcpy(c, a, n);
    return c ? c : (char *)a;
}

/* game_restart (gm_restart_seed_fn): як System.Randomize раннера — від лічильника продуктивності; --seed N — те саме
 * фіксоване зерно; запис / відтворення — рядок R (input_record.c) */
static int s_fixed_seed;
static unsigned restart_seed(void) {
    return ir_restart_seed(s_fixed_seed ? gm_init_seed : (unsigned)SDL_GetPerformanceCounter());
}

int main(int argc, char **argv) {
    unsigned seed = 0;
    int have_seed = 0;
    double scale = 1.0;
    int a, k, mute = 0, fullscreen = 0, running = 1, ref_w = 1200, ref_h = 768;
    const char *start_room = 0;
    SDL_Window *win;
    SDL_GLContext gl;
    Uint64 freq, next;
    gm_pad_layout = GM_LAYOUT_PS;   /* DEVIATION(D-71): типова розкладка PS з механіками Updated, як на PS2 (рішення автора 2026-12-16); --layout exe */
    for (a = 1; a < argc; a++) {
        if (!strcmp(argv[a], "--scale") && a + 1 < argc) scale = atof(argv[++a]);
        else if (!strcmp(argv[a], "--room") && a + 1 < argc) start_room = argv[++a];
        else if (!strcmp(argv[a], "--fullscreen")) fullscreen = 1;
        else if (!strcmp(argv[a], "--quiet")) gm_log_unimplemented = 0;
        else if (!strcmp(argv[a], "--lang") && a + 1 < argc) a++;   /* si_lang */
        else if (!strcmp(argv[a], "--hidden")) fullscreen = -1;
        else if (!strcmp(argv[a], "--mute")) mute = 1;
        else if (!strcmp(argv[a], "--autoA") && a + 1 < argc) s_autoA = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--layout") && a + 1 < argc) gm_pad_layout = !strcmp(argv[++a], "exe") ? GM_LAYOUT_EXE : GM_LAYOUT_PS;
        else if (!strcmp(argv[a], "--exit-after") && a + 1 < argc) s_exit_after = atol(argv[++a]);
        else if (!strcmp(argv[a], "--press") && a + 1 < argc) si_parse(dup_arg(argv[++a]));   /* копія: si_parse змінює рядок, а заголовок --record пише argv */   /* сценарний ввід, як hm_headless */
        else if (!strcmp(argv[a], "--save") && a + 1 < argc) ir_save_open(argv[++a]);
        else if (!strcmp(argv[a], "--record") && a + 1 < argc) { if (!ir_record_open(argv[++a], argc, argv)) return 1; }
        else if (!strcmp(argv[a], "--replay") && a + 1 < argc) { if (!ir_replay_open(argv[++a])) return 1; }
        else if (!strcmp(argv[a], "--gset") && a + 1 < argc && s_ngset < 8) s_gset[s_ngset++] = argv[++a];   /* --gset title=THE METRO */
        else if (!strcmp(argv[a], "--goto") && a + 1 < argc) {   /* --goto 400:rmTrainstationEntrance (налагодження) */
            char *c = strchr(argv[++a], ':');
            if (c) { s_goto_frame = atol(argv[a]); strncpy(s_goto_room, c + 1, 63); }
        }
        else if (!strcmp(argv[a], "--seed") && a + 1 < argc) { seed = (unsigned)strtoul(argv[++a], 0, 10); have_seed = 1; }
        else if (!strcmp(argv[a], "--shot-refresh") && a + 1 < argc && s_nrshots < MAX_SHOTS) {   /* N:файл — показ N */
            char *c = strchr(argv[++a], ':');
            if (c) { s_rshot_n[s_nrshots] = atol(argv[a]); strncpy(s_rshot_p[s_nrshots], c + 1, 255); s_nrshots++; }
        }
        else if (!strcmp(argv[a], "--shot") && a + 1 < argc && s_nshots < MAX_SHOTS) {
            char *c = strchr(argv[++a], ':');
            if (c) { s_shot_frame[s_nshots] = atol(argv[a]); strncpy(s_shot_path[s_nshots], c + 1, 255); s_nshots++; }
        }
    }
    si_logo(argc, argv);
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    win = SDL_CreateWindow("Hotline Miami — PS2 engine (PC build)", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                           (int)(ref_w * scale), (int)(ref_h * scale),
                           SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE |
                           (fullscreen > 0 ? SDL_WINDOW_FULLSCREEN_DESKTOP : fullscreen < 0 ? SDL_WINDOW_HIDDEN : 0));
    if (!win || !(gl = SDL_GL_CreateContext(win))) {
        fprintf(stderr, "SDL window/GL: %s\n", SDL_GetError());
        return 1;
    }
    if (!plat_gl_load_ext(SDL_GL_GetProcAddress)) {   /* Windows: функції FBO з драйвера (gl_ext.h) */
        fprintf(stderr, "OpenGL: немає FBO (GL 3.0 / ARB_framebuffer_object)\n");
        return 1;
    }
    SDL_GL_SetSwapInterval(1);
    for (k = 0; k < SDL_NumJoysticks(); k++)
        if (SDL_IsGameController(k) && (s_pad = SDL_GameControllerOpen(k)) != 0) {
            printf("[sdl] gamepad: %s\n", SDL_GameControllerName(s_pad));
            break;
        }
    if (!s_pad) printf("[sdl] геймпад не знайдено — клавіатура: WASD рух, IJKL приціл, Space атака, E підбір, Enter A\n");

    gm_masks = load_file("build/game/masks.bin");
    if (plat_gl_load_textures("build/game/textures.bin") <= 0) {
        fprintf(stderr, "build/game/textures.bin не знайдено: make -f Makefile.pc gen\n");
        return 1;
    }
    /* зерно як System.Randomize раннера (старт гри, 0x5405dc): молодші 32 біти лічильника продуктивності; --seed N —
     * фіксоване; --replay — записане у файлі */
    if (!have_seed) seed = (unsigned)SDL_GetPerformanceCounter();
    gm_init_seed = ir_seed(seed);
    s_fixed_seed = have_seed;
    gm_restart_seed_fn = restart_seed;   /* game_restart: нове зерно від таймера, як Randomize раннера */
    printf("[sdl] seed %u\n", gm_init_seed);
    gm_vfs_put("steamoff", "", 0);   /* DEVIATION(D-46) */
    gm_vfs_put("xbox", "", 0);
    gm_music_hook = music_log;
    gm_rumble_hook = rumble;
    s_win = win;
    s_hidden = fullscreen < 0;
    if (!s_hidden && !mute) audio_open();   /* прихований режим — без реального часу, тож і без звуку */
    gm_present_hook = sdl_present;
    gm_sleep_hook = sdl_sleep;
    gm_pad.connected = 1;
    si_lang(argc, argv);
    gm_init();
    if (start_room)
        for (k = 0; k < gm_room_count; k++)
            if (gm_rooms[k].name && !strcmp(gm_rooms[k].name, start_room)) { gm_goto_room(k); break; }

    freq = SDL_GetPerformanceFrequency();
    next = SDL_GetPerformanceCounter();
    while (running) {
        SDL_Event e;
        int w, h;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) running = 0;
            else if (e.type == SDL_KEYDOWN && !e.key.repeat) {
                int vk = vk_of(e.key.keysym.sym);
                if (e.key.keysym.sym == SDLK_ESCAPE) running = 0;
                if (vk && !ir_replaying()) { gm_key_held[vk] = 1; gm_key_pressed[vk] = 1; }
            } else if (e.type == SDL_KEYUP) {
                int vk = vk_of(e.key.keysym.sym);
                if (vk && !ir_replaying()) { gm_key_held[vk] = 0; gm_key_released[vk] = 1; }
            } else if (e.type == SDL_CONTROLLERDEVICEADDED && !s_pad) {
                if ((s_pad = SDL_GameControllerOpen(e.cdevice.which)) != 0)
                    printf("[sdl] gamepad: %s\n", SDL_GameControllerName(s_pad));
            } else if (e.type == SDL_CONTROLLERDEVICEREMOVED && s_pad &&
                       e.cdevice.which == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(s_pad))) {
                SDL_GameControllerClose(s_pad);   /* відключено — клавіатура, доки не з'явиться інший */
                s_pad = 0;
                printf("[sdl] gamepad disconnected\n");
            }
        }
        if (gm_state.frame == s_goto_frame)
            for (k = 0; k < s_ngset; k++) if (!gm_debug_gset(s_gset[k])) fprintf(stderr, "--gset %s: не задано\n", s_gset[k]);
        if (gm_state.frame == s_goto_frame)
            for (k = 0; k < gm_room_count; k++)
                if (gm_rooms[k].name && !strcmp(gm_rooms[k].name, s_goto_room)) { gm_goto_room(k); break; }
        read_pad();
        if (si_active()) { memset(&gm_pad, 0, sizeof gm_pad); gm_pad.connected = 1; si_apply(gm_state.frame, &gm_pad); }
        if (s_autoA && gm_state.frame > 0 && (gm_state.frame % s_autoA) < 2) gm_pad.buttons |= 0x1000;
        ir_frame(gm_state.frame);   /* --record / --replay (input_record.h) */
        SDL_GL_GetDrawableSize(win, &w, &h);
        if (gm_state.views_enabled && gm_state.views[0].wport > 0) { ref_w = gm_state.views[0].wport; ref_h = gm_state.views[0].hport; }
        else { ref_w = gm_state.width; ref_h = gm_state.height; }
        plat_gl_set_window(w, h, ref_w, ref_h);
        {
            long f = gm_state.frame;
            gm_frame();
            audio_commit();
            for (k = 0; k < s_nshots; k++) if (s_shot_frame[k] == f) save_ppm(s_shot_path[k], w, h);
        }
        if (gm_state.pending_room == -2) running = 0;
        if (s_exit_after >= 0 && gm_state.frame >= s_exit_after) running = 0;
        if (gm_state.presented) SDL_GL_SwapWindow(win);   /* кадр зі зміною кімнати не показується (як GM8) */
        if (fullscreen < 0) next = SDL_GetPerformanceCounter();   /* прихований режим — без очікування */
        /* темп кімнати (room_speed, у HM — 60) */
        next += freq / (Uint64)(gm_state.speed > 0 ? gm_state.speed : 60);
        {
            Uint64 now = SDL_GetPerformanceCounter();
            if (now < next) SDL_Delay((Uint32)((next - now) * 1000 / freq));
            else if (now - next > freq / 4) next = now;
        }
    }
    ir_close();
    if (s_audio) { SDL_CloseAudioDevice(s_audio); au_print_stats("[sdl]"); }
    printf("[sdl] вихід: кадрів %ld, помилок виконання %d\n", gm_state.frame, gm_state.errors);
    SDL_GL_DeleteContext(gl);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
