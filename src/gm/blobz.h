/*
 * blobz.h — пам'ять знімків стану (R1.9.3): стиснені збережені кімнати й нарощування буфера.
 *
 * Гра робить persistent кожну кімнату рівня й ніколи їх не забуває (objEffector RoomStart: room_set_persistent), а
 * game_save кладе в чекпойнт копії всіх. Без стискання 59 таких кімнат гри — ≈ 2.35 МБ і ще стільки ж у чекпойнті;
 * deflate (рівень 1) дає ≈ 0.29 МБ. Вміст той самий: розпаковується перед читанням і для хешу стану.
 */
#ifndef HM_BLOBZ_H
#define HM_BLOBZ_H
#include <stddef.h>

/* Нестача RAM: платформа звільняє, що може (1 — є що повторити); 0 — немає обробника */
extern int (*gm_oom_hook)(void);
void *gm_blob_realloc(void *p, size_t cap);                          /* realloc із повторами через gm_oom_hook */
/* Замінює *p (n байтів, malloc) стисненим; не вдалося — лишає вміст як є (з позначкою). 0 — немає пам'яті, *p цілий */
int gm_blob_pack(unsigned char **p, size_t *n, size_t *cap);
unsigned char *gm_blob_unpack(const unsigned char *p, size_t n, size_t *raw_n);   /* malloc; 0 — пошкоджено / без пам'яті */

#endif
