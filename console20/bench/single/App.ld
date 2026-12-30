ENTRY(reset_handler)
MEMORY {
 FLASH (rx) : ORIGIN = 0x08020000, LENGTH = 896K
 RAM (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
}
SECTIONS {
 .vectors : { KEEP(*(.vectors)) } >FLASH
 .text : { *(.text*) *(.rodata*) } >FLASH
 .ARM.exidx : { *(.ARM.exidx*) } >FLASH
 .data : {
   . = ALIGN(4); first_data = .;
   *(.data*)
   . = ALIGN(4); last_data = .;
 } >RAM AT>FLASH
 init_data = LOADADDR(.data);
 .bss (NOLOAD) : { . = ALIGN(4); first_bss = .; *(.bss*) *(COMMON) . = ALIGN(4); last_bss = .; } >RAM
 stack_top = ORIGIN(RAM) + LENGTH(RAM);
 ASSERT(last_bss + 8192 <= stack_top, "Insufficient stack")
}
