/* res_load.h — решта текстур із art.bin (R9): фоновий потік читає її, доки гра показує заставки. */
#ifndef RES_LOAD_H
#define RES_LOAD_H

#define ART_LANGS 3   /* наборів шрифтів інших мов: tools/gmlc/pack_lang.py, KINDS */
/* data.S: hm_art_info; те саме — у заголовку art.bin. lang — межі наборів шрифтів від split, lang[0] = size */
typedef struct { unsigned crc, size, split, lang[ART_LANGS + 1]; } ArtInfo;
#ifndef hm_art_info   /* тест на ПК підставляє свої */
extern const ArtInfo hm_art_info;
extern unsigned char hm_art[];   /* size байтів */
#endif

/* Запустити потік: art.bin, а перед ним — банк ефектів (snd_ps2_bank), щоб він був до меню. Після snd_ps2_open. */
void res_load_start(const char *argv0);
const unsigned char *res_load_get(unsigned long at, unsigned long n);   /* для tex_set_rest */
int res_load_lang(int kind);            /* для gm_lang_fonts: у пам'яті — лише шрифти вибраної мови (−1 — жодних); 0 — бракує пам'яті */
const char *res_load_error(void);       /* текст для екрана або 0; з ним гра далі не йде */
#endif
