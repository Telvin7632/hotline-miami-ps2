/* snd_irx.S — модулі IOP в ELF (R7): libsd (PS2SDK), hmsnd (iop/); для запуску з флешки (boot_dev.c) — usbd, bdm, bdmfs_fatfs, usbmass_bd (PS2SDK) */
    .section .rodata
    .macro IRX name, file
    .balign 64
    .global hm_irx_\name
hm_irx_\name:
    .incbin "\file"
    .global hm_irx_\name\()_end
hm_irx_\name\()_end:
    .endm
    IRX libsd, "libsd.irx"
    IRX hmsnd, "hmsnd.irx"
    IRX usbd, "usbd.irx"
    IRX bdm, "bdm.irx"
    IRX bdmfs, "bdmfs_fatfs.irx"
    IRX usbmass, "usbmass_bd.irx"
    .balign 64
