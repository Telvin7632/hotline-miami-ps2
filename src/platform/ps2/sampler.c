/*
 * sampler.c — семплювальний профайлер EE (лише HM_DEBUG, ключ --sample F0-F1).
 *
 * Таймер EE 1 (BUSCLK/256 = 576 кГц, порівняння кожні SAMPLE_COMP тактів ≈ 2.3 кГц) перериває EE;
 * обробник INTC записує адресу перерваного коду (аргумент addr обробника AddIntcHandler2).
 * Після вікна кадрів F0..F1 зразки сортуються й друкуються як пари «адреса/8 → кількість»
 * (рядки [samp], ASCII). Відображення адрес на функції — tools/ps2_prof.py (nm ELF).
 * Таймер 3 зайнятий ядром (аларми), таймер 2 — ps2sdk (системний час); 1 у рушії вільний.
 */
#ifdef HM_DEBUG
#include <tamtypes.h>
#include <kernel.h>
#include <timer.h>
#include <stdio.h>
#include <stdlib.h>

#include "sampler.h"
#include "alloc_log.h"

#define SAMPLE_MAX 65536
#define SAMPLE_COMP 250u

/* порівняння таймера 1 (BUSCLK/256): 250 — ≈ 2.3 кГц; sampler_set_hz — для коротких відрізків (один кадр) */
static unsigned s_comp = SAMPLE_COMP;
void sampler_set_hz(unsigned hz) {
    if (hz) {
        s_comp = (unsigned)(kBUSCLKBY256 / hz);
        if (s_comp < 16u) s_comp = 16u;
        if (s_comp > 0xFFFFu) s_comp = 0xFFFFu;   /* T1_COMP — 16 біт */
    }
}
static u32 *s_buf;
static volatile unsigned s_n, s_on;
static volatile unsigned s_lost;
static int s_handler = -1;

static s32 tim1_handler(s32 cause, void *arg, void *addr) {
    (void)cause; (void)arg;
    *T1_MODE |= (1u << 10);   /* EQUF: скинути прапорець порівняння (запис 1) */
    if (s_on) {
        if (s_n < SAMPLE_MAX) s_buf[s_n++] = (u32)addr;
        else s_lost++;
    }
    ExitHandler();
    return 0;
}

int sampler_init(void) {
    if (s_handler >= 0) return 0;   /* повторний виклик (--sample і --bench-soft): без другого буфера й обробника */
    s_buf = (u32 *)malloc(SAMPLE_MAX * sizeof(u32));
    if (!s_buf) { gm_alloc_fail("sampler buffer", (unsigned long)SAMPLE_MAX * sizeof(u32)); return -1; }
    *T1_MODE = 0;
    *T1_COUNT = 0;
    *T1_COMP = s_comp;
    s_handler = AddIntcHandler2(INTC_TIM1, tim1_handler, 0, 0);
    EnableIntc(INTC_TIM1);
    /* CLKS=2 (BUSCLK/256), ZRET (обнулення при збігу), CUE (лічба), CMPE (переривання при збігу) */
    *T1_MODE = Tn_MODE(2, 0, 0, 0, 1, 1, 1, 0, 1, 1);
    printf("[samp] init handler=%d hz=%u\n", s_handler, (unsigned)(kBUSCLKBY256 / s_comp));
    return 0;
}

void sampler_set(int on) {
    if (on && s_handler >= 0 && *T1_MODE == 0) {
        *T1_COUNT = 0;
        *T1_COMP = s_comp;
        EnableIntc(INTC_TIM1);
        *T1_MODE = Tn_MODE(2, 0, 0, 0, 1, 1, 1, 0, 1, 1);
    }
    s_on = on ? 1u : 0u;
}

static int cmp_u32(const void *a, const void *b) {
    u32 x = *(const u32 *)a, y = *(const u32 *)b;
    return x < y ? -1 : x > y;
}

void sampler_dump(void) {
    unsigned i, n, run = 0;
    u32 prev = 0;
    s_on = 0;
    *T1_MODE = 0;
    DisableIntc(INTC_TIM1);
    if (!s_buf) return;
    n = s_n;
    for (i = 0; i < n; i++) s_buf[i] &= ~7u;
    qsort(s_buf, n, sizeof(u32), cmp_u32);
    printf("[samp] total=%u lost=%u\n", n, s_lost);
    /* рядки по 6 пар адреса:кількість (hex), щоб не засипати журнал */
    {
        char line[160];
        int k = 0, len = 0;
        for (i = 0; i <= n; i++) {
            if (i < n && run && s_buf[i] == prev) { run++; continue; }
            if (run) {
                len += sprintf(line + len, " %x:%x", (unsigned)prev, run);
                if (++k == 6) { printf("[samp]%s\n", line); k = 0; len = 0; }
            }
            if (i < n) { prev = s_buf[i]; run = 1; }
        }
        if (k) printf("[samp]%s\n", line);
    }
    printf("[samp] end\n");
    s_n = 0;
    s_lost = 0;
}
#endif
