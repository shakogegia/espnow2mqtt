// Starts main() in QEMU's lx106, the processor of the ESP8266. simcall is
// QEMU's way out: 1 is exit, 4 is write.

  .section .reset, "ax"
  j 2f
  .align 4
1:
  .word _start
2:
  l32r a0, 1b
  jx a0

  .section .text.start, "ax"
  .literal_position
  .global _start
_start:
  movi a1, __stack
  call0 run
  mov a3, a2
  movi a2, 1
  simcall

  .global qemu_write  // int qemu_write(const char* text, int size)
  .align 4
qemu_write:
  mov a5, a3
  mov a4, a2
  movi a3, 1
  movi a2, 4
  simcall
  ret
