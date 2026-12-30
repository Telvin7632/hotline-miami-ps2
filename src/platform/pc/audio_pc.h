/* audio_pc.h — звук на ПК (R7): та сама логіка, що на IOP (snd_core.c), над програмною моделлю SPU2; 48 кГц, стерео, 16 біт. */
#ifndef AUDIO_PC_H
#define AUDIO_PC_H

#define AU_RATE 48000

int  au_init(const char *dir);        /* dir — build/game: sfx.bin і music/; 0 — звуку немає (повідомлення в stderr) */
void au_hook(int op, int id, int val, const char *file);   /* gm_audio_hook */
void au_commit(void);                 /* кінець кадру гри: запуск голосів */
void au_mix(short *out, int frames);  /* наступні відліки */
void au_print_stats(const char *tag);
/* --wav ФАЙЛ (hm_headless): запис міксу — кадр гри = 800 відліків плюс час sleep() */
int  au_wav_open(const char *path);
void au_wav_frame(void);
void au_wav_close(void);

#endif
