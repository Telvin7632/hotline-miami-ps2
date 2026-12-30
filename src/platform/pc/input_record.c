/* input_record.c — запис і відтворення вводу (формат і правила — input_record.h). */
#include "input_record.h"
#include "hm_tail.h"
#include "lang.h"
#include "rt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern unsigned char gm_key_held[256], gm_key_pressed[256], gm_key_released[256];
extern unsigned char gm_mouse_held[4], gm_mouse_pressed[4], gm_mouse_released[4];

static FILE *s_rec;
/* Відтворення — з пам'яті: файл читається цілком при відкритті (на PS2 — через host: PS2Link; читати його рядками
 * посеред гри означало б мережеві звернення під час вимірюваних кадрів). s_rep != 0 — відтворення активне. */
static char *s_rep, *s_rep_pos;
/* Довгий запис (понад STREAM_MIN) — вікном: година гри важить 4–8 МБ, і відтворення в PCSX2 жило з такою ж меншою купою — тайли підлоги не
 * виділялись, хоча у справжній грі місце є (play24, 2026-12-30). Вікно завжди закінчується цілим рядком (далі — s_win_c, решта прочитаного);
 * доливає ir_frame. Рядки, які шукають наперед (T, V, L, U, C, B), — окремо, у s_meta; у короткого запису s_meta — він сам. */
#define STREAM_MIN (1u << 20)
#define WIN 65536u
static char *s_meta HM_BSS_TAIL;
static FILE *s_rep_f HM_BSS_TAIL;
static size_t s_win_n HM_BSS_TAIL, s_win_k HM_BSS_TAIL;
static char s_win_c HM_BSS_TAIL;
static GMPad s_pad;                         /* останній відновлений стан */
static unsigned char s_keys[256], s_mouse[4];
static int s_have_pad;
static char s_line[256];                    /* наступний непрочитаний рядок відтворення */
static int s_line_ok;
static unsigned s_rep_seed;
static unsigned s_rep_rseed[64];            /* відтворення: зерна рестартів (рядки R) по черзі */
static int s_rep_rn, s_rep_ri;
#define MAX_T 64
static struct { long f; unsigned seed; int id; } s_rep_t[MAX_T];   /* відтворення: рядки T (склейки обрізаного запису) */
static int s_rep_tn;
static const char *s_rep_c;                 /* відтворення: наступний рядок C (роздільність змінювали в меню, D-90) і його числа */
static long s_rep_cv[5];
static long s_rec_last = -1;                /* запис: останній записаний кадр (рядок E при скиданні) */
static long s_rep_end = -1;                 /* відтворення: останній рядок E — до якого кадру запис повний */
static int s_rep_end_said;

static int card_answer(int v);
int ir_record_open(const char *path, int argc, char **argv) {
    int a;
    s_rec = fopen(path, "w");
    if (!s_rec) { fprintf(stderr, "[rec] cannot open %s\n", path); return 0; }
    gm_card_rec = card_answer;
    fprintf(s_rec, "HMREC 22");   /* 22 — погоня, двері, пасажир метро й решта порядкової звірки з Updated (hm_upd, 2026-12-30); 21 — LANGUAGE перебирає всі мови (hm_lang_next, D-105); 20 — утримання ×, яким відкрито розмову, рахується як пропуск; сни й туторіал пропускаються утриманням × (hm_upd); 19 — порядок списків, пари колізій і «fudge» раннера GM 7.0 (GM_RUN7); 18 — смуги швидко закритого діалогу не застрягають (hm_upd, D-100); 17 — постріл останнього боса, плашки в домах і підказки туторіалу як в Updated (gm_rec_ver, hm_rec); 16 — досягнення в головному меню (gm_ach_menu); 15 — досягнення, правки рівнів, Рассел (gm_upd_rest); 14 — в OPTIONS на PS2 є MEMORY CARD (gm_card_item); 13 — у виборі рівнів є EXPOSED (gm_exposed); 12 — з L2 стік цілі не перемикає (gm_upd_lockhold); 11 — хто повзе, вважається мертвим (gm_upd_clear); 10 — меню як в Updated (gm_upd_menu); 9 — рядок V: обрізане екраном (gm_look_crop); 8 — огляд і захоплення цілі Updated (gm_upd_aim); 7 — пункт «моно» в меню гучності (gm_menu_mono); 6 — звук: sound_isplaying за часом гри (gm_sound_timing); 5 — SELECT у грі не ставить на паузу, Restart у меню паузи (gm_select_pauses, gm_pause_restart); 4 — правила × (gm_x_rules); 3 — рядки R (зерно на game_restart); 2 — рух від нахилу стіка (Updated); 1 — до нього */
    for (a = 1; a < argc && strcmp(argv[a], "--layout"); a++) {}
    if (a == argc) fprintf(s_rec, " --layout %s", gm_pad_layout == GM_LAYOUT_PS ? "ps" : "exe");   /* фактична типова розкладка платформи (hm_sdl — ps, інструменти — exe); відтворення бере --layout лише з командного рядка */
    for (a = 1; a < argc; a++) fprintf(s_rec, " %s", argv[a]);
    fprintf(s_rec, "\n");
    return 1;
}

/* наступний рядок з пам'яті в s_line (як fgets: з '\n', обрізано до розміру буфера); 0 — кінець */
static int mem_gets(void) {
    size_t n = 0;
    if (!s_rep_pos || !*s_rep_pos) return 0;
    while (*s_rep_pos && *s_rep_pos != '\n') {
        if (n + 2 < sizeof s_line) s_line[n++] = *s_rep_pos;
        s_rep_pos++;
    }
    if (*s_rep_pos == '\n') { s_line[n++] = '\n'; s_rep_pos++; }
    s_line[n] = 0;
    return 1;
}
static void next_line(void) {
    s_line_ok = 0;
    while (s_rep && mem_gets()) {
        if (s_line[0] == 'S') { sscanf(s_line + 1, "%u", &s_rep_seed); continue; }
        if (s_line[0] == 'R') {   /* читається наперед (до наступного P/K/M) — у чергу до рестарту в тому кадрі */
            long rf;
            unsigned rs;
            if (sscanf(s_line + 1, "%ld %u", &rf, &rs) == 2 && s_rep_rn < (int)(sizeof s_rep_rseed / sizeof s_rep_rseed[0]))
                s_rep_rseed[s_rep_rn++] = rs;
            continue;
        }
        if (s_line[0] == 'E') { sscanf(s_line + 1, "%ld", &s_rep_end); continue; }
        if (s_line[0] == 'P' || s_line[0] == 'K' || s_line[0] == 'M') {
            long lf;
            /* битий чи обрізаний рядок (без кадру): пропустити — інакше replay() зупинився б на ньому назавжди, а
             * sscanf(s_line + 2) на «P» без '\n' читав би за кінцем рядка (аудит 2026-12-16, P1.7.4) */
            if (s_line[1] != ' ' || sscanf(s_line + 2, "%ld", &lf) != 1) {
                fprintf(stderr, "[rec] replay: malformed line skipped: %.40s\n", s_line);
                continue;
            }
            s_line_ok = 1;
            return;
        }
    }
}

static HM_TAIL void win_fill(void) {
    size_t left = s_win_n - (size_t)(s_rep_pos - s_rep), r, k;
    s_rep[s_win_k] = s_win_c;
    memmove(s_rep, s_rep_pos, left);
    s_rep_pos = s_rep;
    r = fread(s_rep + left, 1, WIN - left, s_rep_f);
    s_win_n = k = left + r;
    if (r) while (k && s_rep[k - 1] != '\n') k--;
    else { fclose(s_rep_f); s_rep_f = 0; }
    s_win_k = k; s_win_c = s_rep[k];
    s_rep[k] = 0;
}
static HM_TAIL int stream_open(FILE *f) {
    size_t n = 1, cap = 4096, l;
    int whole = 1;
    char *g = (char *)realloc(s_rep, WIN + 1);
    if (g) s_rep = g;
    s_meta = (char *)malloc(cap);
    if (!s_meta) return 0;
    strcpy(s_meta, "\n");
    fseek(f, 0, SEEK_SET);
    while (fgets(s_line, sizeof s_line, f)) {
        l = strlen(s_line);
        if (whole && s_line[1] == ' ' && strchr("TVLUCB", s_line[0])) {
            if (n + l + 1 > cap) { g = (char *)realloc(s_meta, cap *= 2); if (!g) return 0; s_meta = g; }
            strcpy(s_meta + n, s_line); n += l;
        }
        whole = l && s_line[l - 1] == '\n';
    }
    fseek(f, 0, SEEK_SET);
    s_rep_f = f; s_rep_pos = s_rep; s_win_n = s_win_k = 0; s_win_c = 0;
    win_fill();
    return 1;
}

/* рядки T — усі одразу при відкритті: next_line — у списку гарячих функцій PS2, її розмір не чіпати */
static void read_splices(void) {
    const char *p = s_meta;
    s_rep_tn = 0;
    while ((p = strstr(p, "\nT ")) != 0 && s_rep_tn < MAX_T) {
        p += 3;
        if (sscanf(p, "%ld %u %d", &s_rep_t[s_rep_tn].f, &s_rep_t[s_rep_tn].seed, &s_rep_t[s_rep_tn].id) == 3) s_rep_tn++;
    }
}

/* Рядок C: шукається наперед, числа — strtol (sscanf щокадру рахував би довжину всього залишку запису) */
static void next_screen(void) {
    char *e;
    int k;
    s_rep_c = strstr(s_rep_c, "\nC ");
    if (!s_rep_c) return;
    e = (char *)(s_rep_c += 3);
    for (k = 0; k < 5; k++) s_rep_cv[k] = strtol(e, &e, 10);
}

/* Рядки B (D-96): відповіді екрана карт, що залежать від самих карт; у відтворенні — лише в тому кадрі, у якому записано */
static const char *s_rep_b HM_BSS_TAIL = 0;
static HM_TAIL int card_answer(int v) {
    if (s_rep) {
        v = 0;
        while (s_rep_b && (s_rep_b = strstr(s_rep_b, "\nB ")) != 0) {
            char *e;
            long f = strtol(s_rep_b + 3, &e, 10);
            if (f > gm_state.frame) break;
            s_rep_b = e;
            if (f == gm_state.frame) { v = (int)strtol(e, 0, 10); break; }
        }
    }
    if (s_rec && v) fprintf(s_rec, "B %ld %d\n", (long)gm_state.frame, v);
    return v;
}

int ir_replay_open(const char *path) {
    char hdr[16];
    int ver = 1;
    FILE *f = fopen(path, "r");
    size_t cap = 1 << 16, n = 0, r;
    if (!f) { fprintf(stderr, "[rec] cannot open %s\n", path); return 0; }
    s_rep = (char *)malloc(cap + 1);
    while (s_rep && (r = fread(s_rep + n, 1, cap - n, f)) > 0) {
        n += r;
        if (n >= STREAM_MIN) break;
        if (n == cap) { char *g = (char *)realloc(s_rep, cap * 2 + 1); if (!g) { free(s_rep); s_rep = 0; break; } s_rep = g; cap *= 2; }
    }
    if (s_rep && n >= STREAM_MIN) {
        if (!stream_open(f)) { fclose(f); free(s_meta); free(s_rep); s_meta = s_rep = 0; }
    } else fclose(f);
    if (!s_rep) { fprintf(stderr, "[rec] %s: out of memory\n", path); return 0; }
    if (!s_rep_f && !s_meta) { s_rep[n] = 0; s_rep_pos = s_meta = s_rep; }
    if (!mem_gets() || sscanf(s_line, "%15s %d", hdr, &ver) < 1 || strcmp(hdr, "HMREC")) {
        fprintf(stderr, "[rec] %s: not a recording\n", path);
        if (s_rep_f) { fclose(s_rep_f); s_rep_f = 0; }
        if (s_meta != s_rep) free(s_meta);
        free(s_rep);
        s_rep = s_rep_pos = s_meta = 0;
        return 0;
    }
    gm_reseed_on_restart = ver >= 3;   /* до версії 3 рантайм на game_restart зерно не змінював */
    if (ver < 3) fprintf(stderr, "[rec] %s: version %d - no reseed on game_restart as recorded\n", path, ver);
    gm_select_pauses = ver < 5;
    gm_pause_restart = ver >= 5;   /* до версії 5 у меню паузи три пункти: «вниз» вело одразу на Quit */
    gm_look_crop[0] = gm_look_crop[1] = 0;   /* немає рядка V (до версії 9 або екран без обрізання) — огляд не обмежувався */
    { const char *v = strstr(s_meta, "\nV "); if (v) gm_look_side = GM_LOOK_SIDE_OLD, sscanf(v + 3, "%d %d %d", &gm_look_crop[0], &gm_look_crop[1], &gm_look_side); }
    gm_upd_logo = strstr(s_meta, "\nL 1\n") != 0;   /* немає рядка L — заставки під час запису не було */
    { const char *u = strstr(s_meta, "\nU "); gm_lang_item = u != 0; gm_lang_set(u ? atoi(u + 3) : 0); }   /* D-101: немає рядка U — пункту LANGUAGE під час запису не було */
    s_rep_c = s_meta;
    next_screen();
    gm_screen_item = s_rep_c != 0;   /* пункт RESOLUTION у меню — лише якщо він був під час запису */
    gm_card_item = ver >= 14 && s_rep_c != 0;   /* MEMORY CARD — з версії 14 */
    s_rep_b = s_meta;
    gm_card_rec = card_answer;
    gm_upd_aim = ver >= 8;        /* до версії 8 камера огляду — як в exe, правий стік цілі не перемикав */
    gm_upd_rest = ver >= 15;      /* до версії 15 не було досягнень у меню, правок рівнів і логіки Updated, маски 26 */
    gm_rec_ver = ver;             /* зміни з версії 17 питають номер самі (hm_rec, hm_upd) */
    gm_ach_menu = ver >= 16;      /* до версії 16 досягнення були списком в OPTIONS */
    gm_exposed = ver >= 13;       /* до версії 13 у виборі рівнів після HIGHBALL одразу йшов перший */
    gm_upd_lockhold = ver >= 12;  /* до версії 12 стік перемикав ціль і під час огляду на L2 */
    gm_upd_clear = ver >= 11;     /* до версії 11 «STAGE CLEAR» чекало на тих, хто повзе */
    gm_upd_menu = ver >= 10;      /* до версії 10 в OPTIONS були пункти exe, а ○ в головному меню — вихід */
    gm_menu_mono = ver >= 7;      /* до версії 7 у меню гучності два пункти: «вниз» вело одразу на BACK */
    gm_sound_timing = ver >= 6;   /* до версії 6 sound_isplaying завжди повертав 0: скло тягнуло випадкове число щоразу */
    gm_x_rules = ver >= 4;   /* старі записи: × — як під час запису, інакше добивання (і вся гра далі) розійдуться */
    gm_analog_move = ver >= 2;   /* явно: повторне відкриття після запису версії 1 не лишає 0 */
    if (ver < 2) {   /* записано до руху від нахилу (Updated): той самий цифровий рух, інакше траєкторія розійдеться */
        gm_analog_move = 0;
        fprintf(stderr, "[rec] %s: version %d - digital stick movement as recorded\n", path, ver);
    }
    read_splices();
    memset(&s_pad, 0, sizeof s_pad);
    s_rep_seed = 0;
    s_rep_rn = s_rep_ri = 0;
    s_rep_end = -1;
    s_rep_end_said = 0;
    next_line();
    return 1;
}

unsigned ir_seed(unsigned seed) {
    if (s_rep) seed = s_rep_seed;
    if (s_rec) fprintf(s_rec, "S %u\n", seed);
    return seed;
}

unsigned ir_restart_seed(unsigned seed) {
    if (s_rep) {
        if (s_rep_ri < s_rep_rn) seed = s_rep_rseed[s_rep_ri++];
        else fprintf(stderr, "[rec] replay: game_restart at frame %ld without a recorded seed\n", (long)gm_state.frame);
    }
    if (s_rec) fprintf(s_rec, "R %ld %u\n", (long)gm_state.frame, seed);
    return seed;
}

int ir_replaying(void) { return s_rep != 0; }

static GMPad s_rpad;                        /* останній записаний стан (окремо від відтворення: вони бувають разом) */
static unsigned char s_rkeys[256], s_rmouse[4];
static void record(long f) {
    int k;
    if (gm_screen_item > 0) {   /* режим екрана гравець може змінити в меню: рядок C — на початку й після кожної зміни */
        static int last[4] = { -1 };
        int c[4] = { gm_look_crop_now(0), gm_look_crop_now(1), gm_look_side, gm_screen };
        if (s_rec_last < 0 || memcmp(last, c, sizeof c)) fprintf(s_rec, "C %ld %d %d %d %d\n", f, c[0], c[1], c[2], c[3]);
        memcpy(last, c, sizeof c);
    } else if (s_rec_last < 0 && (k = gm_look_crop_now(0)) + gm_look_crop_now(1) > 0)
        fprintf(s_rec, gm_look_side == GM_LOOK_SIDE_OLD ? "V %d %d\n" : "V %d %d %d\n", k, gm_look_crop_now(1), gm_look_side);
    if (s_rec_last < 0 && gm_upd_logo) fprintf(s_rec, "L 1\n");   /* заставка Abstraction Games (D-94): +128 кадрів до меню */
    if (s_rec_last < 0 && gm_lang_have() && gm_lang_item != 0) fprintf(s_rec, "U %d\n", gm_lang);   /* мова на початку (D-101); далі її міняє ввід у меню */
    s_rec_last = f;
    if (!s_have_pad || memcmp(&s_rpad, &gm_pad, sizeof s_rpad)) {
        fprintf(s_rec, "P %ld %d %x %d %d %d %d %d %d\n", f, gm_pad.connected, gm_pad.buttons, gm_pad.lx, gm_pad.ly,
                gm_pad.rx, gm_pad.ry, gm_pad.lt, gm_pad.rt);
        s_rpad = gm_pad;
        s_have_pad = 1;
    }
    for (k = 0; k < 256; k++)
        if (s_rkeys[k] != gm_key_held[k]) { fprintf(s_rec, "K %ld %d %d\n", f, k, gm_key_held[k]); s_rkeys[k] = gm_key_held[k]; }
    for (k = 1; k < 4; k++)
        if (s_rmouse[k] != gm_mouse_held[k]) { fprintf(s_rec, "M %ld %d %d\n", f, k, gm_mouse_held[k]); s_rmouse[k] = gm_mouse_held[k]; }
}

static void replay(long f) {
    long lf;
    int k, a, b;
    unsigned u;
    GMPad p;
    while (s_line_ok && sscanf(s_line + 2, "%ld", &lf) == 1 && lf <= f) {
        if (s_line[0] == 'P' && sscanf(s_line + 2, "%ld %d %x %d %d %d %d %d %d", &lf, &p.connected, &u, &p.lx, &p.ly,
                                       &p.rx, &p.ry, &p.lt, &p.rt) == 9) {
            p.buttons = u;
            s_pad = p;
        } else if (s_line[0] == 'K' && sscanf(s_line + 2, "%ld %d %d", &lf, &a, &b) == 3 && a >= 0 && a < 256) {
            s_keys[a] = (unsigned char)b;
        } else if (s_line[0] == 'M' && sscanf(s_line + 2, "%ld %d %d", &lf, &a, &b) == 3 && a > 0 && a < 4) {
            s_mouse[a] = (unsigned char)b;
        }
        next_line();
    }
    if (!s_line_ok && s_rep_end >= 0 && f > s_rep_end && !s_rep_end_said) {   /* далі ввід не записаний (хвіст до reset) */
        printf("[rec] replay: end of recorded input after frame %ld\n", s_rep_end);
        s_rep_end_said = 1;
    }
    gm_pad = s_pad;
    for (k = 0; k < 256; k++) {   /* натиснуто / відпущено — з переходів, як у GM */
        if (s_keys[k] && !gm_key_held[k]) gm_key_pressed[k] = 1;
        if (!s_keys[k] && gm_key_held[k]) gm_key_released[k] = 1;
        gm_key_held[k] = s_keys[k];
    }
    for (k = 1; k < 4; k++) {
        if (s_mouse[k] && !gm_mouse_held[k]) gm_mouse_pressed[k] = 1;
        if (!s_mouse[k] && gm_mouse_held[k]) gm_mouse_released[k] = 1;
        gm_mouse_held[k] = s_mouse[k];
    }
}

static int s_z_on, s_z_id;                  /* запис: рядок Z чекає номера кімнати (відомий після plat_room_start) */
static long s_z_f;
static unsigned s_z_seed;
void ir_room_start(void) {
    int k;
    for (k = 0; s_rep && k < s_rep_tn; k++)
        if (s_rep_t[k].f == (long)gm_state.frame) { gm_state.rand_seed = s_rep_t[k].seed; gm_state.last_instance_id = s_rep_t[k].id; s_rep_t[k].f = -1; }
    s_z_on = 1; s_z_f = (long)gm_state.frame; s_z_seed = gm_state.rand_seed; s_z_id = gm_state.last_instance_id;
}

void ir_frame(long frame) {
    if (s_rep) {
        int k;
        while (s_rep_c && s_rep_cv[0] <= frame) {
            gm_look_crop[0] = (int)s_rep_cv[1]; gm_look_crop[1] = (int)s_rep_cv[2]; gm_look_side = (int)s_rep_cv[3]; gm_screen = (int)s_rep_cv[4];
            next_screen();
        }
        if (s_rep_f && s_win_k - (size_t)(s_rep_pos - s_rep) < WIN / 2) win_fill();
        replay(frame);
        for (k = 0; k < s_rep_tn; k++)
            if (s_rep_t[k].f >= 0 && s_rep_t[k].f < frame) {   /* кімната почалась не тоді: далі гра вже не та, що в записі */
                printf("[rec] ERROR replay: splice at frame %ld missed\n", s_rep_t[k].f);
                s_rep_t[k].f = -1;
            }
    }
    if (s_rec && s_z_on) fprintf(s_rec, "Z %ld %u %d %d\n", s_z_f, s_z_seed, gm_state.room, s_z_id);
    s_z_on = 0;
    if (s_rec) record(frame);   /* разом із --replay — перезапис старого запису в новому форматі (рядки Z) */
}

void ir_flush(void) {
    if (!s_rec) return;
    if (s_rec_last >= 0) fprintf(s_rec, "E %ld\n", s_rec_last);
    fflush(s_rec);
}

void ir_close(void) {
    if (s_rec) {
        if (s_rec_last >= 0) fprintf(s_rec, "E %ld\n", s_rec_last);
        fclose(s_rec);
    }
    if (s_rep_f) fclose(s_rep_f);
    if (s_meta != s_rep) free(s_meta);
    free(s_rep);
    s_rec = s_rep_f = 0;
    s_rep = s_rep_pos = s_meta = 0;
}

/* --save ФАЙЛ: saves.dat — сам ФАЙЛ, volume.dat (гучність музики, моно) — ФАЙЛ.vol, trophies.dat (досягнення) — ФАЙЛ.ach */
#define SAVE_N 3
static const char *const s_save_name[SAVE_N] = { "saves.dat", "volume.dat", "trophies.dat" };
static const char *const s_save_ext[SAVE_N] = { "", ".vol", ".ach" };
static char s_save_path[SAVE_N][136];
static void save_persist(const char *name, const char *data, unsigned long size, int deleted) {
    FILE *f;
    int k;
    for (k = 0; k < SAVE_N && strcmp(name, s_save_name[k]); k++) {}
    /* scrSaveUnlocked, scrSaveVol: file_delete, потім запис — видалення пропускаємо, інакше збій між ними лишив би без файла */
    if (deleted || k == SAVE_N || ir_replaying()) return;
    f = fopen(s_save_path[k], "wb");
    if (!f || fwrite(data, 1, size, f) != size) printf("[save] ERROR: cannot write %s\n", s_save_path[k]);
    else printf("[save] %s: %lu B\n", s_save_path[k], size);
    if (f) fclose(f);
}
int ir_save_open(const char *path) {
    static char buf[4096];
    int k, ok = 0;
    gm_vfs_persist_hook = save_persist;
    for (k = 0; k < SAVE_N; k++) {
        FILE *f;
        size_t n;
        snprintf(s_save_path[k], sizeof s_save_path[k], "%.127s%s", path, s_save_ext[k]);
        f = fopen(s_save_path[k], "rb");
        if (!f) continue;
        n = fread(buf, 1, sizeof buf, f);
        fclose(f);
        if (!n) continue;
        gm_vfs_put(s_save_name[k], buf, (unsigned long)n);
        if (k == 0) ok = 1;
    }
    return ok;
}
