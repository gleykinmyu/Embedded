ENTRY(start)
MEMORY { ram (rwx) : ORIGIN = 0x20000000, LENGTH = 96K }
PHDRS { code PT_LOAD FLAGS(5); vars PT_LOAD FLAGS(6); }
SECTIONS {
 .text : { KEEP(*(.entry)) *(.text*) *(.rodata*) } >ram :code
 .ARM.exidx : { *(.ARM.exidx*) } >ram
 .data : { *(.data*) } >ram :vars
 .bss (NOLOAD) : { . = ALIGN(4); _begin = .; *(.bss*) *(COMMON) . = ALIGN(4); _end = .; } >ram
}
