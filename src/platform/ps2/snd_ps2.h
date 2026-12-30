/* snd_ps2.h — звук на PS2, бік EE (R7): завантаження модулів IOP і передача команд гри раз на кадр. */
#ifndef SND_PS2_H
#define SND_PS2_H

void snd_ps2_init(const char *argv0);   /* після pad_ps2_init (SifInitRpc); тека гри — з argv[0]. Немає файлів — гра без звуку */
/* Те саме двома кроками, коли банк ефектів читає фоновий потік (res_load.c): open — модулі IOP, bank — sfx.bin. Доти музика, цикли й гучність
 * чекають у черзі, а разові ефекти пропускаються. */
void snd_ps2_open(const char *argv0);
void snd_ps2_bank(void);
void snd_ps2_flush(void);               /* кінець кадру, перед sleep і screen_refresh: черга → IOP, без очікування */
void snd_ps2_log(long frame);           /* рядок [snd] у журнал */

#endif
