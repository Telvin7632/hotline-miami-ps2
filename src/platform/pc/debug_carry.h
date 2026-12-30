/* debug_carry.h — налагоджувальний перехід на поверх (--carry F:кімната; debug_carry.c), hm_headless і hm_gssim. */
#ifndef HM_DEBUG_CARRY_H
#define HM_DEBUG_CARRY_H
void dc_parse(const char *spec);          /* «F:кімната» або «F:#індекс» */
void dc_frame(void);                      /* перед gm_frame(): переходи цього кадру й утримання ліфта */
int  dc_room_by_name(const char *n);      /* ім'я або #індекс (у грі є однойменні кімнати) */
int  dc_obj_by_name(const char *n);
#endif
