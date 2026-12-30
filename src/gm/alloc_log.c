/* alloc_log.c — див. alloc_log.h. */
#include "alloc_log.h"
#include <stdio.h>

#define LOG_FIRST 16ul
#define LOG_EVERY 256ul

static unsigned long s_fails;
static const char *s_last = "-";

void gm_alloc_fail(const char *what, unsigned long bytes) {
    s_fails++;
    s_last = what ? what : "?";
    if (s_fails <= LOG_FIRST || s_fails % LOG_EVERY == 0) {
        fprintf(stderr, "[mem] alloc fail #%lu: %s (%lu B)%s\n", s_fails, s_last, bytes,
                s_fails == LOG_FIRST ? " (further: every 256th)" : "");
        fflush(stderr);
    }
}

unsigned long gm_alloc_fail_count(void) { return s_fails; }
const char *gm_alloc_fail_last(void) { return s_last; }
