/* The memory that QEMU gives an lx106. It is far more than an ESP8266 has. */
ENTRY(_start)
MEMORY {
  reset : org = 0x50000000, len = 0x100
  code : org = 0x40200000, len = 0x100000
  data : org = 0x3ffc0000, len = 0x40000
}
SECTIONS {
  .reset : { KEEP(*(.reset)) } > reset
  .text : { *(.text.start) *(.literal .literal.* .text .text.* .irom* .iram*) } > code
  .data : {
    *(.rodata .rodata.* .gcc_except_table .gcc_except_table.* .eh_frame .data .data.*)
    . = ALIGN(4);
    __ctors = .;
    KEEP(*(SORT(.init_array.*) .init_array SORT(.ctors.*) .ctors))
    __ctors_end = .;
  } > data
  .bss : { *(.bss .bss.* COMMON) } > data
  . = ALIGN(16);
  __heap = .;
  __stack = ORIGIN(data) + LENGTH(data);
}
