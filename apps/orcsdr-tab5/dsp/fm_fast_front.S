// Whole periods of the FM front end (see fm_fast.hpp, Front): five words in,
// one I and one Q out. Same arithmetic as the C++ loop, scheduled by hand.
//
// void orcsdr_fm_front_periods(const uint32_t* in, size_t periods,
//                              float* out_i, float* out_q, int32_t carry[2]);

#if defined(__riscv)
// One word: add both I/Q pairs to the running sums (t0, t1: two 16-bit
// lanes, even and odd pairs), then add those to the sums of sums (t2, t3).
.macro STEP w
    and     t4, \w, s0
    srli    t5, \w, 8
    and     t5, t5, s0
    add     t0, t0, t4
    add     t1, t1, t5
    add     t2, t2, t0
    add     t3, t3, t1
.endm

    .section .text.orcsdr_fm_front, "ax"
    .align  4
    .global orcsdr_fm_front_periods
    .type   orcsdr_fm_front_periods, @function
orcsdr_fm_front_periods:
    beqz    a1, 2f
    addi    sp, sp, -48
    sw      s0, 0(sp)
    sw      s1, 4(sp)
    sw      s2, 8(sp)
    sw      s3, 12(sp)
    sw      s4, 16(sp)
    sw      s5, 20(sp)
    sw      s6, 24(sp)
    sw      s7, 28(sp)
    sw      s8, 32(sp)
    sw      s9, 36(sp)
    sw      s10, 40(sp)
    li      s0, 0x00ff00ff
    lw      a5, 0(a4)               // carry I
    lw      a6, 4(a4)               // carry Q
1:
    lw      s6, 0(a0)
    lw      s7, 4(a0)
    lw      s8, 8(a0)
    lw      s9, 12(a0)
    lw      s10, 16(a0)
    li      t0, 0
    li      t1, 0
    li      t2, 0
    li      t3, 0
    STEP    s6
    STEP    s7
    STEP    s8
    STEP    s9
    STEP    s10
    // weighted = 2 (even + odd sums of sums) - odd sum; plain = even + odd.
    srli    t4, t2, 16
    slli    t2, t2, 16
    srli    t2, t2, 16
    add     t2, t2, t4
    slli    t2, t2, 1
    srli    t4, t0, 16
    sub     t2, t2, t4
    slli    t0, t0, 16
    srli    t0, t0, 16
    add     t0, t0, t4
    srli    t5, t3, 16
    slli    t3, t3, 16
    srli    t3, t3, 16
    add     t3, t3, t5
    slli    t3, t3, 1
    srli    t5, t1, 16
    sub     t3, t3, t5
    slli    t1, t1, 16
    srli    t1, t1, 16
    add     t1, t1, t5
    // out = carry + weighted - 12800; next carry = 10 sum - weighted
    li      t6, -12800
    add     t4, a5, t2
    add     t5, a6, t3
    add     t4, t4, t6
    add     t5, t5, t6
    slli    a5, t0, 3
    slli    t0, t0, 1
    fcvt.s.w ft0, t4
    slli    a6, t1, 3
    slli    t1, t1, 1
    fcvt.s.w ft1, t5
    add     a5, a5, t0
    add     a6, a6, t1
    fsw     ft0, 0(a2)
    fsw     ft1, 0(a3)
    sub     a5, a5, t2
    sub     a6, a6, t3
    addi    a0, a0, 20
    addi    a2, a2, 4
    addi    a3, a3, 4
    addi    a1, a1, -1
    bnez    a1, 1b
    sw      a5, 0(a4)
    sw      a6, 4(a4)
    lw      s0, 0(sp)
    lw      s1, 4(sp)
    lw      s2, 8(sp)
    lw      s3, 12(sp)
    lw      s4, 16(sp)
    lw      s5, 20(sp)
    lw      s6, 24(sp)
    lw      s7, 28(sp)
    lw      s8, 32(sp)
    lw      s9, 36(sp)
    lw      s10, 40(sp)
    addi    sp, sp, 48
2:
    ret
    .size   orcsdr_fm_front_periods, .-orcsdr_fm_front_periods
#endif
