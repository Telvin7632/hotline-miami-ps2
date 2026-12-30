/*
 * snd_format.h — спільні формати звуку (R7): банк ефектів build/game/sfx.bin і потоки музики build/game/music/<ім'я>.hms.
 * Використовують: конвертер (tools/audio/hm_audio.c), мікшер ПК (src/platform/pc/audio_pc.c), модуль IOP
 * (src/platform/ps2/iop/hmsnd.c) і драйвер EE (snd_ps2.c). Усі числа — little-endian, як на EE, IOP і x86.
 *
 * Ефекти — ADPCM SPU2: блок 16 байтів = 28 відліків (байт 0 — фільтр << 4 | зсув, байт 1 — прапорці: 1 кінець, 2 повтор, 4 початок циклу).
 */
#ifndef SND_FORMAT_H
#define SND_FORMAT_H

#define SND_BANK_MAGIC 0x42534D48u   /* "HMSB" */
#define SND_SONG_MAGIC 0x53534D48u   /* "HMSS" */
#define SND_VERSION    1u          /* банк */
#define SND_SONG_VERSION 2u        /* 1 — ADPCM (до 2026-12-20), 2 — PCM 48 кГц */
#define SND_NONE       0xFFFFFFFFu
#define SND_VOL_MAX    0x3FFF        /* гучність голосу SPU2: повна шкала */
#define SND_MUS_MAX    0x7FFF        /* гучність блокового входу (BVOL): повна шкала */

/* Запас гучності міксу: рівень 1.0 оригіналу (музика на 100 %) = половина шкали виходу SPU2. Усі джерела послаблено однаково, тож баланс
 * той самий; без запасу сума музики й ефектів обрізалась би в 16-бітному міксері SPU2. DEVIATION(D-83) */
#define SND_HEADROOM   0.5

typedef struct {            /* 32 байти */
    unsigned int magic, version, count, data_size;   /* далі count × SndEntry, вирівняно до 64, далі data_size байтів ADPCM */
    unsigned int data_off, spu_rate, pad0, pad1;
} SndBankHdr;

typedef struct {            /* 32 байти; зсуви — від початку даних банку, SND_NONE — немає */
    unsigned int once_l, once_r;   /* разове програвання: лівий (або єдиний) і правий канал */
    unsigned int loop_l, loop_r;   /* варіант із циклом (sound_loop) */
    unsigned int blocks;           /* блоків на канал (без завершального блоку тиші) */
    unsigned int samples;          /* відліків на канал */
    unsigned short pitch;          /* крок SPU2: 4096 = 48 кГц */
    unsigned short vol;            /* гучність голосу, 0…SND_VOL_MAX, з урахуванням рівня звуку в даних гри */
    unsigned int flags;            /* SND_F_* */
} SndEntry;
#define SND_F_STEREO 1u
#define SND_F_ONE    2u            /* повторний запуск обриває попередній: один source на звук, як в Updated (D-88); без прапорця — накладається (exe) */

/* Пам'ять SPU2 (2 МБ): перші 0x5010 байтів — службові області ядер (зокрема блоковий вхід, куди йде музика), далі — банк ефектів. */
#define SND_SPU_SIZE   0x200000u
#define SND_SPU_BANK   0x5040u
#define SND_BANK_MAX   (SND_SPU_SIZE - SND_SPU_BANK)

/* Музика — PCM 16 біт 48 кГц (рішення автора 2026-12-20: без стиснення). Блок — як його бере блоковий вхід SPU2 (AutoDMA): 256 відліків
 * лівого каналу, 256 правого. Довжина пісні — ціле число блоків, тож цикл — без стику. Дані — з другого сектора файла. */
#define SND_SONG_DATA  2048
#define SND_BLK_FRAMES 256u
#define SND_BLK        1024u
typedef struct {
    unsigned int magic, version;
    unsigned int blocks;            /* блоків по SND_BLK */
    unsigned int samples;           /* відліків на канал у джерелі (44.1 кГц) */
    unsigned int vol100;            /* гучність входу при bgm cVolume = 100, 0…SND_MUS_MAX */
    unsigned int rate;
} SndSongHdr;

#endif
