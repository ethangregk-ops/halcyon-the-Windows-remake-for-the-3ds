@ Halcyon ARM11 entry point. boot9strap / Luma / fastboot3DS jump here
@ on core 0 with the MMU off.
    .arm
    .fpu    vfp
    .section .text.start, "ax"
    .global _start
_start:
    cpsid   aif
    mrc     p15, 0, r0, c0, c0, 5       @ CPU ID register
    ands    r0, r0, #3
    bne     park                        @ only core 0 runs Halcyon
    msr     cpsr_c, #0xD3               @ SVC mode, IRQ/FIQ masked
    mrc     p15, 0, r0, c1, c0, 0
    orr     r0, r0, #(1 << 22)          @ U: ARMv6 unaligned access (not legacy rotate)
    bic     r0, r0, #(1 << 1)           @ A: no alignment faults
    mcr     p15, 0, r0, c1, c0, 0
    @ stacks for the exception modes (they share one: the blue error screen runs there)
    ldr     r0, =exc_stack_top
    cps     #0x17                       @ abort
    mov     sp, r0
    cps     #0x1B                       @ undefined
    mov     sp, r0
    cps     #0x12                       @ IRQ
    mov     sp, r0
    cps     #0x11                       @ FIQ
    mov     sp, r0
    cps     #0x13                       @ back to SVC
    ldr     sp, =__stack_top
    @ VFP11 floating-point unit (MP3 decoding): cp10/cp11 access, enable, then
    @ round-to-nearest, flush-to-zero and default-NaN ("RunFast": no support code needed)
    mov     r0, #0xF00000
    mcr     p15, 0, r0, c1, c0, 2
    mov     r0, #0
    mcr     p15, 0, r0, c7, c5, 4       @ flush prefetch buffer
    mov     r0, #0x40000000
    fmxr    fpexc, r0
    mov     r0, #0x3000000
    fmxr    fpscr, r0
    ldr     r0, =__bss_start
    ldr     r1, =__bss_end
    mov     r2, #0
1:  cmp     r0, r1
    strlo   r2, [r0], #4
    blo     1b
    bl      main
park:
    wfi
    b       park

@ ---- exception vectors: copied to a page that the MMU maps at address 0 (see mmu_init) ----
    .section .text
    .global vec_table, vec_table_end
    .balign 32
vec_table:
    ldr     pc, [pc, #24]               @ reset
    ldr     pc, [pc, #24]               @ undefined instruction
    ldr     pc, [pc, #24]               @ SVC
    ldr     pc, [pc, #24]               @ prefetch abort
    ldr     pc, [pc, #24]               @ data abort
    ldr     pc, [pc, #24]               @ (unused)
    ldr     pc, [pc, #24]               @ IRQ
    ldr     pc, [pc, #24]               @ FIQ
    .word   exc_other, exc_und, exc_other, exc_pabt, exc_dabt, exc_other, exc_irq, exc_other
vec_table_end:

@ IRQ: the freeze watch (irq_entry), then back to what was running
exc_irq:
    sub     lr, lr, #4
    stmfd   sp!, {r0-r12, lr}
    mrs     r0, spsr
    stmfd   sp!, {r0, r1}               @ 64 bytes: the stack stays 8-aligned
    add     r0, sp, #8                  @ r0-r12, pc of the interrupted code
    bl      irq_entry
    ldmfd   sp!, {r0, r1}
    msr     spsr_cxsf, r0
    ldmfd   sp!, {r0-r12, pc}^

exc_und:
    sub     lr, lr, #4
    stmfd   sp!, {r0-r12, lr}
    mov     r0, #0x06
    b       exc_common
exc_pabt:
    sub     lr, lr, #4
    stmfd   sp!, {r0-r12, lr}
    mov     r0, #0x0B
    b       exc_common
exc_dabt:
    sub     lr, lr, #8
    stmfd   sp!, {r0-r12, lr}
    ldr     r0, =mem_probing            @ looking for memory (mem_probe)?
    ldr     r0, [r0]
    cmp     r0, #0
    ldrne   r0, =mem_no
    strne   r0, [sp, #52]
    ldmnefd sp!, {r0-r12, pc}^
    mov     r0, #0x0E
    b       exc_common
exc_other:
    sub     lr, lr, #4
    stmfd   sp!, {r0-r12, lr}
    mov     r0, #0x00
exc_common:
    mov     r1, sp                      @ r0-r12, pc
    mrs     r2, spsr
    @ the stopped code's sp and lr: look from its own mode (user mode is read through system mode)
    mrs     r3, cpsr
    and     r4, r2, #0x1F
    cmp     r4, #0x10
    moveq   r4, #0x1F
    bic     r5, r3, #0x1F
    orr     r5, r5, r4
    orr     r5, r5, #0xC0
    msr     cpsr_c, r5
    mov     r6, sp
    mov     r7, lr
    msr     cpsr_c, r3
    stmfd   sp!, {r6, r7}
    mov     r3, sp
    bic     sp, sp, #7
    bl      crash_entry                 @ never returns
1:  b       1b

@ ---- restarting straight into Halcyon: soft_go(table) ----
@ Runs from a copy outside everything it overwrites, using registers only (no stack). Caches and
@ MMU off, as a bootloader leaves them; then { from, to, bytes } entries (multiples of 32 bytes)
@ are copied until bytes = 0, whose "from" is the entry point.
    .global soft_go, soft_go_end
    .balign 32
soft_go:
    cpsid   aif
    mov     r12, #0
    mcr     p15, 0, r12, c7, c14, 0     @ clean and invalidate the data cache
    mcr     p15, 0, r12, c7, c10, 4     @ DSB
    mrc     p15, 0, r1, c1, c0, 0
    bic     r1, r1, #0x5                @ MMU, data cache
    bic     r1, r1, #0x1800             @ branch prediction, instruction cache
    mcr     p15, 0, r1, c1, c0, 0
    mcr     p15, 0, r12, c7, c5, 4      @ flush the prefetch buffer
    mcr     p15, 0, r12, c7, c7, 0      @ invalidate both caches
    mcr     p15, 0, r12, c8, c7, 0      @ and the TLB
    mcr     p15, 0, r12, c7, c10, 4
1:  ldmia   r0!, {r1, r2, r3}
    cmp     r3, #0
    beq     3f
2:  ldmia   r1!, {r4-r11}
    stmia   r2!, {r4-r11}
    subs    r3, r3, #32
    bhi     2b
    b       1b
3:  mcr     p15, 0, r12, c7, c10, 4
    mcr     p15, 0, r12, c7, c5, 0      @ instruction cache and branch targets
    mcr     p15, 0, r12, c7, c5, 4
    bx      r1
soft_go_end:

@ the ARM9 program this Halcyon came with: a soft restart can't replace it, so it must be the same
    .global arm9_img, arm9_img_end
arm9_img:
    .incbin "build/arm9.bin"
arm9_img_end:
    .balign 4

@ ---- on a stack of its own (the scripts of web pages need a deep one): js_on_stack(f, arg, top) ----
    .global js_on_stack
js_on_stack:
    stmfd   sp!, {r4, lr}
    mov     r4, sp
    mov     r3, r0
    mov     r0, r1
    mov     sp, r2
    blx     r3
    mov     sp, r4
    ldmfd   sp!, {r4, pc}

@ ---- is there memory at this address? mem_probe(address): 1 if what is written there can be read back.
@ A place without memory answers with an abort, which exc_dabt sends to mem_no ----
    .global mem_probe
mem_probe:
    ldr     r1, =mem_probing
    mov     r2, #1
    str     r2, [r1]
    mcr     p15, 0, r2, c7, c10, 4
mem_at:
    ldr     r2, [r0]
    ldr     r3, =0x4A534D45
    str     r3, [r0]
    mcr     p15, 0, r0, c7, c14, 1      @ this line: to memory and out of the cache
    mov     r12, #0
    mcr     p15, 0, r12, c7, c10, 4
    ldr     r12, [r0]
    str     r2, [r0]
    cmp     r12, r3
    moveq   r0, #1
    movne   r0, #0
mem_end:
    mov     r2, #0
    str     r2, [r1]
    bx      lr
mem_no:
    mov     r0, #0
    b       mem_end
    .section .bss
    .balign 4
mem_probing: .space 4
    .section .text

@ after the blue screen: back to the main loop in SVC mode, on a fresh system stack
    .global plat_crash_resume
plat_crash_resume:
    cpsid   aif
    msr     cpsr_c, #0xD3
    ldr     sp, =__stack_top
    bl      main_recover
2:  b       2b
