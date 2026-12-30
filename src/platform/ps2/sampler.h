/* sampler.h — семплювальний профайлер EE (HM_DEBUG): див. sampler.c */
#ifndef HM_SAMPLER_H
#define HM_SAMPLER_H
int sampler_init(void);
void sampler_set(int on);
void sampler_set_hz(unsigned hz);   /* до sampler_init (ключ --sample-hz) */
void sampler_dump(void);
#endif
