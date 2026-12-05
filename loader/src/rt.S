.syntax unified
    .arch   armv7-a
    .arm

    .global __aeabi_uidiv, __aeabi_uidivmod, __aeabi_uldivmod
    .weak   __aeabi_idiv0

    .type   __aeabi_uidiv, %function
    .type   __aeabi_uidivmod, %function
    .type   __aeabi_uldivmod, %function
    .type   __aeabi_idiv0, %function

__aeabi_uidiv:
__aeabi_uidivmod:
    cmp     r1, #0
    beq     __aeabi_idiv0
    cmp     r0, r1
    blo     .Lless32
    clz     r2, r0
    clz     r3, r1
    sub     r3, r3, r2          @ r3 = clz(D) - clz(N)
    lsl     r1, r1, r3
    mov     r2, #0
.Lloop32:
    cmp     r0, r1
    subcs   r0, r0, r1
    adc     r2, r2, r2
    lsr     r1, r1, #1
    subs    r3, r3, #1
    bpl     .Lloop32
    mov     r1, r0              @ r1 = rem
    mov     r0, r2              @ r0 = quot
    bx      lr
.Lless32:
    mov     r1, r0
    mov     r0, #0
    bx      lr

__aeabi_uldivmod:
    orrs    ip, r2, r3
    beq     __aeabi_idiv0
    cmp     r1, r3
    cmpeq   r0, r2
    blo     .Lless64
    push    {r4, r5, r6, lr}

    /* 64-bit clz */
    cmp     r1, #0
    clzne   ip, r1
    clzeq   ip, r0
    addeq   ip, ip, #32         @ ip = clz(N)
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
.Lloop64:
    subs    lr, r0, r2
    sbcs    ip, r1, r3
    movcs   r0, lr
    movcs   r1, ip
    adcs    r4, r4, r4
    adc     r5, r5, r5
    lsrs    r3, r3, #1
    rrx     r2, r2
    subs    r6, r6, #1
    bpl     .Lloop64

    mov     r2, r0              @ rem_lo
    mov     r3, r1              @ rem_hi
    mov     r0, r4              @ quot_lo
    mov     r1, r5              @ quot_hi
    pop     {r4, r5, r6, pc}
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
