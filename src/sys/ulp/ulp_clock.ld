/* Layout of the ULP clock image. Linked at zero and loaded anywhere in RTC
   slow memory; the shared struct must stay first. */
ENTRY(ulpClockEntry)

SECTIONS
{
  . = 0;
  .shared : { KEEP(*(.shared)) }
  . = ALIGN(4);
  __load_start = .;
  .text : { KEEP(*(.text.entry)) *(.text .text.*) }
  .rodata : { *(.rodata .rodata.* .srodata .srodata.*) }
  .data : { *(.data .data.* .sdata .sdata.*) }
  . = ALIGN(4);
  __load_end = .;
  .bss : { *(.bss .bss.* .sbss .sbss.* COMMON) }
  . = ALIGN(16);
  . += 512;
  __stack_top = .;
  __image_end = .;
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.riscv.attributes) }
}
