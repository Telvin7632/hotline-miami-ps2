/* debug_objlog.h — журнал створення / знищення інстансів (--obj-log; debug_objlog.c): hm_headless, hm_gssim,
 * PS2 DEBUG=1. Докази механік сценаріями (R1.8.8). */
#ifndef HM_DEBUG_OBJLOG_H
#define HM_DEBUG_OBJLOG_H
/* «ІМ'Я[,ІМ'Я…]» або «all». Ім'я збігається з об'єктом або з будь-яким його предком (objEnemy — усі вороги). */
void ol_parse(const char *spec);
#endif
