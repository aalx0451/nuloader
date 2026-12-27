.syntax unified
    .arch   armv7-a
    .arm

    .section .text.trampoline, "ax", %progbits
    .global boot_trampoline, boot_trampoline_end
    .global exec_via_trampoline
    .global exec_self_start, exec_self_end
    .type   exec_via_trampoline, %function
    .type   exec_self_start, %function
    .type   exec_self_end, %function

exec_self_start:
    adr     r3, .L_img_start_off
    ldr     r0, [r3]
    add     r0, r0, r3
    bx      lr

exec_self_end:
    adr     r3, .L_stack_top_off
    ldr     r0, [r3]
    add     r0, r0, r3
    bx      lr

    .align 2
.L_img_start_off:
    .word   __image_start - .
.L_stack_top_off:
    .word   __stack_top - .

exec_via_trampoline:
    @ r0 = tramp_addr, r1 = params
    dsb     sy
    mrc     p15, 0, r2, c1, c0, 0
    tst     r2, #4
    beq     1f
    bic     r2, r0, #31
    add     r3, r2, #1024
0:  mcr     p15, 0, r2, c7, c10, 1   @ DCCMVAC
    add     r2, r2, #32
    cmp     r2, r3
    blo     0b
    dsb     sy
1:  mov     r2, #0
    mcr     p15, 0, r2, c7, c5, 0    @ ICIALLU
    mcr     p15, 0, r2, c7, c5, 6    @ BPIALL
    dsb     sy
    isb
    mov     ip, r0
    mov     r0, r1
    bx      ip

    .p2align 2
boot_trampoline:
    cpsid   aif
    @ [r0]: r4=dst, r5=src, r6=len, r7=entry, r8=arg0, r9=arg1, r10=arg2, r11=flags
    ldmia   r0, {r4, r5, r6, r7, r8, r9, r10, r11}

    cmp     r4, r5
    beq     .Lcopy_done
    cmp     r6, #0
    beq     .Lcopy_done

    mov     r1, r4
    mov     r2, r5
    mov     r3, r6

    @ Backward copy if overlapping with dst > src
    cmp     r4, r5
    bls     .Lcopy_fwd
    sub     r0, r4, r5
    cmp     r0, r6
    bhs     .Lcopy_fwd
    add     r1, r4, r6
    add     r2, r5, r6
.Lcopy_back:
    ldrb    r0, [r2, #-1]!
    strb    r0, [r1, #-1]!
    subs    r3, r3, #1
    bne     .Lcopy_back
    b       .Lcopy_done

.Lcopy_fwd:
    orr     r0, r1, r2
    tst     r0, #3
    bne     .Lcopy_bytes
.Lcopy_words12:
    cmp     r3, #12
    blo     .Lcopy_words
    ldmia   r2!, {r0, ip, lr}
    stmia   r1!, {r0, ip, lr}
    sub     r3, r3, #12
    b       .Lcopy_words12
.Lcopy_words:
    cmp     r3, #4
    blo     .Lcopy_bytes
    ldr     r0, [r2], #4
    str     r0, [r1], #4
    sub     r3, r3, #4
    b       .Lcopy_words
.Lcopy_bytes:
    cmp     r3, #0
    beq     .Lcopy_done
    ldrb    r0, [r2], #1
    strb    r0, [r1], #1
    subs    r3, r3, #1
    bne     .Lcopy_bytes

.Lcopy_done:
    dsb     sy

    mrc     p15, 0, r0, c1, c0, 0
    tst     r0, #4
    beq     .Lno_dcache_clean
    tst     r11, #2                  @ EXEC_FLAG_PL310_OFF (only safe to skip when disabling caches)
    beq     .Lclean_range
    tst     r11, #1
    bne     .Lno_dcache_clean
.Lclean_range:
    cmp     r6, #0
    beq     .Lno_dcache_clean

    bic     r1, r4, #31
    add     r2, r4, r6
    add     r2, r2, #31
    bic     r2, r2, #31
.Ldcache_loop:
    mcr     p15, 0, r1, c7, c14, 1   @ DCCIMVAC
    add     r1, r1, #32
    cmp     r1, r2
    blo     .Ldcache_loop
    dsb     sy

.Lno_dcache_clean:
    tst     r11, #1
    beq     .Lkeep_sctlr

    bic     r0, r0, #4               @ clear SCTLR.C
    mcr     p15, 0, r0, c1, c0, 0
    dsb     sy
    isb

    mov     r1, #0
    mcr     p15, 2, r1, c0, c0, 0    @ CSSELR = L1 D-cache
    isb
    mrc     p15, 1, r1, c0, c0, 0    @ CCSIDR
    and     r2, r1, #7
    add     r2, r2, #4
    ubfx    r3, r1, #3, #10
    clz     r4, r3
    ubfx    r5, r1, #13, #15
.Lway_loop:
    mov     r6, r5
.Lset_loop:
    lsl     r11, r3, r4
    lsl     r1, r6, r2
    orr     r11, r11, r1
    mcr     p15, 0, r11, c7, c14, 2  @ DCCISW
    subs    r6, r6, #1
    bge     .Lset_loop
    subs    r3, r3, #1
    bge     .Lway_loop
    dsb     sy

    bic     r0, r0, #0x1800          @ clear SCTLR.I | SCTLR.Z
    bic     r0, r0, #1               @ clear SCTLR.M
    mcr     p15, 0, r0, c1, c0, 0
    dsb     sy
    isb

    mov     r1, #0
    mcr     p15, 0, r1, c8, c7, 0    @ TLBIALL
    dsb     sy
    isb

    @ enable SCU and ACTLR.SMP
    movw    r2, #0x0000
    movt    r2, #0x3e10              @ SCU_BASE = 0x3e100000
    mov     r1, #0xff
    str     r1, [r2, #0x0c]          @ SCU_TAG_INVAL = 0xff
    mov     r1, #0x2d
    str     r1, [r2, #0x00]          @ SCU_CONTROL = 0x2d
    dsb     sy

    mrc     p15, 0, r0, c1, c0, 1    @ ACTLR
    orr     r0, r0, #0x40            @ ACTLR.SMP = 1
    mcr     p15, 0, r0, c1, c0, 1
    dsb     sy
    isb

.Lkeep_sctlr:
    mov     r0, #0
    mcr     p15, 0, r0, c7, c5, 0    @ ICIALLU
    mcr     p15, 0, r0, c7, c5, 6    @ BPIALL
    dsb     sy
    isb

    mov     r0, r8
    mov     r1, r9
    mov     r2, r10
    mov     r3, #0
    bx      r7

boot_trampoline_end:
    .size boot_trampoline, boot_trampoline_end - boot_trampoline
