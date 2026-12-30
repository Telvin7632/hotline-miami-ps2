/* mc_icon.S — значок збереження для браузера консолі (D-91): build/game/mc_icon.* (tools/gmlc/pack_mc_icon.py, похідне від гри, поза git) */
    .section .rodata
    .balign 64
    .global hm_mc_icon_sys
hm_mc_icon_sys:
    .incbin "build/game/mc_icon.sys"
    .global hm_mc_icon_sys_end
hm_mc_icon_sys_end:
    .balign 64
    .global hm_mc_icon
hm_mc_icon:
    .incbin "build/game/mc_icon.z"
    .global hm_mc_icon_end
hm_mc_icon_end:
    .balign 64
