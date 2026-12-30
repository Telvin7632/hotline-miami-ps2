/*
 * scenarios.S — сценарії вводу з tools/scenarios/, вбудовані в налагоджувальну збірку PS2 (DEBUG=1, ключ
 * --scenario ІМ'Я). Передавати їх аргументом --press не можна: буфер аргументів стартового коду ps2sdk
 * (crt0: struct sargs, 256 байтів на всі аргументи) менший за сценарій, і PCSX2 -gameargs затирає .bss за ним.
 */
    .section .rodata
    .global hm_scn_tutorial_combat
hm_scn_tutorial_combat:
    .incbin "tools/scenarios/tutorial_combat.txt"
    .global hm_scn_tutorial_combat_end
hm_scn_tutorial_combat_end:
    .byte 0
    /* R1.8.8: перша кімната (rmTrainstationEntrance, --goto 340:rmTrainstationEntrance, без --autoA) */
    .global hm_scn_metro_kill
hm_scn_metro_kill:
    .incbin "tools/scenarios/metro_kill.txt"
    .global hm_scn_metro_kill_end
hm_scn_metro_kill_end:
    .byte 0
    .global hm_scn_metro_kill_ps
hm_scn_metro_kill_ps:
    .incbin "tools/scenarios/metro_kill_ps.txt"
    .global hm_scn_metro_kill_ps_end
hm_scn_metro_kill_ps_end:
    .byte 0
    .global hm_scn_metro_death
hm_scn_metro_death:
    .incbin "tools/scenarios/metro_death.txt"
    .global hm_scn_metro_death_end
hm_scn_metro_death_end:
    .byte 0
