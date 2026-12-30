/* hsv_check.c — обв'язка test_hsv.py: src/gm/hsv.c проти того самого обчислення на x87 (раннер 0x49be98), усі 2^24 трійок.
 * Збирати з -mfpmath=387: проміжні — long double, як регістри x87; volatile double — fstp qword. */
#include <stdio.h>

int gm_hsv(int h, int s, int v);
typedef volatile double D;
typedef long double L;

static int trunc255(double c) { return (int)((L)c * 255.0L) & 255; }
static int x87(int H, int S, int V) {
    D h = (double)((L)(H * 360) / 255.0L), s = (double)((L)S / 255.0L), v = (double)((L)V / 255.0L), r, g, b;
    if (h == 360) h = 0;
    if (s == 0) r = g = b = v;
    else {
        D f, p, q, t;
        int i;
        h = (double)((L)h / 60.0L);
        i = (int)h;
        f = (double)((L)h - (L)i);
        p = (double)((1.0L - (L)s) * (L)v);
        q = (double)((1.0L - (L)s * (L)f) * (L)v);
        t = (double)((1.0L - (1.0L - (L)f) * (L)s) * (L)v);
        switch (i) {
        case 0: r = v; g = t; b = p; break;
        case 1: r = q; g = v; b = p; break;
        case 2: r = p; g = v; b = t; break;
        case 3: r = p; g = q; b = v; break;
        case 4: r = t; g = p; b = v; break;
        default: r = v; g = p; b = q; break;
        }
    }
    return trunc255(r) | trunc255(g) << 8 | trunc255(b) << 16;
}
int main(void) {
    int h, s, v, bad = 0;
    for (h = 0; h < 256; h++)
        for (s = 0; s < 256; s++)
            for (v = 0; v < 256; v++) bad += x87(h, s, v) != gm_hsv(h, s, v);
    printf("bad=%d gray30=%06x wrap=%d\n", bad, (unsigned)gm_hsv(0, 0, 30), gm_hsv(-10, 200, 200) == gm_hsv(246, 200, 456));
    return 0;
}
