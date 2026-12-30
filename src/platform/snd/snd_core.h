/*
 * snd_core.h — логіка звуку, спільна для IOP (PS2) і ПК (R7): голоси ефектів, буфер музики, гучність. Залізо — за SndHw: на PS2 це libsd
 * (iop/hmsnd.c), на ПК — програмна модель SPU2 (audio_pc.c), тож вибір голосів, стик половин буфера й цикл пісні перевіряються тестами на ПК.
 *
 * Потоки (IOP): команди (snd_cmd, snd_commit) і насос (snd_pump) — під одним м'ютексом; читач (snd_reader) — сам, бо чекає на файл.
 */
#ifndef SND_CORE_H
#define SND_CORE_H

#include "snd_format.h"

#define SND_VOICES 48      /* 0…23 — ядро 0, 24…47 — ядро 1 */
/* Музика (192 КБ/с): файл → черга SND_CHUNKS шматків (2.7 с наперед) → буфер із двох половин, який залізо грає по колу без зупинки.
 * Половина — один шматок, 8192 відліки, 171 мс: саме стільки може запізнитись насос. */
#define SND_CHUNK  32768u
#define SND_CHUNKS 16
#define SND_MEM    ((SND_CHUNKS + 2u) * SND_CHUNK)   /* черга і буфер */
#define SND_MAX_IDS 128

typedef struct {
    void (*voice)(int v, unsigned addr, int pitch, int voll, int volr);   /* регістри голосу (до keyon) */
    void (*volume)(int v, int voll, int volr);
    void (*keyon)(const unsigned mask[2]);
    void (*keyoff)(const unsigned mask[2]);
    void (*endx)(unsigned mask[2]);                   /* голоси, що дійшли до блоку з прапорцем кінця */
    void (*write)(unsigned spu, const void *data, unsigned n);   /* копія в пам'ять SPU2, завершена на виході; n кратне 64 */
    void (*stream)(void *buf, unsigned half);         /* нескінченний вивід двох половин buf через блоковий вхід */
    int (*stream_half)(void);                         /* половина, яку залізо бере зараз */
    void (*stream_vol)(int l, int r);                 /* 0…SND_MUS_MAX, діє одразу */
    int (*open)(const char *path);                    /* файл пісні: 0 — відкрито */
    int (*read)(void *dst, int n);                    /* скільки прочитано */
    int (*seek)(int pos);
    void (*close)(void);
} SndHw;

/* команди: ті самі номери, що GM_AUDIO_* у rt.h */
enum { SND_PLAY = 1, SND_LOOP, SND_STOP, SND_MUSIC_PLAY, SND_MUSIC_STOP, SND_MUSIC_PAUSE, SND_MUSIC_RESUME, SND_MUSIC_VOL, SND_MONO };

typedef struct {
    unsigned plays, steals, missing;    /* запусків ефектів; витіснених голосів; звуків, яких немає в банку */
    unsigned songs, song_errors;        /* увімкнених пісень; невідкритих файлів */
    unsigned underruns;                 /* файл не встиг: половину буфера зіграно тишею */
    unsigned chunks;                    /* половин буфера з музикою подано */
    unsigned voices, voices_peak;       /* зайнято голосів ефектів зараз / найбільше */
    int song;                           /* номер пісні, що грає; 0 — тиша */
    unsigned pump_gap;                  /* лише IOP (hmsnd.c): найдовша перерва між викликами snd_pump, мс; понад 171 — половину пропущено */
} SndStats;
extern SndStats snd_stats;

void snd_init(const SndHw *hw, const SndEntry *table, int count, void *mem);   /* mem — SND_MEM байтів, вирівняно на 64 */
void snd_cmd(int op, int id, int val, const char *path);   /* path — лише для SND_MUSIC_PLAY */
void snd_commit(void);             /* запуск зібраних голосів одним записом KON; кінець кадру гри */
void snd_pump(void);               /* буфер музики: кожні 10–50 мс */
int snd_reader(void);              /* один крок читання файла; 0 — робити нічого (чекати) */

#endif
