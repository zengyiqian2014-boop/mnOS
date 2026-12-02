ENTRY(_start)
PHDRS { code PT_LOAD FLAGS(5); readonly PT_LOAD FLAGS(4); data PT_LOAD FLAGS(6); }
SECTIONS {
 . = 0x100010000;
 .text : { *(.text) *(.text.startup*) . = ALIGN(8192); *(.text.tail) } :code
 ASSERT(SIZEOF(.text) > 8192 && SIZEOF(.text) <= 65536, "large native code test layout")
 . = 0x100020000;
 .rodata : { *(.rodata*) } :readonly
 . = 0x100030000;
 .data : { *(.data*) } :data
 .bss (NOLOAD) : { *(.bss*) *(COMMON) } :data
 /DISCARD/ : { *(.note*) *(.comment) *(.eh_frame*) }
}
