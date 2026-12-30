/* gssim: заміна dmaKit.h — очікування DMA виконує відкладену чергу симулятора */
#ifndef GSSIM_DMAKIT_H
#define GSSIM_DMAKIT_H
void gssim_wait(void);
static inline void dmaKit_wait_fast(void) { gssim_wait(); }
#endif
