@ Halcyon ARM9 entry. Halcyon runs on the ARM11; the ARM9 does one job:
@ route the SD card slot to SD/MMC controller 3 and map that controller
@ into the ARM11's address space (0x10100000), then park.
    .arm
    .section .text.start, "ax"
    .global _start
_start:
    msr     cpsr_c, #0xD3
    mrc     p15, 0, r0, c1, c0, 0       @ MPU and caches off: plain memory accesses
    bic     r0, r0, #0x5
    bic     r0, r0, #0x1000
    mcr     p15, 0, r0, c1, c0, 0

    ldr     r1, =0x10000020             @ CFG9_SDMMCCTL
    ldrh    r0, [r1]
    bic     r0, r0, #0x1                @ SD slot power on
    bic     r0, r0, #0x200              @ SD slot -> controller 3
    orr     r0, r0, #0x100              @ controller 3 -> ARM11 at 0x10100000
    strh    r0, [r1]

    ldr     r1, =0x1FFFF800             @ tell the ARM11 it may use the SD slot
    ldr     r0, =0x48534443             @ 'HSDC'
    str     r0, [r1]

1:  mov     r0, #0
    mcr     p15, 0, r0, c7, c0, 4       @ wait for interrupt (none enabled)
    b       1b
