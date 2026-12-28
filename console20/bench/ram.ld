ENTRY(start)
MEMORY { RAM (rwx) : ORIGIN = 0x20000000, LENGTH = 112K }
SECTIONS {
 .boot : { KEEP(*(.boot)) } >RAM
 .vectors ALIGN(512) : { KEEP(*(.vectors)) } >RAM
 stack_top = 0x20020000;
 .text : { *(.text*) *(.rodata*) } >RAM
 .data : { *(.data*) } >RAM
 .bss (NOLOAD) : { . = ALIGN(4); first_bss = .; *(.bss*) *(COMMON) . = ALIGN(4); last_bss = .; } >RAM
}
