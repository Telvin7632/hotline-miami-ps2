/* blobz.c — пам'ять знімків стану (див. blobz.h). Формат: 4 байти — розмір вмісту (0 — далі вміст без стискання),
 * далі сирий потік deflate. Живе лише в пам'яті процесу. */
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "blobz.h"
#include "alloc_log.h"
#include "hm_tail.h"

int (*gm_oom_hook)(void) HM_BSS_TAIL = 0;

#ifndef _EE
int gm_blob_fail = 0;   /* тести: стільки наступних виділень не вдається */
#endif
HM_TAIL void *gm_blob_realloc(void *p, size_t cap) {
#ifndef _EE
    if (gm_blob_fail > 0) { gm_blob_fail--; return 0; }
#endif
    for (;;) {
        void *q = realloc(p, cap);   /* невдалий realloc лишає p цілим */
        if (q || !gm_oom_hook || !gm_oom_hook()) return q;
    }
}

/* Вікно 8 КБ і memLevel 6: робоча пам'ять deflate ≈ 70 КБ замість 256, розмір — майже той самий */
#define BZ_WBITS 13
#define BZ_MEM 6

HM_TAIL int gm_blob_pack(unsigned char **p, size_t *n, size_t *cap) {
    size_t raw = *n, bound;
    unsigned hdr = (unsigned)raw;
    unsigned char *q, *t;
    z_stream z;
    int r = Z_MEM_ERROR;
    memset(&z, 0, sizeof z);
    if (raw && deflateInit2(&z, 1, Z_DEFLATED, -BZ_WBITS, BZ_MEM, Z_DEFAULT_STRATEGY) == Z_OK) {
        bound = raw / 2u + 1024u;   /* більше половини — не варте стискання */
        q = (unsigned char *)malloc(4u + bound);
        if (q) {
            z.next_in = *p; z.avail_in = (uInt)raw;
            z.next_out = q + 4; z.avail_out = (uInt)bound;
            r = deflate(&z, Z_FINISH);
            if (r == Z_STREAM_END) {
                size_t zn = 4u + (size_t)z.total_out;
                memcpy(q, &hdr, 4);
                deflateEnd(&z);
                t = (unsigned char *)realloc(q, zn);
                free(*p);
                *p = t ? t : q;
                *n = *cap = zn;
                return 1;
            }
            free(q);
        }
        deflateEnd(&z);
    }
    q = (unsigned char *)gm_blob_realloc(*p, raw + 4u);
    if (!q) { gm_alloc_fail("stored room", (unsigned long)raw + 4u); return 0; }
    memmove(q + 4, q, raw);
    memset(q, 0, 4);
    *p = q;
    *n = *cap = raw + 4u;
    return 1;
}

HM_TAIL unsigned char *gm_blob_unpack(const unsigned char *p, size_t n, size_t *raw_n) {
    unsigned hdr;
    unsigned char *q;
    size_t raw;
    if (n < 4u) return 0;
    memcpy(&hdr, p, 4);
    raw = hdr ? (size_t)hdr : n - 4u;
    q = (unsigned char *)gm_blob_realloc(0, raw + 1u);
    if (!q) { gm_alloc_fail("stored room unpack", (unsigned long)raw + 1u); return 0; }
    if (!hdr) memcpy(q, p + 4, raw);
    else {
        z_stream z;
        int r;
        memset(&z, 0, sizeof z);
        z.next_in = (Bytef *)(p + 4); z.avail_in = (uInt)(n - 4u);
        z.next_out = q; z.avail_out = (uInt)raw;
        if (inflateInit2(&z, -BZ_WBITS) != Z_OK) { free(q); return 0; }
        r = inflate(&z, Z_FINISH);
        inflateEnd(&z);
        if (r != Z_STREAM_END || z.total_out != raw) { free(q); return 0; }
    }
    *raw_n = raw;
    return q;
}
