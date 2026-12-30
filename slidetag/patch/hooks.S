    .syntax unified
    .cpu cortex-m4
    .thumb
    .section .text.hooks, "ax"

/* Command parser: r7 = interval, sp + 0x68 = command, sl = protocol state. */
    .global hook_parser
    .thumb_func
hook_parser:
    cmp     r7, #30
    bls     1f
    add     r0, sp, #0x68
    mov     r1, sl
    bl      check_interval
    cmp     r0, #1
    blt     2f
    beq     1f
    b.w     parser_settings_only
1:  b.w     parser_accept
2:  b.w     parser_reject

/* Mode change: r3 = interval, r0 and r1 stay. */
    .global hook_clamp
    .thumb_func
hook_clamp:
    tst     r3, #0x80
    bne     1f
    cmp     r3, #30
    it      hs
    movhs   r3, #30
1:  bx      lr

/* Timer: stock waits if it fires just before midnight, that is only right for days. */
    .global hook_near_midnight
    .thumb_func
hook_near_midnight:
    ldr     r1, =slideshow_interval
    ldrb    r1, [r1]
    tst     r1, #0x80
    beq.w   near_midnight
    movs    r0, #0
    bx      lr

/* Timer: r0 = interval stays, r1 = seconds until the next photo, r2 = log text. */
    .global hook_period
    .thumb_func
hook_period:
    ldr     r2, =text_rotate_trigger
    tst     r0, #0x80
    beq     1f
    and     r1, r0, #0x7f
    mov     r3, #900
    muls    r1, r3
    bx      lr
1:  ldr     r1, =86400
    muls    r1, r0
    bx      lr
    .pool
