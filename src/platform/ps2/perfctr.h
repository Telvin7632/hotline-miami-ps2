/* perfctr.h — апаратні лічильники подій EE (HM_DEBUG): див. perfctr.c */
#ifndef HM_PERFCTR_H
#define HM_PERFCTR_H
void perf_setup(unsigned e0, unsigned e1);
void perf_clear(void);
void perf_read(unsigned *c0, unsigned *c1);
int perf_on(void);
void perf_calibrate(void);
#endif
