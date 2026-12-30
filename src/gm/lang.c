/*
 * lang.c — інші мови (R8). DEVIATION(D-101): українська — запит автора; DEVIATION(D-105): сім мов порту Updated — його рядки й шрифти.
 *
 * Рядки гри лишаються англійськими: логіка порівнює їх (scrGetMaxpoints — назву рівня, objScoreDetails рахує слова в списку бонусів, екран
 * CONTROLS — назви дій), вони входять у збереження й у хеш стану. Перекладається лише показ: код гри кличе gmt_* замість gmb_* для функцій, що
 * малюють і міряють текст (codegen_c.py: LANG_ARGS), а ті підставляють переклад і шрифт із кирилицею. Мова 0 — виклик передається без змін.
 *
 * Одиниця — сегмент між «#». Ключ — FNV-1a великими літерами (tools/loc/po.py: key); спершу точний, потім із «місцями» замість цифр і тексту в
 * лапках: "5x Combo x2" → «\3x COMBO x\3». Місця — по черзі (\3) або за номером (\4 — перше, \5 — друге: «1989年4月3日»). Порожній переклад —
 * теж переклад: увесь текст репліки — в сусідньому рядку. Репліка з двох рядків спершу шукається парою (gm_tr_pair).
 *
 * Таблиця й шрифти — build/game/gm_lang.inc (tools/gmlc/pack_lang.py). Кодування однобайтове, як рядки GM: українська — CP1251, шість європейських
 * мов порту — спільна таблиця на 128 знаків. Тексти стиснуто, розпакована — лише вибрана мова (≈ 40 КБ). Без перекладів пункту меню немає.
 *
 * Японська має ≈ 780 знаків, тож у її тексті знак — номер із двох байтів (0x80 | n >> 7, 0x80 | n & 127), а в рядку для показу — знову один байт:
 * коди 128–255 — 128 комірок, у які знаки потрапляють за потреби (ja_slot; найдавніше вживаний поступається). Гліфи комірок — у gm_ja_glyphs, на
 * які вказують описи японських шрифтів. Так увесь код малювання, вимірювання й перенесення лишається тим самим, що й для решти мов.
 */
#include <stdio.h>
#include <string.h>

#include "rt.h"
#include "gm_data.h"
#include "hm_tail.h"
#include "lang.h"
#include <stdlib.h>
#include <zlib.h>
typedef struct { char code[3], label[3]; int raw, zn, glyphs, kind; const unsigned char *z, *fonts, *upper; } LangDef;   /* glyphs — де в raw гліфи японської; kind — набір шрифтів */
#include "gm_lang.inc"   /* LANG_KEYS, s_key[] за зростанням, s_lang[] — опис мов, s_menu[] — порядок у меню */

int gm_lang HM_BSS_TAIL = 0;
static unsigned char *s_raw HM_BSS_TAIL = 0;   /* мова gm_lang: LANG_KEYS × u16 — зсув тексту (0xFFFF — немає), далі самі тексти */
int gm_lang_item HM_BSS_TAIL = -1;
static int (*s_fonts)(int kind) HM_BSS_TAIL = 0;
int gm_lang_own HM_BSS_TAIL = 0;   /* мова порту, а шрифт — самої гри: у ньому лише ASCII, і написи англійські — з ними все як в англійській грі */

#if LANG_JA_FONTS
/* Гліфи в raw: для кожного шрифту — кількість (u16), далі записи за зростанням номера знака: номер, x, y (u16), ширина, крок, зсув x (u8, u8, s8), 0.
 * Знаки 0–94 — ASCII 32–126, вони в таблиці завжди. Висоту рядка всім кодам задає s_ja_line: гра міряє рядок найвищим гліфом (font_line_height). */
#define JA_REC 10
typedef struct {
    unsigned at[128], now;              /* коли комірку вжито востаннє */
    unsigned short id[128];             /* її знак + 1; 0 — вільна */
    unsigned char of[LANG_JA_CHARS];    /* комірка знака + 1 */
} Ja;
static Ja *s_ja HM_BSS_TAIL = 0;        /* є, лише коли вибрано японську */
static HM_TAIL int u16(const unsigned char *p) { return p[0] | p[1] << 8; }
static HM_TAIL void ja_glyph(int font, const unsigned char *t, int code, int id) {
    short *g = gm_ja_glyphs[font][code];
    int a = 0, b = u16(t) - 1;
    g[0] = g[1] = g[2] = g[5] = 0;
    g[3] = g[4] = s_ja_line[font];   /* знака в цьому шрифті немає: пропуск на всю ширину (pack_lang.py стежить, щоб такого не було) */
    while (a <= b) {
        int m = (a + b) / 2, k = u16(t + 2 + JA_REC * m);
        const unsigned char *r = t + 2 + JA_REC * m;
        if (k == id) { g[0] = (short)u16(r + 2); g[1] = (short)u16(r + 4); g[2] = r[6]; g[4] = r[7]; g[5] = (signed char)r[8]; return; }
        if (k < id) a = m + 1; else b = m - 1;
    }
}
static HM_TAIL void ja_glyphs(int code, int id) {
    const unsigned char *t = s_raw + s_lang[gm_lang].glyphs;
    int f;
    for (f = 0; f < LANG_JA_FONTS; f++, t += 2 + JA_REC * u16(t)) ja_glyph(f, t, code, id);
}
static HM_TAIL char ja_slot(int id) {
    Ja *j = s_ja;
    int k = j->of[id] - 1, i;
    if (k < 0) {
        for (k = 0, i = 1; i < 128; i++) if (j->at[i] < j->at[k]) k = i;
        if (j->id[k]) j->of[j->id[k] - 1] = 0;
        j->id[k] = (unsigned short)(id + 1);
        j->of[id] = (unsigned char)(k + 1);
        ja_glyphs(128 + k, id);
    }
    j->at[k] = ++j->now;
    return (char)(128 + k);
}
#endif
/* знак перекладу → байт для показу; *t — на останньому байті знака; use = 0 — лише порахувати */
static HM_TAIL char letter(const char **t, int use) {
#if LANG_JA_FONTS
    if ((unsigned char)**t >= 128 && s_ja) {
        int id = ((unsigned char)(*t)[0] & 127) << 7 | ((unsigned char)(*t)[1] & 127);
        ++*t;
        return use ? ja_slot(id) : (char)128;
    }
#endif
    (void)use;
    return **t;
}

HM_TAIL void gm_lang_on_fonts(int (*fn)(int kind)) {   /* мову могли вибрати й раніше (--lang) */
    s_fonts = fn;
    if (!fn(s_lang[gm_lang].kind)) gm_lang_set(0);
}
HM_TAIL int gm_lang_have(void) { return LANG_KEYS > 0; }
HM_TAIL int gm_lang_by_code(const char *code) {
    int k;
    for (k = 1; k < LANG_COUNT; k++) if (s_lang[k].zn && !strcmp(s_lang[k].code, code)) return k;
    return 0;
}
HM_TAIL int gm_lang_set(int id) {
    unsigned char *raw = 0;
#if LANG_JA_FONTS
    Ja *ja = 0;
    int k;
#endif
    if (id < 0 || id >= LANG_COUNT || !s_lang[id].zn) id = 0;
    if (id == gm_lang) return id;
    if (id) {
        z_stream z;
        int r;
        memset(&z, 0, sizeof z);
        raw = (unsigned char *)malloc((size_t)s_lang[id].raw);
#if LANG_JA_FONTS
        if (raw && s_lang[id].glyphs && !(ja = (Ja *)calloc(1, sizeof *ja))) { free(raw); raw = 0; }
#endif
        if (!raw) { printf("[lang] %s: no memory\n", s_lang[id].code); return gm_lang; }
        z.next_in = (unsigned char *)s_lang[id].z; z.avail_in = (unsigned)s_lang[id].zn;
        z.next_out = raw; z.avail_out = (unsigned)s_lang[id].raw;
        r = inflateInit(&z);
        if (r == Z_OK) { r = inflate(&z, Z_FINISH); inflateEnd(&z); }
        if (r != Z_STREAM_END || z.avail_out) {
            printf("[lang] %s: bad data %d\n", s_lang[id].code, r);
            free(raw);
#if LANG_JA_FONTS
            free(ja);
#endif
            return gm_lang;
        }
    }
    if (s_fonts && !s_fonts(s_lang[id].kind)) {
        printf("[lang] %s: no memory for the fonts\n", s_lang[id].code);
        free(raw);
#if LANG_JA_FONTS
        free(ja);
#endif
        return gm_lang;
    }
    free(s_raw);
    s_raw = raw;
    gm_lang_own = 0;
    gm_lang = id;
#if LANG_JA_FONTS
    free(s_ja);
    s_ja = ja;
    for (k = 0; ja && k < 256; k++) ja_glyphs(k, k > 32 && k < 127 ? k - 32 : 0);
#endif
    return id;
}

#define HOLE 3
#define HOLES 8
typedef struct { const char *p; int n, quoted; } Hole;

static HM_TAIL const char *find(unsigned h) {
    int a = 0, b = LANG_KEYS - 1;
    while (a <= b) {
        int m = (a + b) / 2;
        if (s_key[m] == h) {
            unsigned at = (unsigned)s_raw[2 * m] | (unsigned)s_raw[2 * m + 1] << 8;
            return at == 0xFFFFu ? 0 : (const char *)s_raw + 2 * LANG_KEYS + at;
        }
        if (s_key[m] < h) a = m + 1; else b = m - 1;
    }
    return 0;
}
/* ключ сегмента; norm — цифри й текст у лапках → HOLE, їхні місця — у holes */
static HM_TAIL unsigned key(const char *s, int n, int norm, Hole *holes, int *nh) {
    unsigned h = 0x811C9DC5u;
    int i = 0, k, quote = -1;
    *nh = 0;
    while (i < n) {
        unsigned c = (unsigned char)s[i];
        int len = 0;
        if (norm && c >= '0' && c <= '9') while (i + len < n && s[i + len] >= '0' && s[i + len] <= '9') len++;
        else if (norm && c == '"' && quote < 0) {
            for (k = i + 1; k < n && s[k] != '"'; k++) {}
            if (k < n && k > i + 1) quote = k, h = (h ^ '"') * 0x01000193u, i++, len = k - i;
        }
        if (len) {
            if (*nh < HOLES) { holes[*nh].p = s + i; holes[*nh].n = len; holes[*nh].quoted = i + len == quote; }
            ++*nh;
            i += len;
            c = HOLE;
        } else {
            i++;
            if (c >= 'a' && c <= 'z') c -= 32;
        }
        h = (h ^ c) * 0x01000193u;
    }
    return h;
}
static HM_TAIL char up(char ch) {
    unsigned c = (unsigned char)ch;
    if (c >= 128) return (char)s_lang[gm_lang].upper[c - 128];
    return c >= 'a' && c <= 'z' ? (char)(c - 32) : ch;
}
/* переклад сегмента → довжина; out = 0 — лише порахувати; *hit — щось перекладено */
static HM_TAIL int segment(const char *s, int n, char *out, int *hit, int depth) {
    Hole holes[HOLES];
    const char *t = 0;
    int i, o = 0, nh = 0, a = 0, b = n, lower = 0, letters = 0, take = 0;
#define PUT(c) do { if (out) out[o] = (c); o++; } while (0)
    while (a < b && s[a] == ' ') a++;
    while (b > a && s[b - 1] == ' ') b--;
    if (b - a >= 2) {
        t = find(key(s + a, b - a, 0, holes, &nh));
        if (!t) {
            t = find(key(s + a, b - a, 1, holes, &nh));
            if (nh > HOLES) t = 0;
        }
    }
    if (!t && b - a > 2 && s[a] == '"' && s[b - 1] == '"' && depth < 2) {   /* саме значення в лапках */
        for (i = 0; i <= a; i++) PUT(s[i]);
        o += segment(s + a + 1, b - a - 2, out ? out + o : 0, hit, depth + 1);
        for (i = b - 1; i < n; i++) PUT(s[i]);
        return o;
    }
    if (!t && a == 0 && b == n && n > 2 && s[n - 1] == '/') {   /* «YES/»: ширина слова зі скісною — місце для «NO» (objLevelSelect) */
        o = segment(s, n - 1, out, hit, depth);
        PUT('/');
        return o;
    }
    if (!t) { for (i = 0; i < n; i++) PUT(s[i]); return o; }
    *hit = 1;
    for (i = a; i < b; i++) { lower |= s[i] >= 'a' && s[i] <= 'z'; letters |= s[i] >= 'A' && s[i] <= 'Z'; }
    for (i = 0; i < a; i++) PUT(' ');
    for (; *t; t++) {
        int k = *t == HOLE ? take++ : *t > HOLE && *t <= HOLE + 2 ? *t - HOLE - 1 : -1;   /* \6 і далі — не місця */
        if (k >= 0) {
            if (k < nh && k < HOLES) {
                const Hole *q = &holes[k];
                if (q->quoted && depth < 2) o += segment(q->p, q->n, out ? out + o : 0, hit, depth + 1);
                else for (i = 0; i < q->n; i++) PUT(q->p[i]);
            }
        } else {
            char c = letter(&t, out != 0);
            PUT(letters && !lower ? up(c) : c);
        }
    }
    for (i = b; i < n; i++) PUT(' ');
#undef PUT
    return o;
}
static HM_TAIL int whole(const char *s, char *out, int *hit) {
    int o = 0;
    for (;;) {
        int n = 0;
        while (s[n] && s[n] != '#') n += s[n] == '\\' && s[n + 1] == '#' ? 2 : 1;
        o += segment(s, n, out ? out + o : 0, hit, 0);
        s += n;
        if (out) out[o] = *s;   /* '#' або кінець */
        if (!*s) return o;
        o++; s++;
    }
}
#ifndef _EE
/* --lang uk --lang-log: рядки з латиницею, для яких перекладу немає (кожен раз), — чи нічого не пропустив tools/loc/extract.py */
int gm_lang_log = 0;
static void miss(const char *s) {
    static unsigned seen[4096];
    unsigned h;
    int nh, k, let = 0;
    Hole q[HOLES];
    for (k = 0; s[k]; k++) let += (s[k] >= 'A' && s[k] <= 'Z') || (s[k] >= 'a' && s[k] <= 'z');
    if (let < 2) return;
    for (k = 0; s[k]; k++) if ((unsigned char)s[k] >= 0x80) return;   /* уже переклад */
    h = key(s, k, 1, q, &nh);
    for (k = (int)(h & 4095u); seen[k]; k = (k + 1) & 4095) if (seen[k] == h) return;
    seen[k] = h;
    printf("[lang] miss: %s\n", s);
}
#endif
#if !defined _EE && LANG_JA_FONTS
static int s_ja_now = -1;   /* --lang ja --lang-log: знаки, яких немає в шрифті, що зараз увімкнено (pack_lang.py: ja_chars) */
static void no_glyph(const char *s) {
    static unsigned char seen[LANG_JA_FONTS][LANG_JA_CHARS];
    for (; *s && s_ja_now >= 0; s++) if ((unsigned char)*s >= 128 && !gm_ja_glyphs[s_ja_now][(unsigned char)*s][2]) {
        int id = s_ja->id[(unsigned char)*s - 128] - 1;
        if (id > 0 && !seen[s_ja_now][id]) { seen[s_ja_now][id] = 1; printf("[lang] no glyph: font %d char %d\n", s_ja_now, id); }
    }
}
#endif
#ifndef _EE
int gm_lang_char(int code) {   /* лише ПК: який знак японської зараз у комірці code; іншими мовами — сам код */
#if LANG_JA_FONTS
    if (code >= 128 && s_ja) return s_ja->id[code - 128] + 255;   /* номер знака + 256; 0 знаків — 255 */
#endif
    return code;
}
#endif
/* Рядок для показу: переклад (gm_str_alloc) або той самий вказівник */
HM_TAIL const char *gm_tr(const char *s) {
    int hit = 0, n;
    char *o;
    if (!gm_lang || !s || !*s) return s;
    n = whole(s, 0, &hit);
#ifndef _EE
    if (!hit && gm_lang_log) miss(s);
#endif
    if (!hit || !(o = gm_str_alloc((size_t)n))) return s;
    whole(s, o, &hit);
    if (gm_lang_own) {   /* «NIGEL LOWRIE» у титрах: перекладено як назву досягнення; «additional graphics» — той самий текст іншими літерами */
        int same = 1;
        for (n = 0; o[n]; n++) {
            if ((unsigned char)o[n] >= 128) return s;
            if (same && up(o[n]) != up(s[n])) same = 0;
        }
        if (same && !s[n]) return s;
    }
#if !defined _EE && LANG_JA_FONTS
    if (gm_lang_log && s_ja) no_glyph(o);
#endif
    return o;
}

/* Репліка з двох рядків: той самий англійський рядок у різних розмовах порт перекладає по-різному або розбиває фразу інакше. Є запис пари — беруться
 * обидва рядки з нього; інакше — кожен окремо (gm_tr) */
static HM_TAIL const char *pair_part(const char *t, int upper, int *ok) {   /* текст до кінця або роздільника 31 */
    const char *p;
    char *o;
    int n = 0;
    for (p = t; *p && *p != 31; p++) { letter(&p, 0); n++; }
    if (!(o = gm_str_alloc((size_t)n))) { *ok = 0; return t; }
    for (n = 0, p = t; *p && *p != 31; p++) { char c = letter(&p, 1); o[n++] = upper ? up(c) : c; }
    o[n] = 0;
    return o;
}
static HM_TAIL int tr_pair(const char **a, const char **b) {
    char buf[256];
    const char *t, *m;
    int na = (int)strlen(*a), nb = (int)strlen(*b), nh, k, lower = 0, letters = 0, ok = 1;
    Hole q[HOLES];
    while (na && (*a)[na - 1] == ' ') na--;
    while (nb && (*b)[nb - 1] == ' ') nb--;
    if (!na || na + nb + 2 > (int)sizeof buf) return 0;
    memcpy(buf, *a, (size_t)na);
    buf[na] = 31;
    memcpy(buf + na + 1, *b, (size_t)nb);
    if (!(t = find(key(buf, na + 1 + nb, 0, q, &nh))) || !(m = strchr(t, 31))) return 0;
    for (k = 0; k < na + 1 + nb; k++) { lower |= buf[k] >= 'a' && buf[k] <= 'z'; letters |= buf[k] >= 'A' && buf[k] <= 'Z'; }
    t = pair_part(t, letters && !lower, &ok);
    m = pair_part(m + 1, letters && !lower, &ok);
    if (ok) { *a = t; *b = m; }
    return ok;
}

#define BIL(n) HM_TAIL GMValue gmb_##n(GMCtx *ctx, int argc, const GMValue *argv)
#define UNUSED (void)ctx; (void)argc; (void)argv
extern int gm_upd_menu;
BIL(hm_lang_item) { UNUSED; return gm_num(LANG_KEYS > 0 && gm_lang_item != 0 && gm_upd_menu && gm_pad_layout == GM_LAYOUT_PS ? (gm_real)1 : (gm_real)0); }
BIL(hm_lang) {   /* hm_lang() — мова; hm_lang(x) — задати */
    (void)ctx;
    if (argc && gm_lang_item != 0) gm_lang_set(gm_round_int(argv[0].r));
    return gm_num((gm_real)gm_lang);
}
BIL(hm_lang_next) {   /* hm_lang_next(крок) — наступна мова меню; до HMREC 21 мов було дві */
    int k, at = 0, step = argc && argv[0].r < 0 ? -1 : 1;
    (void)ctx;
    if (!(gm_rec_ver >= 21)) return gm_num((gm_real)(gm_lang ? 0 : 1));
    for (k = 0; k < LANG_MENU; k++) if (s_menu[k] == gm_lang) at = k;
    return gm_num((gm_real)s_menu[(at + step + LANG_MENU) % LANG_MENU]);
}
BIL(hm_lang_name) { GMValue v; UNUSED; v.r = 0; v.s = s_lang[gm_lang].label; return v; }   /* підпис у меню: EN, FR… */

/* ---- переклад, довший за своє місце ----
 * Українські назви часто довші за англійські, а гра малює їх одним рядком. Англійські вміщуються (або для них є D-80), тож без перекладу всі
 * ці функції повертають те, що отримали, і кадри ті самі. */
GMValue gmb_string_width(GMCtx *, int, const GMValue *);
static HM_TAIL int text_w(const char *s) { GMValue a; a.r = 0; a.s = s; return gm_round_int(gmb_string_width(0, 1, &a).r); }
static HM_TAIL int visible(int *left) {   /* ширина видимої частини view; left — скільки обрізано ліворуч (D-80) */
    int m[4];
    *left = 0;
    if (!gm_hud_crop || !gm_hud_crop(m)) return gm_state.views[0].wview;
    *left = m[0];
    return gm_state.views[0].wview - m[0] - m[2];
}
/* s у два рядки ('#'), якщо s · k ширший за lim. Розрив — на пробілі ('#' замість нього: довжина та сама, бо картка глави веде лічильники за
 * номером літери), з hyphen — ще й після дефіса. Найкращий — той, де ширший рядок найвужчий, і бажано не після слова з 1–2 літер («З», «ТА») */
HM_TAIL const char *gm_two_rows(const char *s, gm_real k, int lim, int hyphen) {
    int n, i, word = 0, best = -1, best_rank = 3, best_w = 0;
    char *o, *t;
    if (!gm_lang || gm_lang_own || !s || strchr(s, '#') || (gm_real)text_w(s) * k <= (gm_real)lim) return s;
    n = (int)strlen(s);
    if (!(t = gm_str_alloc((size_t)n))) return s;
    for (i = 1; i < n - 1; i++) {
        int cut = s[i] == ' ' ? i : hyphen && s[i] == '-' ? i + 1 : 0, w, w2, rank;
        if (!cut) continue;
        memcpy(t, s, (size_t)cut);
        t[cut] = 0;
        w = text_w(t);
        w2 = text_w(s + i + 1);
        if (w2 > w) w = w2;
        rank = (gm_real)w * k > (gm_real)lim ? 2 : i - word <= 2;
        if (rank < best_rank || (rank == best_rank && w < best_w)) { best = i; best_rank = rank; best_w = w; }
        word = i + 1;
    }
    memcpy(t, s, (size_t)n + 1);   /* збирач рядків крокує за strlen */
    if (best < 0) return s;
    if (s[best] == ' ') { t[best] = '#'; return t; }
    if (!(o = gm_str_alloc((size_t)n + 1))) return s;
    memcpy(o, s, (size_t)best + 1);
    o[best + 1] = '#';
    memcpy(o + best + 2, s + best + 1, (size_t)(n - best));
    return o;
}
/* hm_two(s, k, поля, дефіс) — gm_two_rows для видимої ширини без полів */
BIL(hm_two) {
    int left;
    GMValue v = argv[0];
    UNUSED;
    v.s = gm_two_rows(argv[0].s, argv[1].r, visible(&left) - gm_round_int(argv[2].r), argv[3].r != 0);
    return v;
}
/* hm_pick(s, t, x0, x1) — s, а якщо він не вміщується від x0 (біля лівого краю, hm_anchor) до x1, то коротший t */
BIL(hm_pick) {
    int left;
    UNUSED;
    visible(&left);
    return argv[gm_lang && (gm_real)text_w(argv[0].s) > argv[3].r - argv[2].r - (gm_real)left ? 1 : 0];
}

/* D-105: стовпчик подробиць у виборі глави (updated_menu.py: _INFO), пункти паузи; x — лівий край у світі, поле до видимого правого краю — 4.
 * Тут, а не в draw.c: кожен новий виклик його text_size — і GCC зсуває гарячі функції (nmcmp).
 *  hm_over(w, x)                  на скільки рядок шириною w від x виходить за край (0 — вміщується);
 *  hm_wrap_to(s, x)               s, перенесений по словах так, щоб від x вміститися;
 *  hm_text_pitch(x, y, s, крок)   рядки s через «крок» пікселів → y наступного */
static HM_TAIL int right_of(int x) { int left, w = visible(&left); return left + w - 4 - x; }
BIL(hm_over) { int d = gm_round_int(argv[0].r) - right_of(gm_round_int(argv[1].r)); UNUSED; return gm_num((gm_real)(d > 0 ? d : 0)); }
BIL(hm_wrap_to) {
    int mx = right_of(gm_round_int(argv[1].r)), n = (int)strlen(argv[0].s), i, space = 0;
    GMValue v = argv[0];
    char *o, *line;
    UNUSED;
    if (text_w(v.s) <= mx || !(o = gm_str_alloc((size_t)n))) return v;
    memcpy(o, v.s, (size_t)n + 1);
    for (line = o, i = 1; i <= n; i++) if (v.s[i] == ' ' || !v.s[i]) {
        o[i] = 0;
        if (space && text_w(line) > mx) { o[space] = '#'; line = o + space + 1; }
        o[i] = v.s[i];
        space = i;
    }
    v.s = o;
    return v;
}
GMValue gmb_draw_text(GMCtx *, int, const GMValue *);
BIL(hm_text_pitch) {
    const char *s = argv[2].s;
    char buf[128];
    GMValue a[3] = { argv[0], argv[1], { 0, buf } };
    UNUSED;
    for (;; s++) {
        size_t len = strcspn(s, "#"), n = len < sizeof buf ? len : sizeof buf - 1;
        memcpy(buf, s, n);
        buf[n] = 0;
        gmb_draw_text(ctx, 3, a);
        a[1].r += argv[3].r;
        s += len;
        if (!*s) return a[1];
    }
}

/* gmt_*: те саме, що gmb_*, з перекладеними рядками. Для коду гри й написів рушія (card.c, achieve.c) */
#define TR(n, i, j) GMValue gmb_##n(GMCtx *, int, const GMValue *); \
    HM_TAIL GMValue gmt_##n(GMCtx *ctx, int argc, const GMValue *argv) { \
        GMValue a[10]; int k; \
        if (!gm_lang || argc > 10) return gmb_##n(ctx, argc, argv); \
        for (k = 0; k < argc; k++) { a[k] = argv[k]; if ((k == (i) || k == (j)) && a[k].s) a[k].s = gm_tr(a[k].s); } \
        return gmb_##n(ctx, argc, a); }
#define PAIR(n, i, j) GMValue gmb_##n(GMCtx *, int, const GMValue *); \
    HM_TAIL GMValue gmt_##n(GMCtx *ctx, int argc, const GMValue *argv) { \
        GMValue a[10]; int k; \
        if (!gm_lang || argc > 10 || argc <= (j)) return gmb_##n(ctx, argc, argv); \
        for (k = 0; k < argc; k++) a[k] = argv[k]; \
        if (a[i].s && a[j].s && !tr_pair(&a[i].s, &a[j].s)) { a[i].s = gm_tr(a[i].s); a[j].s = gm_tr(a[j].s); } \
        return gmb_##n(ctx, argc, a); }
#define LANG_FN(n, i, j) TR(n, i, j)
#define LANG_PAIR(n, i, j) PAIR(n, i, j)
#include "lang_fns.h"
GMValue gmb_draw_set_font(GMCtx *, int, const GMValue *);
HM_TAIL GMValue gmt_draw_set_font(GMCtx *ctx, int argc, const GMValue *argv) {
    GMValue a;
    int i = argc ? gm_round_int(argv[0].r) : -1;
    gm_lang_own = 0;
    if (!gm_lang || i < 0 || i >= LANG_FONTS || !s_lang[gm_lang].fonts[i]) {
        gm_lang_own = gm_lang && s_lang[gm_lang].kind > 0;   /* fntPart, fntBands…: у порту інших літер для них немає */
        return gmb_draw_set_font(ctx, argc, argv);
    }
    a = gm_num((gm_real)s_lang[gm_lang].fonts[i]);
#if !defined _EE && LANG_JA_FONTS
    if (s_ja) for (s_ja_now = LANG_JA_FONTS - 1; s_ja_now >= 0 && gm_fonts[s_lang[gm_lang].fonts[i]].glyphs != (const short (*)[6])gm_ja_glyphs[s_ja_now]; ) s_ja_now--;
#endif
    return gmb_draw_set_font(ctx, 1, &a);
}
/* DEVIATION(D-105): англійські написи (назви глав, рівнів і масок, титри епілогу) порт кожною мовою малює порожнистими літерами гри: fntLevelSelect,
 * fntChapter, fntBikerCredits, — а не їхніми замінами *_INT і *_JP. hm_base_font(f) — для мов порту шрифт самої гри; інакше — як draw_set_font. */
BIL(hm_base_font) {
    if (!gm_lang || s_lang[gm_lang].kind <= 0) return gmt_draw_set_font(ctx, argc, argv);   /* українська (0) ці назви перекладає */
    gm_lang_own = 1;
#if !defined _EE && LANG_JA_FONTS
    s_ja_now = -1;
#endif
    return gmb_draw_set_font(ctx, argc, argv);
}
