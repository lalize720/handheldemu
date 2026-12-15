@ Minimal GBA start-up code for the test demo (assembled with clang).
    .section .text.start, "ax"
    .arm
    .global _start
_start:
    b       reset
    .fill   0xB2 - 4, 1, 0     @ cartridge header (logo/title not needed by the emulator)
    .byte   0x96               @ fixed header value
    .fill   0xC0 - 0xB3, 1, 0
reset:
    mov     r0, #0x12          @ IRQ mode stack
    msr     cpsr_c, r0
    ldr     sp, =0x03007FA0
    mov     r0, #0x1F          @ System mode stack
    msr     cpsr_c, r0
    ldr     sp, =0x03007F00
    @ copy .data from ROM to IWRAM
    ldr     r0, =__data_lma
    ldr     r1, =__data_start
    ldr     r2, =__data_end
1:  cmp     r1, r2
    ldrlo   r3, [r0], #4
    strlo   r3, [r1], #4
    blo     1b
    @ clear .bss
    ldr     r1, =__bss_start
    ldr     r2, =__bss_end
    mov     r3, #0
2:  cmp     r1, r2
    strlo   r3, [r1], #4
    blo     2b
    @ install the IRQ handler
    ldr     r0, =0x03007FFC
    ldr     r1, =irq_handler
    str     r1, [r0]
    ldr     r0, =main
    mov     lr, pc
    bx      r0
3:  b       3b

@ Called by the BIOS in IRQ mode (ARM state). Acknowledges every pending
@ interrupt in IF and in the BIOS flags at 0x03007FF8, then calls irq_c.
    .global irq_handler
irq_handler:
    mov     r0, #0x04000000
    add     r0, r0, #0x200
    ldr     r1, [r0]           @ r1 = IE | IF << 16
    and     r1, r1, r1, lsr #16
    strh    r1, [r0, #2]       @ acknowledge IF
    ldr     r2, =0x03007FF8
    ldrh    r3, [r2]
    orr     r3, r3, r1
    strh    r3, [r2]           @ flags for IntrWait
    bx      lr
    .pool
