/* tex_rest_check.c — текстури двома частинами (tex_set_rest, R9): ФАЙЛ_ПОВНИЙ ELF_ЧАСТИНА ART_BIN. Кожен запис розпаковується з повного файла і
 * з двох частин, друга з яких «приходить» порціями в порядку файла; друкує «texrest n=… diff=… early=… lost=…» (test_art.py). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "texstore.h"

static unsigned long g_size, g_got, g_early, g_stop = ~0ul;
static const unsigned char *g_src;
static unsigned char *g_buf;
static int wait_end(unsigned long end) {   /* «потік»: порція 32 КБ, доки не прийде потрібне; до того буфер — сміття */
    if (g_got < end) g_early++;
    while (g_got < end) {
        unsigned long n = g_size - g_got < 32768 ? g_size - g_got : 32768;
        if (g_got >= g_stop || !n) return 0;
        memcpy(g_buf + g_got, g_src + g_got, n);
        g_got += n;
    }
    return 1;
}
static const unsigned char *rest_fn(unsigned long at, unsigned long n) { return wait_end(at + n) ? g_buf + at : 0; }
static unsigned char *load(const char *p, unsigned long *n) {
    FILE *f = fopen(p, "rb");
    unsigned char *d;
    if (!f) { perror(p); exit(2); }
    fseek(f, 0, SEEK_END); *n = (unsigned long)ftell(f); rewind(f);
    d = (unsigned char *)malloc(*n + 1);
    if (fread(d, 1, *n, f) != *n) exit(2);
    fclose(f);
    return d;
}
static unsigned run(int n, unsigned *h) {   /* хеш текселів кожного запису; 0 — не розпакувалось */
    int k;
    unsigned bad = 0;
    for (k = 0; k < n; k++) {
        TexEntry *e = tex_entry(k);
        unsigned v = 2166136261u;
        int x, y;
        if (!tex_use(e, k)) { h[k] = 0; bad++; continue; }
        for (y = 0; y < e->h; y++) for (x = 0; x < e->w; x += 3) v = (v ^ tex_texel(e, x, y)) * 16777619u;
        h[k] = v | 1u;
        tex_set_pin_from(k + 1);
    }
    return bad;
}
int main(int argc, char **argv) {
    unsigned long nf, nb, na;
    unsigned char *full = load(argv[1], &nf), *boot = load(argv[2], &nb), *art = load(argv[3], &na);
    unsigned *a, *b, lost, diff = 0;
    int n, k;
    (void)argc;
    n = tex_init(full, nf, 2048ul * 1024ul);
    if (n <= 0) return 3;
    a = (unsigned *)calloc((size_t)n, sizeof *a); b = (unsigned *)calloc((size_t)n, sizeof *b);
    if (run(n, a)) return 4;
    g_src = art + 2048; g_size = na - 2048;
    g_buf = (unsigned char *)malloc(g_size); memset(g_buf, 0xA5, g_size);
    tex_set_rest(nb, rest_fn);
    if (tex_init(boot, nb + g_size, 2048ul * 1024ul) != n) return 5;
    lost = run(n, b);
    for (k = 0; k < n; k++) diff += a[k] != b[k];
    printf("texrest n=%d diff=%u early=%lu lost=%u\n", n, diff, g_early, lost);
    /* обрив на половині: далі — чесний 0, а не сміття; те, що прийшло, працює */
    g_got = g_early = 0; g_stop = g_size / 2; memset(g_buf, 0xA5, g_size);
    if (tex_init(boot, nb + g_size, 2048ul * 1024ul) != n) return 6;
    lost = run(n, b);
    for (diff = 0, k = 0; k < n; k++) diff += b[k] && a[k] != b[k];
    printf("texstop lost=%d wrong=%u\n", lost > 0 && lost < (unsigned)n, diff);
    return 0;
}
