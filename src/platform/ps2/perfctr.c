/*
 * perfctr.c — апаратні лічильники подій EE (R5900 COP0: PCCR, PCR0, PCR1), лише для налагодження (HM_DEBUG,
 * ключі --pcr E0,E1 і --pcr-cal у main_ps2.c).
 *
 * Розкладка PCCR — як у PCSX2 (pcsx2/R5900.h, union PERFregs): біт 1 EXL0, 2 K0, 3 S0, 4 U0, 5..9 Event0,
 * біт 11 EXL1, 12 K1, 13 S1, 14 U1, 15..19 Event1, біт 31 CTE. Доступ — mtps / mtpc / mfpc (binutils r5900).
 * Рахуємо в режимах ядра, супервізора й користувача, без обробників винятків (EXL = 0).
 * Номери подій PCSX2 описує неоднозначно («6 — Data/Instruction cache miss» для PCR0 / PCR1) і промахів кешу не
 * емулює — тож що саме рахує кожна пара подій, визначає калібрування на консолі (perf_calibrate): відомий потік
 * промахів кешу інструкцій (32 КБ лінійного коду при кеші 16 КБ) і кешу даних (64 КБ з кроком 64 при кеші 8 КБ).
 * Переповнення: при встановленому старшому біті лічильника може виникнути виняток (PCSX2, COP0.cpp) — тому
 * лічильники скидаються перед кожним вимірюваним відрізком (кадр ≪ 2^31 подій).
 */
#include <stdio.h>
#include "perfctr.h"

static unsigned s_pccr;

void perf_setup(unsigned e0, unsigned e1) {
    s_pccr = (1u << 31) | (1u << 2) | (1u << 3) | (1u << 4) | ((e0 & 31u) << 5) |
             (1u << 12) | (1u << 13) | (1u << 14) | ((e1 & 31u) << 15);
    perf_clear();   /* до CTE: старший біт лічильника з попереднього вмісту дав би виняток переповнення */
    __asm__ volatile("mtps %0, 0\n\tsync.p" :: "r"(s_pccr));
    perf_clear();
}
void perf_clear(void) { __asm__ volatile("mtpc $0, 0\n\tmtpc $0, 1\n\tsync.p"); }
void perf_read(unsigned *c0, unsigned *c1) {
    unsigned a, b;
    __asm__ volatile("mfpc %0, 0\n\tmfpc %1, 1" : "=r"(a), "=r"(b));
    *c0 = a & 0x7fffffffu;
    *c1 = b & 0x7fffffffu;
}
int perf_on(void) { return s_pccr != 0; }

/* ---- калібрування ---- */
/* 32 КБ лінійного коду: кожен прохід — 512 рядків кешу інструкцій по 64 байти, кеш — 16 КБ */
__attribute__((noinline)) static void cal_icode(void) {
    __asm__ volatile(".set push\n\t.set noreorder\n\t.rept 8192\n\tnop\n\t.endr\n\t.set pop");
}
static unsigned char s_cal_buf[64 * 1024] __attribute__((aligned(64)));
/* 64 КБ з кроком 64: кожен прохід — 1024 рядки кешу даних, кеш — 8 КБ */
__attribute__((noinline)) static unsigned cal_dread(void) {
    const volatile unsigned char *p = s_cal_buf;
    unsigned k, s = 0;
    for (k = 0; k < sizeof s_cal_buf; k += 64) s += p[k];
    return s;
}
/* некешоване читання (сегмент 0x20000000 — та сама пам'ять без кешу): 1024 читання за прохід */
__attribute__((noinline)) static unsigned cal_uread(void) {
    const volatile unsigned *p = (const volatile unsigned *)((unsigned)s_cal_buf | 0x20000000u);
    unsigned k, s = 0;
    for (k = 0; k < 1024; k++) s += p[(k * 16u) & 0x3fffu];
    return s;
}
/* опитування регістра пристрою (GS CSR, як у циклах очікування pace): 1024 читання за прохід */
__attribute__((noinline)) static unsigned cal_ioread(void) {
    const volatile unsigned long long *csr = (const volatile unsigned long long *)0x12001000u;
    unsigned k, s = 0;
    for (k = 0; k < 1024; k++) s += (unsigned)(*csr & 1u);
    return s;
}
/* записи u64 у некешований прискорений сегмент (0x30000000, як пул черги gsKit): 1024 записи за прохід */
__attribute__((noinline)) static void cal_ucab_write(void) {
    volatile unsigned long long *p = (volatile unsigned long long *)((unsigned)s_cal_buf | 0x30000000u);
    unsigned k;
    for (k = 0; k < 1024; k++) p[k] = k;
}
/* записи u64 у кешовану пам'ять підряд (8 КБ — у межах кешу після першого проходу): 1024 записи за прохід */
__attribute__((noinline)) static void cal_cwrite(void) {
    volatile unsigned long long *p = (volatile unsigned long long *)s_cal_buf;
    unsigned k;
    for (k = 0; k < 1024; k++) p[k] = k;
}
__attribute__((noinline)) static void cal_idle(void) {
    unsigned k;
    for (k = 0; k < 1024; k++) __asm__ volatile("nop");
}

#define CAL_REPS 50
void perf_calibrate(void) {
    static const unsigned pairs[][2] = { { 1, 2 }, { 6, 6 }, { 6, 7 }, { 4, 5 }, { 5, 6 }, { 7, 7 } };
    unsigned i, r, sink = 0;
    printf("[pcr] calibration: reps=%u icode_lines=%u dread_lines=%u uread=%u ioread=%u\n", CAL_REPS, 512u * CAL_REPS,
           1024u * CAL_REPS, 1024u * CAL_REPS, 1024u * CAL_REPS);
    for (i = 0; i < sizeof pairs / sizeof pairs[0]; i++) {
        unsigned ia, ib, da, db, za, zb, ua, ub, oa, ob, wa, wb, ca, cb;
        perf_setup(pairs[i][0], pairs[i][1]);
        perf_clear();
        for (r = 0; r < CAL_REPS; r++) cal_idle();
        perf_read(&za, &zb);
        perf_clear();
        for (r = 0; r < CAL_REPS; r++) cal_icode();
        perf_read(&ia, &ib);
        perf_clear();
        for (r = 0; r < CAL_REPS; r++) sink += cal_dread();
        perf_read(&da, &db);
        perf_clear();
        for (r = 0; r < CAL_REPS; r++) sink += cal_uread();
        perf_read(&ua, &ub);
        perf_clear();
        for (r = 0; r < CAL_REPS; r++) sink += cal_ioread();
        perf_read(&oa, &ob);
        perf_clear();
        for (r = 0; r < CAL_REPS; r++) cal_ucab_write();
        perf_read(&wa, &wb);
        cal_cwrite();
        perf_clear();
        for (r = 0; r < CAL_REPS; r++) cal_cwrite();
        perf_read(&ca, &cb);
        printf("[pcr] cal e0=%u e1=%u idle=%u/%u icode=%u/%u dread=%u/%u uread=%u/%u ioread=%u/%u ucabw=%u/%u cwrite=%u/%u\n",
               pairs[i][0], pairs[i][1], za, zb, ia, ib, da, db, ua, ub, oa, ob, wa, wb, ca, cb);
    }
    s_pccr = 0;
    __asm__ volatile("mtps $0, 0\n\tsync.p");
    printf("[pcr] calibration end sink=%u\n", sink);
}
