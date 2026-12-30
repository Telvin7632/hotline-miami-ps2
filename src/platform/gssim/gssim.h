/* gssim.h — хостовий симулятор GS (див. gssim.c) */
#ifndef GSSIM_H
#define GSSIM_H
#include "gsKit.h"
void gssim_init(GSGLOBAL *gs);
void gssim_wait(void);
void gssim_set_late(int on);
void gssim_set_noraster(int on);   /* лише розбір команд GS, без растеризації (профіль платформи) */
unsigned long gssim_errors(void);
void gssim_px_counts(unsigned long *tex, unsigned long *flat);   /* наростаючі лічильники пікселів (з текстурою / без) */
int gssim_save_ppm(const char *path, unsigned fb_addr, int w, int h);
unsigned gssim_hash_fb(unsigned fb_addr, int w, int h);   /* FNV-1a RGB буфера кадру (--frame-hash) */
#endif
