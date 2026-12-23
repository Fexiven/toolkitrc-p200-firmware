/* The app slot. The 44 KB after it are the update staging area. */
MEMORY {
  FLASH (rx) : ORIGIN = 0x08009000, LENGTH = 44K
  RAM  (rwx) : ORIGIN = 0x20000000, LENGTH = 8K
}
ENTRY(reset)
ld_estack = ORIGIN(RAM) + LENGTH(RAM);
SECTIONS {
  .text : { KEEP(*(.vectors)) *(.text*) *(.rodata*) . = ALIGN(4); } > FLASH
  .data : { ld_sdata = .; *(.ramcode) *(.data*) . = ALIGN(4); ld_edata = .; } > RAM AT > FLASH
  ld_sidata = LOADADDR(.data);
  .bss (NOLOAD) : { ld_sbss = .; *(.bss*) *(COMMON) . = ALIGN(4); ld_ebss = .; } > RAM
  /DISCARD/ : { *(.ARM.exidx*) }
}
