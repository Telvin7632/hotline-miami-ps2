/* розпакувальник — за адресою, що вища за кінець гри (перевіряє tools/pack_elf.py) */
ENTRY(_start)
PHDRS { all PT_LOAD FLAGS(7); }
SECTIONS {
    . = PK_BASE;
    .text : { *(.text) *(.text.*) } :all
    .rodata ALIGN(16) : { *(.rodata) *(.rodata.*) *(.data) *(.data.*) *(.sdata) *(.sdata.*) *(.lit4) *(.lit8) } :all
    .payload ALIGN(16) : { *(.payload) } :all
    . = ALIGN(16);
    pk_bss = .;
    .bss : { *(.sbss) *(.sbss.*) *(.scommon) *(.bss) *(.bss.*) *(COMMON) } :all
    . = ALIGN(16);
    pk_bss_end = .;
    /DISCARD/ : { *(.MIPS.abiflags) *(.reginfo) *(.mdebug*) *(.comment) *(.pdr) *(.eh_frame) *(.gnu.*) }
}
