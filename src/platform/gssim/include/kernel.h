/* gssim: заміна kernel.h — кеш EE на хості не потрібен. */
#ifndef GSSIM_KERNEL_H
#define GSSIM_KERNEL_H
static inline void SyncDCache(void *a, void *b) { (void)a; (void)b; }
static inline void FlushCache(int m) { (void)m; }
#endif
