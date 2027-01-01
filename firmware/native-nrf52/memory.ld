/* Where the tracker's program and memory are (v0.1.264). In front of it: the
   makers' SoftDevice, which stays and is not used. Behind it: the places
   (0xA0000), the records (0xE4000), the settings of the makers' firmware
   (0xED000, not touched) and the bootloader (0xF4000). */
MEMORY
{
  FLASH (rx) : ORIGIN = 0x27000, LENGTH = 0xA0000 - 0x27000
  KEPT (rw) : ORIGIN = 0x20007F00, LENGTH = 0x40  /* the bootloader leaves it alone */
  RAM (rwx) : ORIGIN = 0x20008000, LENGTH = 0x38000
}
ENTRY(Reset_Handler)
SECTIONS
{
  .text : {
    KEEP(*(.vectors))
    *(.text*)
    *(.rodata*)
    . = ALIGN(4);
    init_start = .;
    KEEP(*(SORT(.init_array.*)))
    KEEP(*(.init_array))
    init_end = .;
  } > FLASH
  .ARM.exidx : { *(.ARM.exidx*) *(.ARM.extab*) } > FLASH
  data_from = LOADADDR(.data);
  .data : { . = ALIGN(4); data_start = .; *(.data*) . = ALIGN(4); data_end = .; } > RAM AT > FLASH
  .bss (NOLOAD) : { . = ALIGN(8); bss_start = .; *(.bss*) *(COMMON) . = ALIGN(4); bss_end = .; } > RAM AT > RAM
  .noinit (NOLOAD) : { *(.noinit) } > KEPT AT > KEPT
  stack_top = ORIGIN(RAM) + LENGTH(RAM);
  ASSERT(stack_top - bss_end >= 4096, "no room for interrupts")
  /DISCARD/ : { *(.fini_array*) *(.comment) *(.ARM.attributes) }
}
