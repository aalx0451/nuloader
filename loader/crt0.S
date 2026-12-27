.syntax unified
    .arch armv7-a
    .arm

    .section .text.entry, "ax", %progbits
    .global _start
    .type _start, %function
_start:
    cpsid   aif

    bl      mmu_quiesce_l1_and_pl310

    mov     r0, #0
    mcr     p15, 0, r0, c7, c5, 0    // ICIALLU
    mcr     p15, 0, r0, c7, c5, 6    // BPIALL
    dsb
    isb

    mrc     p15, 0, r0, c1, c0, 0    // SCTLR
    bic     r0, r0, #0x0002          // clear SCTLR.A
    orr     r0, r0, #0x1800          // SCTLR.I | SCTLR.Z
    mcr     p15, 0, r0, c1, c0, 0
    isb

    adr     r3, .L_img_start_off
    ldr     r4, [r3]
    add     r4, r4, r3               // r4 = runtime __image_start (slide)

    adr     r3, .L_rel_dyn_start_off
    ldr     r0, [r3]
    add     r0, r0, r3

    adr     r3, .L_rel_dyn_end_off
    ldr     r1, [r3]
    add     r1, r1, r3

    b       2f
1:  ldmia   r0!, {r2, r3}            // r2 = r_offset, r3 = r_info
    and     r3, r3, #0xff
    cmp     r3, #23                  // R_ARM_RELATIVE
    bne     2f
    add     r2, r2, r4
    ldr     r3, [r2]
    add     r3, r3, r4
    str     r3, [r2]
2:  cmp     r0, r1
    blo     1b
    dsb

    adr     r3, .L_stack_top_off
    ldr     r0, [r3]
    add     r0, r0, r3
    bic     sp, r0, #7               // align 8

    adr     r3, .L_bss_start_off
    ldr     r0, [r3]
    add     r0, r0, r3

    adr     r3, .L_bss_end_off
    ldr     r1, [r3]
    add     r1, r1, r3

    mov     r2, #0
    mov     r3, #0
    mov     r4, #0
    mov     r5, #0
    b       4f
3:  stmia   r0!, {r2, r3, r4, r5}
4:  add     r6, r0, #16
    cmp     r6, r1
    bls     3b
    b       6f
5:  str     r2, [r0], #4
6:  cmp     r0, r1
    blo     5b
    dsb

    bl      nuloader_main

.Lhalt:
    wfi
    b       .Lhalt

    .align 2
.L_img_start_off:
    .word   __image_start - .
.L_rel_dyn_start_off:
    .word   __rel_dyn_start - .
.L_rel_dyn_end_off:
    .word   __rel_dyn_end - .
.L_stack_top_off:
    .word   __stack_top - .
.L_bss_start_off:
    .word   __bss_start - .
.L_bss_end_off:
    .word   __bss_end - .

    .size _start, . - _start
