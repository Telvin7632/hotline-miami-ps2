/* start.S — вхід розпакувальника: свій стек, .bss, pk_unpack, далі — гра. .bss гри чистить її власний запуск (crt0). */
    .set noreorder
    .text
    .globl _start
    .ent _start
_start:
    la    $8, pk_bss
    la    $9, pk_bss_end
1:  sq    $0, 0($8)
    addiu $8, $8, 16
    sltu  $10, $8, $9
    bnez  $10, 1b
    nop
    la    $8, pk_stack_top - 64
    sq    $4, 16($8)
    sq    $29, 32($8)
    sq    $31, 48($8)
    sq    $28, 0($8)
    move  $29, $8
    jal   pk_unpack
    nop
    lq    $4, 16($29)
    lq    $31, 48($29)
    lq    $28, 0($29)
    lq    $29, 32($29)
2:  beqz  $2, 2b          /* зіпсований образ: стоїмо */
    nop
    jr    $2
    nop
    .end _start

    .section .payload, "a"
    .balign 16
    .globl pk_info
pk_info:
    .incbin "info.bin"
    .balign 16
    .globl pk_data
pk_data:
    .incbin "data.z"
    .balign 16

    .bss
    .balign 16
pk_stack:
    .space 8192
pk_stack_top:
