.syntax unified
    .arch   armv7-a
    .arm

    .global __aeabi_uidiv, __aeabi_uidivmod, __aeabi_uldivmod
    .global __aeabi_memcpy8, __aeabi_memcpy4
    .global __aeabi_memclr8, __aeabi_memclr4
    .weak   __aeabi_idiv0

    .type   __aeabi_uidiv, %function
    .type   __aeabi_uidivmod, %function
    .type   __aeabi_uldivmod, %function
    .type   __aeabi_idiv0, %function
    .type   __aeabi_memcpy8, %function
    .type   __aeabi_memcpy4, %function
    .type   __aeabi_memclr8, %function
    .type   __aeabi_memclr4, %function

__aeabi_uidiv:
__aeabi_uidivmod:
    cmp     r0, r1
    blo     .Lless32            @ N < D => D != 0
    cmp     r1, #0
    beq     __aeabi_idiv0
    clz     r2, r0
    clz     r3, r1
    sub     r3, r3, r2          @ r3 = clz(D) - clz(N)
    lsl     r1, r1, r3
    mov     r2, #0
    subs    r3, r3, #3          @ >= 4 steps?
    blo     .Ltail32_div
.Lloop4_div:
    cmp     r0, r1
    subcs   r0, r0, r1
    adc     r2, r2, r2
    lsr     r1, r1, #1
    cmp     r0, r1
    subcs   r0, r0, r1
    adc     r2, r2, r2
    lsr     r1, r1, #1
    cmp     r0, r1
    subcs   r0, r0, r1
    adc     r2, r2, r2
    lsr     r1, r1, #1
    cmp     r0, r1
    subcs   r0, r0, r1
    adc     r2, r2, r2
    lsr     r1, r1, #1
    subs    r3, r3, #4
    bhs     .Lloop4_div
.Ltail32_div:
    adds    r3, r3, #3          @ remaining steps: 0..2 => 1..3
    bmi     .Ldone32_div
.Lloop1_div:
    cmp     r0, r1
    subcs   r0, r0, r1
    adc     r2, r2, r2
    lsr     r1, r1, #1
    subs    r3, r3, #1
    bpl     .Lloop1_div
.Ldone32_div:
    mov     r1, r0              @ r1 = rem
    mov     r0, r2              @ r0 = quot
    bx      lr
.Lless32:
    mov     r1, r0
    mov     r0, #0
    bx      lr

__aeabi_uldivmod:
    cmp     r1, r3
    cmpeq   r0, r2
    blo     .Lless64            @ N < D => D != 0
    orrs    ip, r2, r3
    beq     __aeabi_idiv0
    cmp     r1, #0
    beq     .Ldiv64_is32        @ N < 2^32 => D < 2^32
    push    {r4, r5, r6, lr}

    /* 64-bit clz (r1 != 0) */
    clz     ip, r1              @ ip = clz(N)
    cmp     r3, #0
    clzne   r6, r3
    clzeq   r6, r2
    addeq   r6, r6, #32         @ r6 = clz(D)
    sub     r6, r6, ip          @ r6 = shift

    /* D <<= r6 */
    cmp     r6, #32
    rsb     ip, r6, #32
    lslls   r3, r3, r6
    orrls   r3, r3, r2, lsr ip
    lslls   r2, r2, r6
    subhi   ip, r6, #32
    lslhi   r3, r2, ip
    movhi   r2, #0

    mov     r4, #0              @ q_lo
    mov     r5, #0              @ q_hi
    subs    r6, r6, #1          @ >= 2 steps?
    blo     .Ltail64_div
.Lloop64_div:
    subs    lr, r0, r2
    sbcs    ip, r1, r3
    movcs   r0, lr
    movcs   r1, ip
    adcs    r4, r4, r4
    adc     r5, r5, r5
    lsrs    r3, r3, #1
    rrx     r2, r2

    subs    lr, r0, r2
    sbcs    ip, r1, r3
    movcs   r0, lr
    movcs   r1, ip
    adcs    r4, r4, r4
    adc     r5, r5, r5
    lsrs    r3, r3, #1
    rrx     r2, r2

    subs    r6, r6, #2
    bhs     .Lloop64_div
.Ltail64_div:
    tst     r6, #1
    beq     .Ldone64_div
    subs    lr, r0, r2
    sbcs    ip, r1, r3
    movcs   r0, lr
    movcs   r1, ip
    adcs    r4, r4, r4
    adc     r5, r5, r5
.Ldone64_div:
    mov     r2, r0              @ rem_lo
    mov     r3, r1              @ rem_hi
    mov     r0, r4              @ quot_lo
    mov     r1, r5              @ quot_hi
    pop     {r4, r5, r6, pc}
.Ldiv64_is32:
    push    {r4, lr}            @ keep 8B stack alignment
    mov     r1, r2
    bl      __aeabi_uidivmod
    mov     r2, r1              @ rem_lo
    mov     r1, #0              @ quot_hi
    mov     r3, #0              @ rem_hi
    pop     {r4, pc}
.Lless64:
    mov     r2, r0
    mov     r3, r1
    mov     r0, #0
    mov     r1, #0
    bx      lr

__aeabi_idiv0:
    mov     r0, #0
    mov     r1, #0
    mov     r2, #0
    mov     r3, #0
    bx      lr

    .p2align 3
__aeabi_memcpy8:
__aeabi_memcpy4:
    subs    r2, r2, #32
    bhs     .Lge32_cpy
.Lsmall_cpy:
    lsls    r2, r2, #28         @ C = bit4 (16), N = bit3 (8)
    ldmiacs r1!, {r3, ip}
    stmiacs r0!, {r3, ip}
    ldmiacs r1!, {r3, ip}
    stmiacs r0!, {r3, ip}
    ldmiami r1!, {r3, ip}
    stmiami r0!, {r3, ip}
    lsls    r2, r2, #2          @ C = bit2 (4), N = bit1 (2)
    ldrcs   r3, [r1], #4
    strcs   r3, [r0], #4
    ldrhmi  r3, [r1], #2
    strhmi  r3, [r0], #2
    lsls    r2, r2, #2          @ C = bit0 (1)
    ldrbcs  r3, [r1], #1
    strbcs  r3, [r0], #1
    bx      lr
.Lge32_cpy:
    cmp     r2, #96             @ orig >= 128?
    bhs     .Llarge_cpy
.Lloop32_cpy:
    ldmia   r1!, {r3, ip}       @ 32..127B without stack
    stmia   r0!, {r3, ip}
    ldmia   r1!, {r3, ip}
    stmia   r0!, {r3, ip}
    ldmia   r1!, {r3, ip}
    stmia   r0!, {r3, ip}
    ldmia   r1!, {r3, ip}
    stmia   r0!, {r3, ip}
    subs    r2, r2, #32
    bhs     .Lloop32_cpy
    b       .Lsmall_cpy
.Llarge_cpy:
    push    {r4 - r11}
    ands    ip, r0, #28         @ align dst to 32B
    beq     .Laligned32_cpy
    rsb     ip, ip, #32
    sub     r2, r2, ip
    tst     ip, #4
    ldrne   r3, [r1], #4
    strne   r3, [r0], #4
    tst     ip, #8
    ldmiane r1!, {r3, r4}
    stmiane r0!, {r3, r4}
    tst     ip, #16
    ldmiane r1!, {r3 - r6}
    stmiane r0!, {r3 - r6}
.Laligned32_cpy:
    sub     r2, r2, #32         @ r2 = rem - 64 (>= 4)
.Lloop64_cpy:
    pld     [r1, #128]
    ldmia   r1!, {r4 - r11}
    stmia   r0!, {r4 - r11}
    ldmia   r1!, {r4 - r11}
    stmia   r0!, {r4 - r11}
    subs    r2, r2, #64
    bhs     .Lloop64_cpy
    adds    r2, r2, #32         @ trailing 32B?
    ldmiacs r1!, {r4 - r11}
    stmiacs r0!, {r4 - r11}
    pop     {r4 - r11}
    b       .Lsmall_cpy

    .p2align 3
__aeabi_memclr8:
__aeabi_memclr4:
    mov     r2, #0
    mov     r3, #0
    subs    r1, r1, #32
    bhs     .Lge32_clr
.Lsmall_clr:
    lsls    r1, r1, #28         @ C = bit4 (16), N = bit3 (8)
    stmiacs r0!, {r2, r3}
    stmiacs r0!, {r2, r3}
    stmiami r0!, {r2, r3}
    lsls    r1, r1, #2          @ C = bit2 (4), N = bit1 (2)
    strcs   r2, [r0], #4
    strhmi  r2, [r0], #2
    lsls    r1, r1, #2          @ C = bit0 (1)
    strbcs  r2, [r0], #1
    bx      lr
.Lge32_clr:
    cmp     r1, #96             @ orig >= 128?
    bhs     .Llarge_clr
.Lloop32_clr:
    stmia   r0!, {r2, r3}       @ 32..127B without stack
    stmia   r0!, {r2, r3}
    stmia   r0!, {r2, r3}
    stmia   r0!, {r2, r3}
    subs    r1, r1, #32
    bhs     .Lloop32_clr
    b       .Lsmall_clr
.Llarge_clr:
    push    {r4 - r9}
    mov     r4, #0
    mov     r5, #0
    mov     r6, #0
    mov     r7, #0
    mov     r8, #0
    mov     r9, #0
    ands    ip, r0, #60         @ align dst to 64B cache line
    beq     .Laligned64_clr
    rsb     ip, ip, #64
    sub     r1, r1, ip
    tst     ip, #4
    strne   r2, [r0], #4
    tst     ip, #8
    stmiane r0!, {r2, r3}
    tst     ip, #16
    stmiane r0!, {r2 - r5}
    tst     ip, #32
    stmiane r0!, {r2 - r9}
.Laligned64_clr:
    sub     r1, r1, #32         @ r1 = rem - 64 (>= 4)
.Lloop64_clr:
    stmia   r0!, {r2 - r9}
    stmia   r0!, {r2 - r9}
    subs    r1, r1, #64
    bhs     .Lloop64_clr
    adds    r1, r1, #32         @ trailing 32B?
    stmiacs r0!, {r2 - r9}
    pop     {r4 - r9}
    b       .Lsmall_clr
