/*
 * data.S — дані гри в ELF (R1.7, крок 2): маски колізій і текстури PS2 з build/game/ (похідне від гри, поза git).
 *
 * HM_EXT_ART (R9, типово в release): в ELF — лише таблиця текстур і заставки (textures_boot.bin), решта — в art.bin поруч із ELF, її в
 * hm_art читає res_load.c. Доповнення до цілих 4 КБ зберігає фазу решти .rodata, .bss і купи відносно D-кешу такою, як із повним файлом.
 */
#ifdef HM_EXT_ART
    .include "build/game/art.inc"
#endif
    .section .rodata
    .balign 64
    .global hm_textures_bin
hm_textures_bin:
#ifdef HM_EXT_ART
    .incbin "build/game/textures_boot.bin"
    .space HM_ART_ALL & 4095
#else
    .incbin "build/game/textures_ps2.bin"
#endif
    .global hm_textures_bin_end
hm_textures_bin_end:

    .balign 64
    .global hm_masks_bin
hm_masks_bin:
    .incbin "build/game/masks_z.bin"   /* маски, стиснуті по спрайту (розпаковка на вимогу в рантаймі) */
    .global hm_masks_bin_end
hm_masks_bin_end:

#ifdef HM_EXT_ART
    .balign 4
    .global hm_art_info
hm_art_info:   /* ArtInfo (res_load.h) */
    .word HM_ART_CRC, HM_ART_SIZE, HM_ART_SPLIT
    HM_ART_LANGS

    .section .bss
    .balign 64
    .global hm_art
hm_art:
    .space (HM_ART_SIZE + 4095) & ~4095
#endif
