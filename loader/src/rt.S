.syntax unified
    .arch   armv7-a
    .arm
    .text

    .global __aeabi_uidiv, __aeabi_uidivmod, __aeabi_uldivmod
    .global __aeabi_memcpy, __aeabi_memcpy8, __aeabi_memcpy4
    .global __aeabi_memclr8, __aeabi_memclr4
    .global memset_explicit, memmove, memcmp
    .global strlen, strnlen, strcmp, strlcpy, strlcat, strcasecmp, strstr
    .weak   __aeabi_idiv0, __aeabi_ldiv0

    .irp fn, __aeabi_uidiv, __aeabi_uidivmod, __aeabi_uldivmod, \
             __aeabi_idiv0, __aeabi_ldiv0, \
             __aeabi_memcpy, __aeabi_memcpy8, __aeabi_memcpy4, \
             __aeabi_memclr8, __aeabi_memclr4, \
             memset_explicit, memmove, memcmp, \
             strlen, strnlen, strcmp, strlcpy, strlcat, strcasecmp, strstr
    .type   \fn, %function
    .endr

    .macro swar_consts ones, msbs
        movw    \ones, #0x0101
        movt    \ones, #0x0101
        lsl     \msbs, \ones, #7
    .endm

    .macro swar_nul out, w, ones, msbs, flags=1
        sub     \out, \w, \ones
        bic     \out, \out, \w
    .if \flags
        ands    \out, \out, \msbs
    .else
        and     \out, \out, \msbs
    .endif
    .endm

    .macro swar_tolower w
        and     ip, \w, r6
        add     lr, ip, r7
        add     ip, ip, r8
        bic     ip, lr, ip
        bic     ip, ip, \w
        and     ip, ip, r5
        orr     \w, \w, ip, lsr #2
    .endm

    .macro swar_diff out, w1, w2, ones, msbs
        swar_nul ip, \w1, \ones, \msbs, 0
        eor     \out, \w1, \w2
        orr     ip, ip, \out
        rev     ip, ip
        clz     ip, ip
        bic     ip, ip, #7
        lsr     \w1, \w1, ip
        lsr     \w2, \w2, ip
        and     \w1, \w1, #0xff
        and     \w2, \w2, #0xff
        sub     \out, \w1, \w2
    .endm

    .macro tolower_byte r
        sub     ip, \r, #'A'
        cmp     ip, #'Z' - 'A'
        addls   \r, \r, #32
    .endm

    .macro max_suffix lbl, cmp_lt, cmp_gt
        mov     r0, #-1
        mov     r1, #0
        mov     r2, #1
        mov     r3, #1
    .L\lbl\()_loop:
        add     ip, r1, r2
        cmp     ip, r5
        bhs     .L\lbl\()_done
        ldrb    r6, [r7, ip]
        add     ip, r0, r2
        ldrb    lr, [r7, ip]
        cmp     r6, lr
        \cmp_lt .L\lbl\()_adv_j
        \cmp_gt .L\lbl\()_reset
        cmp     r2, r3
        addne   r2, r2, #1
        addeq   r1, r1, r3
        moveq   r2, #1
        b       .L\lbl\()_loop
    .L\lbl\()_adv_j:
        add     r1, r1, r2
        mov     r2, #1
        sub     r3, r1, r0
        b       .L\lbl\()_loop
    .L\lbl\()_reset:
        mov     r0, r1
        add     r1, r1, #1
        mov     r2, #1
        mov     r3, #1
        b       .L\lbl\()_loop
    .L\lbl\()_done:
    .endm

    .p2align 3
__aeabi_uidiv:
__aeabi_uidivmod:
    cmp     r0, r1
    blo     .Lless32
    cmp     r1, #0
    beq     .Ldiv0_32
    clz     r2, r0
    clz     r3, r1
    sub     r3, r3, r2
    lsl     r1, r1, r3
    mov     r2, #0
.Lloop32_div:
    cmp     r0, r1
    subcs   r0, r0, r1
    adc     r2, r2, r2
    lsr     r1, r1, #1
    subs    r3, r3, #1
    bpl     .Lloop32_div
    mov     r1, r0
    mov     r0, r2
    bx      lr
.Lless32:
    mov     r1, r0
    mov     r0, #0
    bx      lr
.Ldiv0_32:
    cmp     r0, #0
    mvnne   r0, #0
    b       __aeabi_idiv0

    .p2align 3
__aeabi_uldivmod:
    cmp     r1, r3
    cmpeq   r0, r2
    blo     .Lless64
    orrs    ip, r2, r3
    beq     .Ldiv0_64
    cmp     r1, #0
    beq     .Ldiv64_is32
    push    {r4, r5, r6, lr}

    clz     ip, r1
    cmp     r3, #0
    clzne   r6, r3
    clzeq   r6, r2
    addeq   r6, r6, #32
    sub     r6, r6, ip

    cmp     r6, #32
    rsb     ip, r6, #32
    lslls   r3, r3, r6
    orrls   r3, r3, r2, lsr ip
    lslls   r2, r2, r6
    subhi   ip, r6, #32
    lslhi   r3, r2, ip
    movhi   r2, #0

    mov     r4, #0
    mov     r5, #0
.Lloop64_div:
    subs    lr, r0, r2
    sbcs    ip, r1, r3
    movcs   r0, lr
    movcs   r1, ip
    adcs    r4, r4, r4
    adc     r5, r5, r5
    lsrs    r3, r3, #1
    rrx     r2, r2
    subs    r6, r6, #1
    bpl     .Lloop64_div

    mov     r2, r0
    mov     r3, r1
    mov     r0, r4
    mov     r1, r5
    pop     {r4, r5, r6, pc}
.Ldiv64_is32:
    push    {r4, lr}
    mov     r1, r2
    bl      __aeabi_uidivmod
    mov     r2, r1
    mov     r1, #0
    mov     r3, #0
    pop     {r4, pc}
.Lless64:
    mov     r2, r0
    mov     r3, r1
    mov     r0, #0
    mov     r1, #0
    bx      lr
.Ldiv0_64:
    orrs    ip, r0, r1
    mvnne   r0, #0
    mvnne   r1, #0
    b       __aeabi_ldiv0

__aeabi_idiv0:
__aeabi_ldiv0:
    bx      lr

    .p2align 3
__aeabi_memcpy:
    cmp     r2, #4
    blo     .Ltiny_cpy
.Lalign_dst_cpy:
    tst     r0, #3
    beq     .Laligned_dst_cpy
    ldrb    r3, [r1], #1
    strb    r3, [r0], #1
    sub     r2, r2, #1
    b       .Lalign_dst_cpy
.Laligned_dst_cpy:
    ands    ip, r1, #3
    bne     .Lcpy_unaligned_src
__aeabi_memcpy8:
__aeabi_memcpy4:
    subs    r2, r2, #32
    bhs     .Lcpy_ge32
.Lcpy_small:
    lsls    r2, r2, #28
    ldmiacs r1!, {r3, ip}
    stmiacs r0!, {r3, ip}
    ldmiacs r1!, {r3, ip}
    stmiacs r0!, {r3, ip}
    ldmiami r1!, {r3, ip}
    stmiami r0!, {r3, ip}
    lsls    r2, r2, #2
    ldrcs   r3, [r1], #4
    strcs   r3, [r0], #4
    ldrhmi  r3, [r1], #2
    strhmi  r3, [r0], #2
    lsls    r2, r2, #2
    ldrbcs  r3, [r1]
    strbcs  r3, [r0]
    bx      lr

.Lcpy_ge32:
    cmp     r2, #96
    bhs     .Lcpy_large
.Lcpy_loop32:
    .rept 4
    ldmia   r1!, {r3, ip}
    stmia   r0!, {r3, ip}
    .endr
    subs    r2, r2, #32
    bhs     .Lcpy_loop32
    b       .Lcpy_small

.Lcpy_large:
    push    {r4 - r11}
    ands    ip, r0, #28
    beq     .Lcpy_aligned32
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
.Lcpy_aligned32:
    sub     r2, r2, #32
.Lcpy_loop64:
    pld     [r1, #128]
    .rept 2
    ldmia   r1!, {r4 - r11}
    stmia   r0!, {r4 - r11}
    .endr
    subs    r2, r2, #64
    bhs     .Lcpy_loop64
    adds    r2, r2, #32
    ldmiacs r1!, {r4 - r11}
    stmiacs r0!, {r4 - r11}
    pop     {r4 - r11}
    b       .Lcpy_small

.Lcpy_unaligned_src:
    cmp     r2, #4
    blo     .Ltiny_cpy
    push    {r4 - r7, r9, r10}
    lsl     r9, ip, #3
    rsb     r10, r9, #32
    bic     r1, r1, #3
    ldr     r3, [r1], #4
    subs    r2, r2, #16
    blo     .Lcpy_u_lt16
.Lcpy_u_loop16:
    pld     [r1, #128]
    ldmia   r1!, {r4 - r7}
    lsr     r3, r3, r9
    orr     r3, r3, r4, lsl r10
    lsr     r4, r4, r9
    orr     r4, r4, r5, lsl r10
    lsr     r5, r5, r9
    orr     r5, r5, r6, lsl r10
    lsr     r6, r6, r9
    orr     r6, r6, r7, lsl r10
    stmia   r0!, {r3 - r6}
    mov     r3, r7
    subs    r2, r2, #16
    bhs     .Lcpy_u_loop16
.Lcpy_u_lt16:
    adds    r2, r2, #12
    blo     .Lcpy_u_tail
.Lcpy_u_loop4:
    ldr     r4, [r1], #4
    lsr     r3, r3, r9
    orr     r3, r3, r4, lsl r10
    str     r3, [r0], #4
    mov     r3, r4
    subs    r2, r2, #4
    bhs     .Lcpy_u_loop4
.Lcpy_u_tail:
    adds    r2, r2, #4
    sub     r1, r1, #4
    add     r1, r1, r9, lsr #3
    pop     {r4 - r7, r9, r10}
.Ltiny_cpy:
    lsls    r2, r2, #31
    ldrbcs  r3, [r1], #1
    strbcs  r3, [r0], #1
    ldrbcs  r3, [r1], #1
    strbcs  r3, [r0], #1
    ldrbmi  r3, [r1]
    strbmi  r3, [r0]
    bx      lr

    .p2align 3
__aeabi_memclr8:
__aeabi_memclr4:
    mov     r2, r1
    mov     r1, #0
    .p2align 3
memset_explicit:
    cmp     r2, #4
    blo     .Ltiny_set
    mov     ip, r0
    and     r1, r1, #0xff
    orr     r1, r1, r1, lsl #8
    orr     r1, r1, r1, lsl #16
    ands    r3, r0, #3
    beq     .Laligned4_set
    tst     r0, #1
    strbne  r1, [r0], #1
    subne   r2, r2, #1
    tst     r0, #2
    strhne  r1, [r0], #2
    subne   r2, r2, #2
.Laligned4_set:
    mov     r3, r1
    subs    r2, r2, #32
    bhs     .Lge32_set
.Lsmall_set:
    lsls    r2, r2, #28
    stmiacs r0!, {r1, r3}
    stmiacs r0!, {r1, r3}
    stmiami r0!, {r1, r3}
    lsls    r2, r2, #2
    strcs   r1, [r0], #4
    strhmi  r1, [r0], #2
    lsls    r2, r2, #2
    strbcs  r1, [r0]
    mov     r0, ip
    bx      lr
.Ltiny_set:
    mov     r3, r0
    lsls    r2, r2, #31
    strbcs  r1, [r3], #1
    strbcs  r1, [r3], #1
    strbmi  r1, [r3]
    bx      lr
.Lge32_set:
    cmp     r2, #96
    bhs     .Llarge_set
.Lloop32_set:
    .rept 4
    stmia   r0!, {r1, r3}
    .endr
    subs    r2, r2, #32
    bhs     .Lloop32_set
    b       .Lsmall_set
.Llarge_set:
    push    {r4 - r10, ip}
    mov     r4, r1
    mov     r5, r1
    mov     r6, r1
    mov     r7, r1
    mov     r8, r1
    mov     r9, r1
    ands    ip, r0, #28
    beq     .Laligned32_set
    rsb     ip, ip, #32
    sub     r2, r2, ip
    tst     ip, #4
    strne   r1, [r0], #4
    tst     ip, #8
    stmiane r0!, {r1, r3}
    tst     ip, #16
    stmiane r0!, {r1, r3, r4, r5}
.Laligned32_set:
    sub     r2, r2, #32
.Lloop64_set:
    .rept 2
    stmia   r0!, {r1, r3 - r9}
    .endr
    subs    r2, r2, #64
    bhs     .Lloop64_set
    adds    r2, r2, #32
    stmiacs r0!, {r1, r3 - r9}
    pop     {r4 - r10, ip}
    b       .Lsmall_set

    .p2align 3
memmove:
    cmp     r2, #0
    cmpne   r0, r1
    bxeq    lr
    cmp     r2, #4
    bls     .Ltiny_move
    push    {r0, lr}
    cmp     r0, r1
    blo     .Lforward
    sub     ip, r0, r1
    cmp     ip, r2
    bhs     .Lforward

.Lbackward:
    add     r0, r0, r2
    add     r1, r1, r2
.Lbwd_align_dst:
    tst     r0, #3
    beq     .Lbwd_dst_aligned4
    ldrb    r3, [r1, #-1]!
    strb    r3, [r0, #-1]!
    sub     r2, r2, #1
    b       .Lbwd_align_dst
.Lbwd_dst_aligned4:
    ands    ip, r1, #3
    bne     .Lbwd_unaligned_src
    subs    r2, r2, #32
    bhs     .Lbwd_ge32
.Lbwd_small:
    lsls    r2, r2, #28
    ldmdbcs r1!, {r3, ip}
    stmdbcs r0!, {r3, ip}
    ldmdbcs r1!, {r3, ip}
    stmdbcs r0!, {r3, ip}
    ldmdbmi r1!, {r3, ip}
    stmdbmi r0!, {r3, ip}
    lsls    r2, r2, #2
    ldrcs   r3, [r1, #-4]!
    strcs   r3, [r0, #-4]!
    ldrhmi  r3, [r1, #-2]!
    strhmi  r3, [r0, #-2]!
    lsls    r2, r2, #2
    ldrbcs  r3, [r1, #-1]!
    strbcs  r3, [r0, #-1]!
    pop     {r0, pc}
.Lbwd_ge32:
    cmp     r2, #96
    bhs     .Lbwd_large
.Lbwd_loop32:
    .rept 4
    ldmdb   r1!, {r3, ip}
    stmdb   r0!, {r3, ip}
    .endr
    subs    r2, r2, #32
    bhs     .Lbwd_loop32
    b       .Lbwd_small
.Lbwd_large:
    push    {r4 - r11}
    ands    ip, r0, #28
    beq     .Lbwd_aligned32
    sub     r2, r2, ip
    tst     ip, #4
    ldrne   r3, [r1, #-4]!
    strne   r3, [r0, #-4]!
    tst     ip, #8
    ldmdbne r1!, {r3, r4}
    stmdbne r0!, {r3, r4}
    tst     ip, #16
    ldmdbne r1!, {r3 - r6}
    stmdbne r0!, {r3 - r6}
.Lbwd_aligned32:
    sub     r2, r2, #32
.Lbwd_loop64:
    pld     [r1, #-128]
    .rept 2
    ldmdb   r1!, {r4 - r11}
    stmdb   r0!, {r4 - r11}
    .endr
    subs    r2, r2, #64
    bhs     .Lbwd_loop64
    adds    r2, r2, #32
    ldmdbcs r1!, {r4 - r11}
    stmdbcs r0!, {r4 - r11}
    pop     {r4 - r11}
    b       .Lbwd_small

.Lbwd_unaligned_src:
    cmp     r2, #4
    blo     .Lbwd_byte_tail
    push    {r4 - r11}
    lsl     r9, ip, #3
    rsb     r10, r9, #32
    bic     r1, r1, #3
    ldr     r3, [r1]
    subs    r2, r2, #16
    blo     .Lbwd_u_lt16
.Lbwd_u_loop16:
    pld     [r1, #-128]
    ldmdb   r1!, {r4 - r7}
    lsl     r8, r3, r10
    orr     r8, r8, r7, lsr r9
    lsl     r7, r7, r10
    orr     r7, r7, r6, lsr r9
    lsl     r6, r6, r10
    orr     r6, r6, r5, lsr r9
    lsl     r5, r5, r10
    orr     r5, r5, r4, lsr r9
    stmdb   r0!, {r5 - r8}
    mov     r3, r4
    subs    r2, r2, #16
    bhs     .Lbwd_u_loop16
.Lbwd_u_lt16:
    adds    r2, r2, #12
    blo     .Lbwd_u_tail
.Lbwd_u_loop4:
    ldr     r4, [r1, #-4]!
    lsl     r3, r3, r10
    orr     r3, r3, r4, lsr r9
    str     r3, [r0, #-4]!
    mov     r3, r4
    subs    r2, r2, #4
    bhs     .Lbwd_u_loop4
.Lbwd_u_tail:
    adds    r2, r2, #4
    add     r1, r1, r9, lsr #3
    pop     {r4 - r11}
.Lbwd_byte_tail:
    cmp     r2, #0
    popeq   {r0, pc}
1:  ldrb    r3, [r1, #-1]!
    strb    r3, [r0, #-1]!
    subs    r2, r2, #1
    bne     1b
    pop     {r0, pc}

.Lforward:
    bl      __aeabi_memcpy
    pop     {r0, pc}

.Ltiny_move:
    cmp     r0, r1
    blo     .Ltiny_fwd_move
.Ltiny_bwd_move:
    subs    r2, r2, #1
    ldrb    r3, [r1, r2]
    strb    r3, [r0, r2]
    bne     .Ltiny_bwd_move
    bx      lr
.Ltiny_fwd_move:
    mov     ip, r0
1:  ldrb    r3, [r1], #1
    strb    r3, [ip], #1
    subs    r2, r2, #1
    bne     1b
    bx      lr

    .p2align 3
memcmp:
    cmp     r2, #0
    cmpne   r0, r1
    moveq   r0, #0
    bxeq    lr
    cmp     r2, #4
    blo     .Ltiny_memcmp
    tst     r0, #3
    beq     .Laligned_memcmp
.Lhead_memcmp:
    ldrb    r3, [r0], #1
    ldrb    ip, [r1], #1
    cmp     r3, ip
    subne   r0, r3, ip
    bxne    lr
    sub     r2, r2, #1
    tst     r0, #3
    bne     .Lhead_memcmp
.Laligned_memcmp:
    ands    ip, r1, #3
    bne     .Lunaligned_memcmp
    cmp     r2, #32
    blo     .Lsmall_memcmp
    push    {r4 - r11}
    sub     r2, r2, #16
    .p2align 3
.Lloop16_memcmp:
    pld     [r0, #128]
    pld     [r1, #128]
    ldmia   r0!, {r4 - r7}
    ldmia   r1!, {r8 - r11}
    cmp     r4, r8
    cmpeq   r5, r9
    cmpeq   r6, r10
    cmpeq   r7, r11
    bne     .Ldiff16_memcmp
    subs    r2, r2, #16
    bhs     .Lloop16_memcmp
    adds    r2, r2, #16
    pop     {r4 - r11}
.Lsmall_memcmp:
    subs    r2, r2, #4
    blo     .Ltail_bytes_memcmp
.Lloop4_memcmp:
    ldr     r3, [r0], #4
    ldr     ip, [r1], #4
    cmp     r3, ip
    bne     .Ldiff_word_memcmp
    subs    r2, r2, #4
    bhs     .Lloop4_memcmp
.Ltail_bytes_memcmp:
    adds    r2, r2, #4
    beq     .Lret_zero_memcmp
.Ltiny_memcmp:
    ldrb    r3, [r0], #1
    ldrb    ip, [r1], #1
    cmp     r3, ip
    subne   r0, r3, ip
    bxne    lr
    subs    r2, r2, #1
    bne     .Ltiny_memcmp
.Lret_zero_memcmp:
    mov     r0, #0
    bx      lr

.Lunaligned_memcmp:
    cmp     r2, #4
    blo     .Ltiny_memcmp
    push    {r4 - r10, lr}
    lsl     r9, ip, #3
    rsb     r10, r9, #32
    bic     r1, r1, #3
    ldr     r8, [r1], #4
    subs    r2, r2, #8
    blo     .Lmemcmp_u_lt8
    .p2align 3
.Lmemcmp_u_loop8:
    pld     [r0, #128]
    pld     [r1, #128]
    ldmia   r0!, {r4, r5}
    ldmia   r1!, {r6, r7}
    lsr     r3, r8, r9
    orr     r3, r3, r6, lsl r10
    cmp     r4, r3
    bne     .Lmemcmp_u_diff0
    lsr     lr, r6, r9
    orr     lr, lr, r7, lsl r10
    cmp     r5, lr
    bne     .Lmemcmp_u_diff1
    mov     r8, r7
    subs    r2, r2, #8
    bhs     .Lmemcmp_u_loop8
.Lmemcmp_u_lt8:
    adds    r2, r2, #4
    blo     .Lmemcmp_u_tail
    ldr     r4, [r0], #4
    ldr     r6, [r1], #4
    lsr     r3, r8, r9
    orr     r3, r3, r6, lsl r10
    cmp     r4, r3
    bne     .Lmemcmp_u_diff0
    sub     r2, r2, #4
.Lmemcmp_u_tail:
    adds    r2, r2, #4
    beq     .Lmemcmp_u_zero
    sub     r1, r1, #4
    add     r1, r1, r9, lsr #3
    pop     {r4 - r10, lr}
    b       .Ltiny_memcmp
.Lmemcmp_u_zero:
    mov     r0, #0
    pop     {r4 - r10, pc}
.Lmemcmp_u_diff1:
    mov     r4, r5
    mov     r3, lr
.Lmemcmp_u_diff0:
    mov     ip, r3
    mov     r3, r4
    pop     {r4 - r10, lr}
    b       .Ldiff_word_memcmp

.Ldiff16_memcmp:
    cmp     r4, r8
    movne   r3, r4
    movne   ip, r8
    bne     .Ldiff_pop_memcmp
    cmp     r5, r9
    movne   r3, r5
    movne   ip, r9
    bne     .Ldiff_pop_memcmp
    cmp     r6, r10
    movne   r3, r6
    movne   ip, r10
    moveq   r3, r7
    moveq   ip, r11
.Ldiff_pop_memcmp:
    pop     {r4 - r11}
.Ldiff_word_memcmp:
    eor     r0, r3, ip
    rev     r0, r0
    clz     r0, r0
    bic     r0, r0, #7
    lsr     r3, r3, r0
    lsr     ip, ip, r0
    and     r3, r3, #0xff
    and     ip, ip, #0xff
    sub     r0, r3, ip
    bx      lr

    .p2align 3
strlen:
    mov     ip, r0
    tst     r0, #3
    beq     .Laligned4_strlen
.Lhead_strlen:
    ldrb    r1, [r0], #1
    cmp     r1, #0
    beq     .Ldone_tiny_strlen
    tst     r0, #3
    bne     .Lhead_strlen
.Laligned4_strlen:
    push    {r4, lr}
    mov     r4, ip
    swar_consts r2, r3
    .p2align 3
.Lloop4_strlen:
    ldr     r1, [r0], #4
    swar_nul ip, r1, r2, r3
    beq     .Lloop4_strlen
    sub     r0, r0, #4
    rev     ip, ip
    sub     r0, r0, r4
    clz     ip, ip
    add     r0, r0, ip, lsr #3
    pop     {r4, pc}
.Ldone_tiny_strlen:
    sub     r0, r0, ip
    sub     r0, r0, #1
    bx      lr

    .p2align 3
strnlen:
    cmp     r1, #0
    moveq   r0, #0
    bxeq    lr
    mov     ip, r0
    tst     r0, #3
    beq     .Laligned4_strnlen
.Lhead_strnlen:
    ldrb    r2, [r0], #1
    cmp     r2, #0
    beq     .Lfound_tiny_strnlen
    subs    r1, r1, #1
    beq     .Lmax_tiny_strnlen
    tst     r0, #3
    bne     .Lhead_strnlen
.Laligned4_strnlen:
    cmp     r1, #4
    blo     .Ltail_scan_strnlen
    push    {r4, lr}
    mov     r4, ip
    swar_consts r2, r3
    subs    r1, r1, #4
    .p2align 3
.Lloop4_strnlen:
    ldr     lr, [r0], #4
    swar_nul ip, lr, r2, r3
    bne     .Lfound_word_strnlen
    subs    r1, r1, #4
    bhs     .Lloop4_strnlen
    adds    r1, r1, #4
    beq     .Lmax_pop_strnlen
.Lless4_loop_strnlen:
    ldrb    lr, [r0], #1
    cmp     lr, #0
    beq     .Lfound_byte_strnlen
    subs    r1, r1, #1
    bne     .Lless4_loop_strnlen
.Lmax_pop_strnlen:
    sub     r0, r0, r4
    pop     {r4, pc}
.Lfound_byte_strnlen:
    sub     r0, r0, r4
    sub     r0, r0, #1
    pop     {r4, pc}
.Lfound_word_strnlen:
    sub     r0, r0, #4
    rev     ip, ip
    sub     r0, r0, r4
    clz     ip, ip
    add     r0, r0, ip, lsr #3
    pop     {r4, pc}
.Ltail_scan_strnlen:
    ldrb    r2, [r0], #1
    cmp     r2, #0
    beq     .Lfound_tiny_strnlen
    subs    r1, r1, #1
    bne     .Ltail_scan_strnlen
.Lmax_tiny_strnlen:
    sub     r0, r0, ip
    bx      lr
.Lfound_tiny_strnlen:
    sub     r0, r0, ip
    sub     r0, r0, #1
    bx      lr

    .p2align 3
strcmp:
    cmp     r0, r1
    moveq   r0, #0
    bxeq    lr
    tst     r0, #3
    bne     .Lhead_strcmp

    ldrb    r2, [r0]
    ldrb    r3, [r1]
    cmp     r2, r3
    subne   r0, r2, r3
    bxne    lr
    cmp     r2, #0
    moveq   r0, #0
    bxeq    lr
    b       .Laligned_strcmp

.Lhead_strcmp:
    ldrb    r2, [r0], #1
    ldrb    r3, [r1], #1
    cmp     r2, r3
    subne   r0, r2, r3
    bxne    lr
    cmp     r2, #0
    moveq   r0, #0
    bxeq    lr
    tst     r0, #3
    bne     .Lhead_strcmp

.Laligned_strcmp:
    ands    ip, r1, #3
    bne     .Lunaligned_strcmp
    push    {r4, r5}
    swar_consts r4, r5
    .p2align 3
.Lloop4_strcmp:
    ldr     r2, [r0], #4
    ldr     r3, [r1], #4
    cmp     r2, r3
    bne     .Ldiff_strcmp
    swar_nul ip, r2, r4, r5
    beq     .Lloop4_strcmp
    mov     r0, #0
    pop     {r4, r5}
    bx      lr
.Ldiff_strcmp:
    swar_diff r0, r2, r3, r4, r5
    pop     {r4, r5}
    bx      lr

.Lunaligned_strcmp:
    push    {r4 - r8, lr}
    swar_consts r4, r5
    lsl     r7, ip, #3
    rsb     r8, r7, #32
    bic     r1, r1, #3
    ldr     r6, [r1], #4
    .p2align 3
.Lu_loop4_strcmp:
    lsl     ip, r1, #20
    cmp     ip, #0
    beq     .Lu_page_edge_strcmp
    ldr     r2, [r0], #4
    ldr     lr, [r1], #4
    lsr     r3, r6, r7
    orr     r3, r3, lr, lsl r8
    mov     r6, lr
    cmp     r2, r3
    bne     .Lu_diff_strcmp
    swar_nul ip, r2, r4, r5
    beq     .Lu_loop4_strcmp
.Lu_equal_strcmp:
    mov     r0, #0
    pop     {r4 - r8, pc}
.Lu_diff_strcmp:
    swar_diff r0, r2, r3, r4, r5
    pop     {r4 - r8, pc}

.Lu_page_edge_strcmp:
    sub     r1, r1, #4
    add     r1, r1, r7, lsr #3
.Lu_edge_loop_strcmp:
    ldrb    r2, [r0], #1
    ldrb    r3, [r1], #1
    cmp     r2, r3
    subne   r0, r2, r3
    popne   {r4 - r8, pc}
    cmp     r2, #0
    beq     .Lu_equal_strcmp
    lsl     ip, r1, #20
    cmp     ip, #0xFFD00000
    bhs     .Lu_edge_loop_strcmp
    tst     r0, #3
    bne     .Lu_edge_loop_strcmp
    bic     r1, r1, #3
    ldr     r6, [r1], #4
    b       .Lu_loop4_strcmp

    .p2align 3
strlcpy:
    cmp     r2, #1
    blo     .Lzero_strlcpy
    beq     .Lone_strlcpy
    sub     r2, r2, #1
    mov     ip, r1
.Lhead_strlcpy:
    tst     r0, #3
    beq     .Laligned_dst_strlcpy
    ldrb    r3, [r1], #1
    strb    r3, [r0], #1
    cmp     r3, #0
    beq     .Ldone_tiny_strlcpy
    subs    r2, r2, #1
    beq     .Ltail_truncate_strlcpy
    b       .Lhead_strlcpy

.Laligned_dst_strlcpy:
    cmp     r2, #4
    blo     .Ltail_bytes_strlcpy
    tst     r1, #3
    bne     .Lu_strlcpy

    push    {r4, r5, r6, lr}
    mov     r4, ip
    swar_consts r5, r6
    subs    r2, r2, #4
    .p2align 3
.Lloop4_strlcpy:
    ldr     r3, [r1], #4
    swar_nul ip, r3, r5, r6
    bne     .Lfound_nul_strlcpy
    str     r3, [r0], #4
    subs    r2, r2, #4
    bhs     .Lloop4_strlcpy
    adds    r2, r2, #4
.Lless4_loop_strlcpy:
    subs    r2, r2, #1
    blo     .Ltruncate_pop_strlcpy
    ldrb    r3, [r1], #1
    strb    r3, [r0], #1
    cmp     r3, #0
    bne     .Lless4_loop_strlcpy
    sub     r0, r1, r4
    sub     r0, r0, #1
    pop     {r4, r5, r6, pc}

.Lfound_nul_strlcpy:
    rev     ip, ip
    clz     ip, ip
    sub     r1, r1, r4
    sub     r1, r1, #4
.Lwrite_tail_nul_strlcpy:
    tst     ip, #16
    strhne  r3, [r0], #2
    lsrne   r3, r3, #16
    tst     ip, #8
    strbeq  r3, [r0]
    strhne  r3, [r0]
    add     r0, r1, ip, lsr #3
    pop     {r4, r5, r6, pc}

.Ltruncate_pop_strlcpy:
    mov     r3, #0
    strb    r3, [r0]
    sub     r4, r1, r4
    mov     r0, r1
    bl      strlen
    add     r0, r0, r4
    pop     {r4, r5, r6, pc}

.Lu_strlcpy:
    push    {r4 - r10, lr}
    mov     r4, ip
    swar_consts r5, r6
    and     r8, r1, #3
    lsl     r8, r8, #3
    rsb     r9, r8, #32
    bic     r1, r1, #3
    ldr     r7, [r1], #4
    subs    r2, r2, #4
    .p2align 3
.Lu_loop4_strlcpy:
    lsl     ip, r1, #20
    cmp     ip, #0
    beq     .Lu_page_edge_strlcpy
    ldr     lr, [r1], #4
    lsr     r3, r7, r8
    orr     r3, r3, lr, lsl r9
    swar_nul ip, r3, r5, r6
    bne     .Lu_found_nul_strlcpy
    str     r3, [r0], #4
    mov     r7, lr
    subs    r2, r2, #4
    bhs     .Lu_loop4_strlcpy
    adds    r2, r2, #4
    sub     r1, r1, #4
    add     r1, r1, r8, lsr #3
.Lu_less4_strlcpy:
    subs    r2, r2, #1
    blo     .Lu_trunc_pop_strlcpy
    ldrb    r3, [r1], #1
    strb    r3, [r0], #1
    cmp     r3, #0
    bne     .Lu_less4_strlcpy
    sub     r0, r1, r4
    sub     r0, r0, #1
    pop     {r4 - r10, pc}

.Lu_found_nul_strlcpy:
    rev     ip, ip
    clz     ip, ip
    sub     r1, r1, #8
    add     r1, r1, r8, lsr #3
    sub     r1, r1, r4
    tst     ip, #16
    strhne  r3, [r0], #2
    lsrne   r3, r3, #16
    tst     ip, #8
    strbeq  r3, [r0]
    strhne  r3, [r0]
    add     r0, r1, ip, lsr #3
    pop     {r4 - r10, pc}

.Lu_trunc_pop_strlcpy:
    mov     r3, #0
    strb    r3, [r0]
    sub     r4, r1, r4
    mov     r0, r1
    bl      strlen
    add     r0, r0, r4
    pop     {r4 - r10, pc}

.Lu_page_edge_strlcpy:
    adds    r2, r2, #4
    sub     r1, r1, #4
    add     r1, r1, r8, lsr #3
.Lu_edge_loop_strlcpy:
    ldrb    r3, [r1], #1
    strb    r3, [r0], #1
    cmp     r3, #0
    beq     .Lu_edge_done_strlcpy
    subs    r2, r2, #1
    beq     .Lu_trunc_pop_strlcpy
    lsl     ip, r1, #20
    cmp     ip, #0xFFD00000
    bhs     .Lu_edge_loop_strlcpy
    tst     r0, #3
    bne     .Lu_edge_loop_strlcpy
    subs    r2, r2, #4
    blo     .Lu_edge_lt4_strlcpy
    bic     r1, r1, #3
    ldr     r7, [r1], #4
    b       .Lu_loop4_strlcpy
.Lu_edge_lt4_strlcpy:
    adds    r2, r2, #4
    b       .Lu_less4_strlcpy
.Lu_edge_done_strlcpy:
    sub     r0, r1, r4
    sub     r0, r0, #1
    pop     {r4 - r10, pc}

.Ltail_bytes_strlcpy:
    subs    r2, r2, #1
    blo     .Ltail_truncate_strlcpy
    ldrb    r3, [r1], #1
    strb    r3, [r0], #1
    cmp     r3, #0
    bne     .Ltail_bytes_strlcpy
.Ldone_tiny_strlcpy:
    sub     r0, r1, ip
    sub     r0, r0, #1
    bx      lr

.Ltail_truncate_strlcpy:
    push    {r4, lr}
    mov     r3, #0
    strb    r3, [r0]
    sub     r4, r1, ip
    mov     r0, r1
    bl      strlen
    add     r0, r0, r4
    pop     {r4, pc}

.Lone_strlcpy:
    mov     r3, #0
    strb    r3, [r0]
.Lzero_strlcpy:
    mov     r0, r1
    b       strlen

    .p2align 3
strlcat:
    cmp     r2, #0
    moveq   r0, r1
    beq     strlen
    push    {r4, r5, r6, lr}
    mov     r4, r0
    mov     r5, r1
    mov     r6, r2
    mov     r1, r2
    bl      strnlen
    cmp     r0, r6
    beq     .Lfull_strlcat
    sub     r2, r6, r0
    add     r0, r4, r0
    sub     r4, r0, r4
    mov     r1, r5
    bl      strlcpy
    add     r0, r0, r4
    pop     {r4, r5, r6, pc}
.Lfull_strlcat:
    mov     r0, r5
    bl      strlen
    add     r0, r0, r6
    pop     {r4, r5, r6, pc}

    .p2align 3
strcasecmp:
    cmp     r0, r1
    moveq   r0, #0
    bxeq    lr
    tst     r0, #3
    bne     .Lhead_casecmp

    ldrb    r2, [r0]
    ldrb    r3, [r1]
    cmp     r2, r3
    beq     .Lbyte0_eq_casecmp
    tolower_byte r2
    tolower_byte r3
    cmp     r2, r3
    subne   r0, r2, r3
    bxne    lr
.Lbyte0_eq_casecmp:
    cmp     r2, #0
    moveq   r0, #0
    bxeq    lr
    b       .Laligned_casecmp

.Lhead_casecmp:
    ldrb    r2, [r0], #1
    ldrb    r3, [r1], #1
    tolower_byte r2
    tolower_byte r3
    cmp     r2, r3
    subne   r0, r2, r3
    bxne    lr
    cmp     r2, #0
    moveq   r0, #0
    bxeq    lr
    tst     r0, #3
    bne     .Lhead_casecmp

.Laligned_casecmp:
    push    {r4 - r8, lr}
    swar_consts r4, r5
    mvn     r6, r5
    movw    r7, #0x3F3F
    movt    r7, #0x3F3F
    movw    r8, #0x2525
    movt    r8, #0x2525
    ands    ip, r1, #3
    bne     .Lunaligned_casecmp
    .p2align 3
.Lloop4_casecmp:
    ldr     r2, [r0], #4
    ldr     r3, [r1], #4
    cmp     r2, r3
    bne     .Ldiff_words_casecmp
    swar_nul ip, r2, r4, r5
    beq     .Lloop4_casecmp
.Lequal_casecmp:
    mov     r0, #0
    pop     {r4 - r8, pc}
.Ldiff_words_casecmp:
    swar_tolower r2
    swar_tolower r3
    cmp     r2, r3
    bne     .Lmismatch_bytes_casecmp
    swar_nul ip, r2, r4, r5
    beq     .Lloop4_casecmp
    b       .Lequal_casecmp
.Lmismatch_bytes_casecmp:
    swar_diff r0, r2, r3, r4, r5
    pop     {r4 - r8, pc}

.Lunaligned_casecmp:
    push    {r9 - r11, ip}
    lsl     r10, ip, #3
    rsb     r11, r10, #32
    bic     r1, r1, #3
    ldr     r9, [r1], #4
    .p2align 3
.Lu_loop4_casecmp:
    lsl     ip, r1, #20
    cmp     ip, #0
    beq     .Lu_page_edge_casecmp
    ldr     r2, [r0], #4
    ldr     lr, [r1], #4
    lsr     r3, r9, r10
    orr     r3, r3, lr, lsl r11
    mov     r9, lr
    cmp     r2, r3
    bne     .Lu_diff_words_casecmp
    swar_nul ip, r2, r4, r5
    beq     .Lu_loop4_casecmp
.Lu_equal_casecmp:
    mov     r0, #0
    pop     {r9 - r11, ip}
    pop     {r4 - r8, pc}
.Lu_diff_words_casecmp:
    swar_tolower r2
    swar_tolower r3
    cmp     r2, r3
    bne     .Lu_mismatch_casecmp
    swar_nul ip, r2, r4, r5
    beq     .Lu_loop4_casecmp
    b       .Lu_equal_casecmp
.Lu_mismatch_casecmp:
    swar_diff r0, r2, r3, r4, r5
    pop     {r9 - r11, ip}
    pop     {r4 - r8, pc}

.Lu_page_edge_casecmp:
    sub     r1, r1, #4
    add     r1, r1, r10, lsr #3
.Lu_edge_loop_casecmp:
    ldrb    r2, [r0], #1
    ldrb    r3, [r1], #1
    tolower_byte r2
    tolower_byte r3
    cmp     r2, r3
    subne   r0, r2, r3
    popne   {r9 - r11, ip}
    popne   {r4 - r8, pc}
    cmp     r2, #0
    beq     .Lu_equal_casecmp
    lsl     ip, r1, #20
    cmp     ip, #0xFFD00000
    bhs     .Lu_edge_loop_casecmp
    tst     r0, #3
    bne     .Lu_edge_loop_casecmp
    bic     r1, r1, #3
    ldr     r9, [r1], #4
    b       .Lu_loop4_casecmp

    .p2align 3
strstr:
    ldrb    r2, [r1]
    cmp     r2, #0
    bxeq    lr
    ldrb    r3, [r1, #1]
    cmp     r3, #0
    beq     .Lchr_strstr

    push    {r4 - r10, lr}
    mov     r7, r1
    mov     r8, r2
    mov     r9, r3
    mov     r10, #64
    swar_consts r4, r5
    orr     r6, r2, r2, lsl #8
    orr     r6, r6, r6, lsl #16

.Lhead_strstr:
    tst     r0, #3
    beq     .Laligned_strstr
    ldrb    r3, [r0], #1
    cmp     r3, #0
    beq     .Lnot_found_strstr
    cmp     r3, r8
    bne     .Lhead_strstr
    ldrb    r2, [r0]
    cmp     r2, r9
    bne     .Lhead_strstr
    sub     lr, r0, #1
    mov     r2, #2
    b       .Lverify_loop_strstr

.Laligned_strstr:
    .p2align 3
.Lloop4_strstr:
    ldr     r3, [r0], #4
    swar_nul ip, r3, r4, r5, 0
    eor     r2, r3, r6
    swar_nul r1, r2, r4, r5, 0
.Lnext_cand_strstr:
    orrs    r2, ip, r1
    beq     .Lloop4_strstr
    rev     r2, r2
    clz     r2, r2
    lsr     lr, r3, r2
    and     lr, lr, #0xff
    cmp     lr, #0
    beq     .Lnot_found_strstr
    cmp     lr, r8
    mov     lr, #0x80
    bic     r1, r1, lr, lsl r2
    bne     .Lnext_cand_strstr

    sub     lr, r0, #4
    add     lr, lr, r2, lsr #3
    ldrb    r2, [lr, #1]
    cmp     r2, r9
    bne     .Lnext_cand_strstr

    mov     r2, #2
.Lverify_loop_strstr:
    ldrb    ip, [r7, r2]
    cmp     ip, #0
    beq     .Lmatch_strstr
    ldrb    r3, [lr, r2]
    cmp     r3, ip
    bne     .Lverify_fail_strstr
    add     r2, r2, #1
    b       .Lverify_loop_strstr

.Lverify_fail_strstr:
    cmp     r3, #0
    beq     .Lnot_found_strstr
    subs    r10, r10, #1
    add     r0, lr, #1
    bne     .Lhead_strstr

.Ltwoway_strstr:
    mov     r4, r0
    mov     r0, r7
    bl      strlen
    mov     r5, r0

    max_suffix ms1, blo, bhi
    add     r8, r0, #1
    mov     r9, r3

    max_suffix ms2, bhi, blo
    add     r0, r0, #1
    cmp     r0, r8
    movhi   r8, r0
    movhi   r9, r3

    cmp     r8, #0
    beq     .Ltw_per_ok_strstr
    mov     r0, r7
    add     r1, r7, r9
    mov     r2, r8
    bl      memcmp
    cmp     r0, #0
    beq     .Ltw_per_ok_strstr
    sub     ip, r5, r8
    cmp     r8, ip
    movhs   r9, r8
    movlo   r9, ip
    add     r9, r9, #1
    mov     r10, #0
    b       .Ltw_init_strstr
.Ltw_per_ok_strstr:
    sub     r10, r5, r9
.Ltw_init_strstr:
    mov     r6, r4
    mov     r1, #0

.Ltw_loop_strstr:
    cmp     r6, r4
    movlo   r6, r4
    sub     r2, r6, r4
    cmp     r2, r5
    bhs     .Ltw_ready_strstr
    sub     r2, r5, r2
    push    {r1, r3}
    mov     r0, r6
    mov     r1, r2
    bl      strnlen
    pop     {r1, r3}
    add     r6, r6, r0
    sub     ip, r6, r4
    cmp     ip, r5
    blo     .Lnot_found_strstr

.Ltw_ready_strstr:
    cmp     r8, r1
    movhs   r2, r8
    movlo   r2, r1
.Ltw_right_strstr:
    cmp     r2, r5
    bhs     .Ltw_left_init_strstr
    ldrb    r3, [r7, r2]
    ldrb    ip, [r4, r2]
    cmp     r3, ip
    bne     .Ltw_right_fail_strstr
    add     r2, r2, #1
    b       .Ltw_right_strstr

.Ltw_right_fail_strstr:
    sub     r2, r2, r8
    add     r4, r4, r2
    add     r4, r4, #1
    mov     r1, #0
    b       .Ltw_loop_strstr

.Ltw_left_init_strstr:
    mov     r2, r8
.Ltw_left_strstr:
    cmp     r2, r1
    bls     .Ltw_match_strstr
    sub     r2, r2, #1
    ldrb    r3, [r7, r2]
    ldrb    ip, [r4, r2]
    cmp     r3, ip
    beq     .Ltw_left_strstr
    add     r4, r4, r9
    mov     r1, r10
    b       .Ltw_loop_strstr

.Ltw_match_strstr:
    mov     r0, r4
    pop     {r4 - r10, pc}

.Lmatch_strstr:
    mov     r0, lr
    pop     {r4 - r10, pc}

.Lnot_found_strstr:
    mov     r0, #0
    pop     {r4 - r10, pc}

.Lchr_strstr:
    tst     r0, #3
    beq     .Lchr_aligned_strstr
.Lchr_head_strstr:
    ldrb    r3, [r0], #1
    cmp     r3, r2
    beq     .Lchr_found_tiny_strstr
    cmp     r3, #0
    beq     .Lchr_not_found_tiny_strstr
    tst     r0, #3
    bne     .Lchr_head_strstr
.Lchr_aligned_strstr:
    push    {r4, r5, r6, lr}
    swar_consts r4, r5
    orr     r6, r2, r2, lsl #8
    orr     r6, r6, r6, lsl #16
    .p2align 3
.Lchr_loop4_strstr:
    ldr     r3, [r0], #4
    swar_nul ip, r3, r4, r5, 0
    eor     lr, r3, r6
    swar_nul r1, lr, r4, r5, 0
    orrs    lr, ip, r1
    beq     .Lchr_loop4_strstr

    rev     lr, lr
    clz     lr, lr
    lsr     r3, r3, lr
    tst     r3, #0xff
    moveq   r0, #0
    subne   r0, r0, #4
    addne   r0, r0, lr, lsr #3
    pop     {r4, r5, r6, pc}

.Lchr_found_tiny_strstr:
    sub     r0, r0, #1
    bx      lr
.Lchr_not_found_tiny_strstr:
    mov     r0, #0
    bx      lr
