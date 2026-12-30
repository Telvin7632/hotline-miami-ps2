/*
 * plat_gl.c — графічна платформа PC: OpenGL 2.1 (фіксований конвеєр, як D3D8 у GM8).
 * Текстури — з build/game/textures.bin (zlib + RGBA), завантажуються ліниво.
 * Поверхні — FBO. Туман d3d_set_fog — GL_COMBINE: колір = колір туману, альфа = альфа текстури.
 */
#include "input_record.h"
#include "gl_ext.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "gm_platform.h"
#include "rt.h"

#ifdef _WIN32
#define HM_GLEXT_DEF(t, n) t hm_##n;
HM_GLEXT_LIST(HM_GLEXT_DEF)
#undef HM_GLEXT_DEF
int plat_gl_load_ext(void *(*getproc)(const char *name)) {
    int ok = 1;
#define HM_GLEXT_LOAD(t, n) if (!(hm_##n = (t)getproc(#n))) { fprintf(stderr, "[gl] %s: немає\n", #n); ok = 0; }
    HM_GLEXT_LIST(HM_GLEXT_LOAD)
#undef HM_GLEXT_LOAD
    return ok;
}
#else
int plat_gl_load_ext(void *(*getproc)(const char *name)) { (void)getproc; return 1; }
#endif

/* ---- текстури з textures.bin ---- */
typedef struct { unsigned char kind; unsigned short index, frame, w, h; unsigned offset, zsize; GLuint tex; } TexEntry;
static unsigned char *s_file;
static TexEntry *s_tex;
static int s_ntex;
static int *s_lookup;   /* відкрита адресація: ключ → індекс у s_tex */
static int s_lookup_cap, s_lookup_shift;

static unsigned key_of(int kind, int index, int frame) { return ((unsigned)kind << 28) ^ ((unsigned)index << 12) ^ (unsigned)frame; }
static int lookup(int kind, int index, int frame) {
    unsigned k = key_of(kind, index, frame), h = (k * 2654435761u) >> s_lookup_shift;
    while (s_lookup[h] >= 0) {
        TexEntry *e = &s_tex[s_lookup[h]];
        if (e->kind == kind && e->index == index && e->frame == frame) return s_lookup[h];
        h = (h + 1) & (unsigned)(s_lookup_cap - 1);
    }
    return -1;
}

int plat_gl_load_textures(const char *path) {
    FILE *f = fopen(path, "rb");
    long n;
    int k, bits;
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 8 || !(s_file = (unsigned char *)malloc((size_t)n))) { fclose(f); return 0; }
    if (fread(s_file, 1, (size_t)n, f) != (size_t)n) { free(s_file); s_file = 0; fclose(f); return 0; }
    fclose(f);
    if (memcmp(s_file, "HMTX", 4) != 0) { free(s_file); s_file = 0; return 0; }
    memcpy(&s_ntex, s_file + 4, 4);
    if (s_ntex <= 0 || 8 + 20L * (long)s_ntex > n) { free(s_file); s_file = 0; s_ntex = 0; return 0; }
    s_tex = (TexEntry *)calloc((size_t)s_ntex, sizeof(TexEntry));
    for (s_lookup_cap = 1, bits = 0; s_lookup_cap < s_ntex * 2; s_lookup_cap <<= 1, bits++) {}
    s_lookup_shift = 32 - bits;
    s_lookup = (int *)malloc(sizeof(int) * (size_t)s_lookup_cap);
    if (!s_tex || !s_lookup) {
        free(s_tex); free(s_lookup); free(s_file);
        s_tex = 0; s_lookup = 0; s_file = 0; s_ntex = 0;
        return 0;
    }
    for (k = 0; k < s_lookup_cap; k++) s_lookup[k] = -1;
    for (k = 0; k < s_ntex; k++) {
        const unsigned char *p = s_file + 8 + 20 * k;
        unsigned h;
        s_tex[k].kind = p[0];
        memcpy(&s_tex[k].index, p + 2, 2);
        memcpy(&s_tex[k].frame, p + 4, 2);
        memcpy(&s_tex[k].w, p + 6, 2);
        memcpy(&s_tex[k].h, p + 8, 2);
        memcpy(&s_tex[k].offset, p + 12, 4);
        memcpy(&s_tex[k].zsize, p + 16, 4);
        if ((unsigned long)s_tex[k].offset + (unsigned long)s_tex[k].zsize > (unsigned long)n) continue;
        h = (key_of(s_tex[k].kind, s_tex[k].index, s_tex[k].frame) * 2654435761u) >> s_lookup_shift;
        while (s_lookup[h] >= 0) h = (h + 1) & (unsigned)(s_lookup_cap - 1);
        s_lookup[h] = k;
    }
    return s_ntex;
}

static int s_interp;
static void tex_params(void) {
    GLint f = s_interp ? GL_LINEAR : GL_NEAREST;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

static GLuint tex_get(TexEntry *e) {
    if (!e->tex) {
        uLongf sz = (uLongf)e->w * e->h * 4;
        unsigned char *px = (unsigned char *)malloc(sz);
        if (!px) return 0;
        if (uncompress(px, &sz, s_file + e->offset, e->zsize) != Z_OK) { free(px); return 0; }
        gm_cow_pixels(e->kind, e->index, (unsigned *)(void *)px, (unsigned long)e->w * e->h);
        glGenTextures(1, &e->tex);
        glBindTexture(GL_TEXTURE_2D, e->tex);
        tex_params();
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, e->w, e->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        free(px);
    }
    return e->tex;
}

void plat_textures_reload(void) {
    int k;
    for (k = 0; k < s_ntex; k++) if (s_tex[k].tex) { glDeleteTextures(1, &s_tex[k].tex); s_tex[k].tex = 0; }
}

/* ---- поверхні ---- */
#define MAX_SURF 64
typedef struct { int used, w, h; GLuint fbo, tex; } Surf;
static Surf s_surf[MAX_SURF];
static int s_target = -1;

int plat_surface_create(int w, int h) {
    int k;
    if (w <= 0 || h <= 0) return -1;
    for (k = 0; k < MAX_SURF; k++) if (!s_surf[k].used) break;
    if (k == MAX_SURF) return -1;
    s_surf[k].used = 1; s_surf[k].w = w; s_surf[k].h = h;
    glGenTextures(1, &s_surf[k].tex);
    glBindTexture(GL_TEXTURE_2D, s_surf[k].tex);
    tex_params();
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
    glGenFramebuffers(1, &s_surf[k].fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, s_surf[k].fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_surf[k].tex, 0);
    {   /* увесь FBO: glClear підпорядковується ножицям, активним під час малювання (аудит 2026-12-16, P1.7.1) */
        GLboolean sc = glIsEnabled(GL_SCISSOR_TEST);
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        if (sc) glEnable(GL_SCISSOR_TEST);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, s_target >= 0 ? s_surf[s_target].fbo : 0);
    return k;
}
void plat_surface_free(int id) {
    if (!plat_surface_exists(id)) return;
    if (s_target == id) plat_surface_target(-1);
    glDeleteFramebuffers(1, &s_surf[id].fbo);
    glDeleteTextures(1, &s_surf[id].tex);
    memset(&s_surf[id], 0, sizeof(Surf));
}
int plat_surface_exists(int id) { return id >= 0 && id < MAX_SURF && s_surf[id].used; }
int plat_surface_size(int id, int *w, int *h) {
    if (!plat_surface_exists(id)) return 0;
    *w = s_surf[id].w; *h = s_surf[id].h; return 1;
}
void plat_surface_target(int id) {
    s_target = plat_surface_exists(id) ? id : -1;
    glBindFramebuffer(GL_FRAMEBUFFER, s_target >= 0 ? s_surf[s_target].fbo : 0);
}

int plat_tex_row(int kind, int index, int frame, int x, int y, int n, unsigned *out) {
    static int have = -1;
    static unsigned *px;
    int i = lookup(kind, index, frame), k;
    if (i < 0) return 0;
    if (have != i) {
        uLongf sz = (uLongf)s_tex[i].w * s_tex[i].h * 4;
        free(px);
        have = -1;
        if (!(px = (unsigned *)malloc(sz)) || uncompress((unsigned char *)px, &sz, s_file + s_tex[i].offset, s_tex[i].zsize) != Z_OK) return 0;
        have = i;
    }
    if (y < 0 || y >= s_tex[i].h) return 0;
    for (k = 0; k < n; k++) out[k] = x + k >= 0 && x + k < s_tex[i].w ? px[y * s_tex[i].w + x + k] : 0;
    return 1;
}
void plat_surface_recolor(int id, GMRecolorFn fn) {
    enum { ROWS = 64 };
    int w, h, ww, y, i, j;
    unsigned *px, *from;
    if (!plat_surface_exists(id)) return;
    w = s_surf[id].w; h = s_surf[id].h; ww = (w + 2) / 3;
    px = (unsigned *)malloc((size_t)w * ROWS * 3 * 4);
    from = (unsigned *)malloc((size_t)ww * ROWS * 2 * 4);
    if (!px || !from) { free(px); free(from); return; }
    for (y = 0; y < h; y += ROWS * 3) {
        int n = h - y < ROWS * 3 ? h - y : ROWS * 3;
        glBindFramebuffer(GL_FRAMEBUFFER, s_surf[id].fbo);
        glReadPixels(0, y, w, n, GL_RGBA, GL_UNSIGNED_BYTE, px);
        fn(0, y / 3, ww, ROWS, from, from + ww * ROWS);
        for (j = 0; j < n; j++)
            for (i = 0; i < w; i++) {
                unsigned f = from[j / 3 * ww + i / 3];
                if (f >> 24 && px[j * w + i] == (f | 0xFF000000u)) px[j * w + i] = from[ww * ROWS + j / 3 * ww + i / 3] | 0xFF000000u;
            }
        glBindTexture(GL_TEXTURE_2D, s_surf[id].tex);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, y, w, n, GL_RGBA, GL_UNSIGNED_BYTE, px);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, s_target >= 0 ? s_surf[s_target].fbo : 0);
    free(px); free(from);
}

/* ---- динамічні спрайти (sprite_create_from_surface, D-65): копія ділянки поверхні в окрему текстуру ---- */
#define MAX_DYN 64
typedef struct { int used, w, h; GLuint tex; } Dyn;
static Dyn s_dyn[MAX_DYN];
int plat_dyn_from_surface(int surf, int x, int y, int w, int h, int colorkey) {
    unsigned char *px;
    int k, i;
    if (!plat_surface_exists(surf) || w <= 0 || h <= 0) return -1;
    for (k = 0; k < MAX_DYN && s_dyn[k].used; k++) {}
    if (k == MAX_DYN || !(px = (unsigned char *)malloc((size_t)w * (size_t)h * 4))) return -1;
    /* FBO: рядок y текстури = рядок y у GM (згори вниз, див. projection) */
    glBindFramebuffer(GL_FRAMEBUFFER, s_surf[surf].fbo);
    glReadPixels(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glBindFramebuffer(GL_FRAMEBUFFER, s_target >= 0 ? s_surf[s_target].fbo : 0);
    if (colorkey) {   /* GM 7.0 (раннер 0x48c70c): RGB лівого нижнього пікселя (0, h−1) → альфа 0 */
        const unsigned char *kp = px + (size_t)(h - 1) * (size_t)w * 4;
        for (i = 0; i < w * h; i++)
            if (px[i * 4] == kp[0] && px[i * 4 + 1] == kp[1] && px[i * 4 + 2] == kp[2]) px[i * 4 + 3] = 0;
    }
    glGenTextures(1, &s_dyn[k].tex);
    glBindTexture(GL_TEXTURE_2D, s_dyn[k].tex);
    tex_params();
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    free(px);
    s_dyn[k].used = 1; s_dyn[k].w = w; s_dyn[k].h = h;
    return k;
}
void plat_dyn_free(int d) {
    if (d < 0 || d >= MAX_DYN || !s_dyn[d].used) return;
    glDeleteTextures(1, &s_dyn[d].tex);
    memset(&s_dyn[d], 0, sizeof(Dyn));
}

int plat_tex_size(int kind, int index, int frame, int *w, int *h) {
    int i;
    if (kind == GM_TEX_SURFACE) return plat_surface_size(index, w, h);
    if (kind == GM_TEX_DYN) {
        if (index < 0 || index >= MAX_DYN || !s_dyn[index].used) return 0;
        *w = s_dyn[index].w; *h = s_dyn[index].h; return 1;
    }
    i = lookup(kind, index, frame);
    if (i < 0) return 0;
    *w = s_tex[i].w; *h = s_tex[i].h;
    return 1;
}

/* ---- вікно / view ---- */
static int s_win_w = 1200, s_win_h = 768, s_ref_w = 1200, s_ref_h = 768;
void plat_gl_set_window(int w, int h, int ref_w, int ref_h) { s_win_w = w; s_win_h = h; s_ref_w = ref_w; s_ref_h = ref_h; }

static int s_vp_w = 1, s_vp_h = 1;   /* поточний viewport у пікселях цілі */
static void projection(gm_real x, gm_real y, gm_real w, gm_real h, gm_real angle, int flip) {
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    /* Растеризація D3D8 (GM8): центр пікселя — у цілих координатах, у GL — у +0.5. Зсув геометрії на півпікселя
     * цілі вправо й донизу (як OpenGMK render/opengl.rs: offset у матриці viewproj). «Донизу» для екрана —
     * NDC −y, для FBO (рядок 0 — верх текстури) — NDC +y. */
    glTranslated(1.0 / s_vp_w, (flip ? -1.0 : 1.0) / s_vp_h, 0);
    if (flip) glOrtho(-w / 2, w / 2, h / 2, -h / 2, -1, 1);
    else glOrtho(-w / 2, w / 2, -h / 2, h / 2, -1, 1);   /* FBO: дані зверху вниз у текстурі */
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glRotated(-(double)angle, 0, 0, 1);   /* GM8: кут view інвертований (OpenGMK make_view_matrix) */
    glTranslated(-((double)x + (double)w / 2), -((double)y + (double)h / 2), 0);
}

void plat_set_view(int sx, int sy, int sw, int sh, gm_real angle, int px, int py, int pw, int ph) {
    if (s_target >= 0) {
        glViewport(0, 0, s_surf[s_target].w, s_surf[s_target].h);
        glScissor(0, 0, s_surf[s_target].w, s_surf[s_target].h);
        s_vp_w = s_surf[s_target].w; s_vp_h = s_surf[s_target].h;
    } else {
        double kx = (double)s_win_w / s_ref_w, ky = (double)s_win_h / s_ref_h;
        int vx = (int)(px * kx), vy = (int)(py * ky), vw = (int)(pw * kx), vh = (int)(ph * ky);
        glViewport(vx, s_win_h - (vy + vh), vw, vh);
        glScissor(vx, s_win_h - (vy + vh), vw, vh);
        s_vp_w = vw > 0 ? vw : 1; s_vp_h = vh > 0 ? vh : 1;
    }
    projection((gm_real)sx, (gm_real)sy, (gm_real)sw, (gm_real)sh, angle, s_target < 0);
}
void plat_set_projection(gm_real x, gm_real y, gm_real w, gm_real h, gm_real angle) { projection(x, y, w, h, angle, s_target < 0); }

void plat_clear(unsigned c, gm_real a) {
    glClearColor((c & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, ((c >> 16) & 255) / 255.0f, (float)a);
    glClear(GL_COLOR_BUFFER_BIT);
}

static GLenum blend_factor(int f) {
    switch (f) {
    case 1: return GL_ZERO; case 2: return GL_ONE; case 3: return GL_SRC_COLOR; case 4: return GL_ONE_MINUS_SRC_COLOR;
    case 5: return GL_SRC_ALPHA; case 6: return GL_ONE_MINUS_SRC_ALPHA; case 7: return GL_DST_ALPHA;
    case 8: return GL_ONE_MINUS_DST_ALPHA; case 9: return GL_DST_COLOR; case 10: return GL_ONE_MINUS_DST_COLOR;
    case 11: return GL_SRC_ALPHA_SATURATE; default: return GL_ONE;
    }
}
void plat_set_blend(int s, int d) { glBlendFunc(blend_factor(s), blend_factor(d)); }

static int s_fog;
static unsigned s_fog_col;
void plat_set_fog(int e, unsigned c) { s_fog = e; s_fog_col = c; }
void plat_set_interpolation(int on) {
    int k;
    GLint f;
    if (s_interp == on) return;
    s_interp = on;
    f = s_interp ? GL_LINEAR : GL_NEAREST;
    for (k = 0; k < s_ntex; k++)
        if (s_tex[k].tex) { glBindTexture(GL_TEXTURE_2D, s_tex[k].tex); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f); }
    for (k = 0; k < MAX_SURF; k++)
        if (s_surf[k].used && s_surf[k].tex) { glBindTexture(GL_TEXTURE_2D, s_surf[k].tex); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f); }
    for (k = 0; k < MAX_DYN; k++)
        if (s_dyn[k].used && s_dyn[k].tex) { glBindTexture(GL_TEXTURE_2D, s_dyn[k].tex); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f); }
}

static void color(const GMVert *v) {
    glColor4ub((GLubyte)(v->color & 255), (GLubyte)((v->color >> 8) & 255), (GLubyte)((v->color >> 16) & 255),
               (GLubyte)(v->alpha < 0 ? 0 : v->alpha > 1 ? 255 : (int)(v->alpha * 255 + 0.5f)));
}

/* раннього відсікання немає: GL відсікає сам, поведінка як раніше */
int plat_draw_quad(int kind, int index, int frame, const GMVert *q) { (void)kind; (void)index; (void)frame; (void)q; return 0; }
int plat_cull_rect(gm_real *x0, gm_real *y0, gm_real *x1, gm_real *y1) { (void)x0; (void)y0; (void)x1; (void)y1; return 0; }
void plat_draw_tex_tris(int kind, int index, int frame, const GMVert *v, int n) {
    GLuint t;
    float tw, th;
    int k;
    if (kind == GM_TEX_SURFACE) {
        if (!plat_surface_exists(index)) return;
        t = s_surf[index].tex; tw = (float)s_surf[index].w; th = (float)s_surf[index].h;
    } else if (kind == GM_TEX_DYN) {
        if (index < 0 || index >= MAX_DYN || !s_dyn[index].used) return;
        t = s_dyn[index].tex; tw = (float)s_dyn[index].w; th = (float)s_dyn[index].h;
    } else {
        int i = lookup(kind, index, frame);
        if (i < 0 || !(t = tex_get(&s_tex[i]))) return;
        tw = s_tex[i].w; th = s_tex[i].h;
    }
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, t);
    if (s_fog) {
        float fc[4] = { (s_fog_col & 255) / 255.0f, ((s_fog_col >> 8) & 255) / 255.0f, ((s_fog_col >> 16) & 255) / 255.0f, 1 };
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
        glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_REPLACE);
        glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_CONSTANT);
        glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_MODULATE);
        glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_TEXTURE);
        glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_ALPHA, GL_PRIMARY_COLOR);
        glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, fc);
    } else {
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    }
    glBegin(GL_TRIANGLES);
    for (k = 0; k < n; k++) {
        color(&v[k]);
        glTexCoord2f((float)v[k].u / tw, (float)v[k].v / th);
        glVertex2f((float)v[k].x, (float)v[k].y);
    }
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

void plat_draw_color_tris(const GMVert *v, int n) {
    int k;
    glBegin(GL_TRIANGLES);
    for (k = 0; k < n; k++) { color(&v[k]); glVertex2f((float)v[k].x, (float)v[k].y); }
    glEnd();
}
/* Віяло — тими самими трикутниками через plat_draw_color_tris (gm_platform.h) */
void plat_draw_color_fan(const GMVert *v, int n) {
    GMVert t[3 * 64];
    int i, m = 0;
    for (i = 1; i + 1 < n; i++) {
        t[m++] = v[0]; t[m++] = v[i]; t[m++] = v[i + 1];
        if (m == 3 * 64) { plat_draw_color_tris(t, m); m = 0; }
    }
    if (m) plat_draw_color_tris(t, m);
}
void plat_draw_lines(const GMVert *v, int n) {
    int k;
    glBegin(GL_LINES);
    for (k = 0; k < n; k++) { color(&v[k]); glVertex2f((float)v[k].x, (float)v[k].y); }
    glEnd();
}

void plat_room_start(void) { ir_room_start(); }
void plat_frame_begin(void) {
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glEnable(GL_SCISSOR_TEST);
    plat_surface_target(-1);
    glViewport(0, 0, s_win_w, s_win_h);
    glScissor(0, 0, s_win_w, s_win_h);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
}
void plat_gl_present_save(void);
void plat_frame_end(void) { plat_surface_target(-1); plat_gl_present_save(); }   /* кадр — для plat_dyn_from_screen */

/* screen_refresh поза кадром (R1.8.7): раннер GM 7.0 показує задній буфер D3D8 з D3DSWAPEFFECT_COPY — після показу
 * вміст зберігається, і код гри малює далі поверх (scrShowDate). У GL задній буфер після SwapWindow не визначено,
 * тож main_sdl.c: plat_gl_present_save(); SDL_GL_SwapWindow; plat_gl_present_restore() — копія через FBO. */
static GLuint s_keep_fbo, s_keep_rb;
static int s_keep_w, s_keep_h;
static void keep_blit(int to_keep) {
    GLboolean sc = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);   /* glBlitFramebuffer підпорядковується ножицям */
    glBindFramebuffer(GL_READ_FRAMEBUFFER, to_keep ? 0 : s_keep_fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, to_keep ? s_keep_fbo : 0);
    glBlitFramebuffer(0, 0, s_keep_w, s_keep_h, 0, 0, s_keep_w, s_keep_h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, s_target >= 0 ? s_surf[s_target].fbo : 0);
    if (sc) glEnable(GL_SCISSOR_TEST);
}
void plat_gl_present_save(void) {
    if (!s_keep_fbo || s_keep_w != s_win_w || s_keep_h != s_win_h) {
        if (!s_keep_fbo) { glGenFramebuffers(1, &s_keep_fbo); glGenRenderbuffers(1, &s_keep_rb); }
        s_keep_w = s_win_w; s_keep_h = s_win_h;
        glBindRenderbuffer(GL_RENDERBUFFER, s_keep_rb);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, s_keep_w, s_keep_h);
        glBindFramebuffer(GL_FRAMEBUFFER, s_keep_fbo);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, s_keep_rb);
    }
    keep_blit(1);
}
void plat_gl_present_restore(void) { keep_blit(0); }
/* Знімок останнього кадру (screen_save): роздільність — вікна, логічний розмір — порту; рядки GL — знизу вгору */
int plat_dyn_from_screen(int w, int h) {
    unsigned char *px, *t;
    size_t row = (size_t)s_keep_w * 4;
    int k, y;
    if (!s_keep_fbo || w <= 0 || h <= 0) return -1;
    for (k = 0; k < MAX_DYN && s_dyn[k].used; k++) {}
    if (k == MAX_DYN || !(px = (unsigned char *)malloc(row * (size_t)s_keep_h * 2))) return -1;
    t = px + row * (size_t)s_keep_h;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, s_keep_fbo);
    glReadPixels(0, 0, s_keep_w, s_keep_h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glBindFramebuffer(GL_FRAMEBUFFER, s_target >= 0 ? s_surf[s_target].fbo : 0);
    for (y = 0; y < s_keep_h; y++) memcpy(t + (size_t)y * row, px + (size_t)(s_keep_h - 1 - y) * row, row);
    for (y = 0; y < s_keep_w * s_keep_h; y++) t[y * 4 + 3] = 255;
    glGenTextures(1, &s_dyn[k].tex);
    glBindTexture(GL_TEXTURE_2D, s_dyn[k].tex);
    tex_params();
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, s_keep_w, s_keep_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, t);
    free(px);
    s_dyn[k].used = 1; s_dyn[k].w = w; s_dyn[k].h = h;
    return k;
}
