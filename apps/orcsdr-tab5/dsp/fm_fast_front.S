// Four periods of the FM front end at a time with the P4 vector unit (see
// fm_fast.hpp, Front). Each output is the 19-pair triangle (1..10..1) over
// interleaved CU8, less 12800. The table holds the weights for the four places a
// window can start in a vector: the body reads it in order.
//
// void orcsdr_fm_front_simd(const uint8_t* start, size_t groups,
//                           float* out_i, float* out_q);
// start is 16-byte aligned and on a period boundary; the 32 bytes before it
// must be readable. A group is 80 bytes in, four I and four Q out.

#if defined(__riscv)
    .section .rodata.orcsdr_fm_front, "a"
    .align  4
orcsdr_fm_front_taps:
    .byte 0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,0
    .byte 2,0,3,0,4,0,5,0,6,0,7,0,8,0,9,0
    .byte 10,0,9,0,8,0,7,0,6,0,5,0,4,0,3,0
    .byte 2,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0
    .byte 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1
    .byte 0,2,0,3,0,4,0,5,0,6,0,7,0,8,0,9
    .byte 0,10,0,9,0,8,0,7,0,6,0,5,0,4,0,3
    .byte 0,2,0,1,0,0,0,0,0,0,0,0,0,0,0,0
    .byte 0,0,1,0,2,0,3,0,4,0,5,0,6,0,7,0
    .byte 8,0,9,0,10,0,9,0,8,0,7,0,6,0,5,0
    .byte 4,0,3,0,2,0,1,0,0,0,0,0,0,0,0,0
    .byte 0,0,0,1,0,2,0,3,0,4,0,5,0,6,0,7
    .byte 0,8,0,9,0,10,0,9,0,8,0,7,0,6,0,5
    .byte 0,4,0,3,0,2,0,1,0,0,0,0,0,0,0,0
    .byte 0,0,0,0,0,0,1,0,2,0,3,0,4,0,5,0
    .byte 6,0,7,0,8,0,9,0,10,0,9,0,8,0,7,0
    .byte 6,0,5,0,4,0,3,0,2,0,1,0,0,0,0,0
    .byte 0,0,0,0,0,0,0,1,0,2,0,3,0,4,0,5
    .byte 0,6,0,7,0,8,0,9,0,10,0,9,0,8,0,7
    .byte 0,6,0,5,0,4,0,3,0,2,0,1,0,0,0,0
    .byte 0,0,0,0,0,0,0,0,0,0,1,0,2,0,3,0
    .byte 4,0,5,0,6,0,7,0,8,0,9,0,10,0,9,0
    .byte 8,0,7,0,6,0,5,0,4,0,3,0,2,0,1,0
    .byte 0,0,0,0,0,0,0,0,0,0,0,1,0,2,0,3
    .byte 0,4,0,5,0,6,0,7,0,8,0,9,0,10,0,9
    .byte 0,8,0,7,0,6,0,5,0,4,0,3,0,2,0,1

    .section .text.orcsdr_fm_front, "ax"
    .align  4
    .global orcsdr_fm_front_simd
    .type   orcsdr_fm_front_simd, @function
orcsdr_fm_front_simd:
    beqz    a1, 2f
    li      t5, 12800
    addi    a4, a0, -32
    esp.movx.r.cfg t3
    ori     t3, t3, 2
    esp.movx.w.cfg t3
    esp.vld.128.ip q0,a4,16
    esp.vld.128.ip q1,a4,16
1:
    la      t6, orcsdr_fm_front_taps
    esp.vld.128.ip q2,a0,16
    esp.vld.128.ip q3,a0,16
    esp.vld.128.ip q4,a0,16
    esp.vld.128.ip q5,a0,16
    esp.vld.128.ip q6,a0,16
    esp.zero.xacc
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q0,q7
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q1,q7
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q2,q7
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q3,q7
    esp.movx.r.xacc.l t3
    esp.zero.xacc
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q0,q7
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q1,q7
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q2,q7
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q3,q7
    esp.movx.r.xacc.l t4
    sub     t3,t3,t5
    sub     t4,t4,t5
    fcvt.s.w ft0,t3
    fcvt.s.w ft1,t4
    fsw     ft0,0(a2)
    fsw     ft1,0(a3)
    esp.zero.xacc
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q2,q7
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q3,q7
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q4,q7
    esp.movx.r.xacc.l t3
    esp.zero.xacc
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q2,q7
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q3,q7
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q4,q7
    esp.movx.r.xacc.l t4
    sub     t3,t3,t5
    sub     t4,t4,t5
    fcvt.s.w ft0,t3
    fcvt.s.w ft1,t4
    fsw     ft0,4(a2)
    fsw     ft1,4(a3)
    esp.zero.xacc
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q3,q7
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q4,q7
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q5,q7
    esp.movx.r.xacc.l t3
    esp.zero.xacc
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q3,q7
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q4,q7
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q5,q7
    esp.movx.r.xacc.l t4
    sub     t3,t3,t5
    sub     t4,t4,t5
    fcvt.s.w ft0,t3
    fcvt.s.w ft1,t4
    fsw     ft0,8(a2)
    fsw     ft1,8(a3)
    esp.zero.xacc
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q4,q7
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q5,q7
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q6,q7
    esp.movx.r.xacc.l t3
    esp.zero.xacc
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q4,q7
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q5,q7
    esp.vld.128.ip q7,t6,16
    esp.vmulas.u8.xacc q6,q7
    esp.movx.r.xacc.l t4
    sub     t3,t3,t5
    sub     t4,t4,t5
    fcvt.s.w ft0,t3
    fcvt.s.w ft1,t4
    fsw     ft0,12(a2)
    fsw     ft1,12(a3)
    esp.orq q0,q5,q5
    esp.orq q1,q6,q6
    addi    a2, a2, 16
    addi    a3, a3, 16
    addi    a1, a1, -1
    bnez    a1, 1b
2:
    ret
    .size   orcsdr_fm_front_simd, .-orcsdr_fm_front_simd
#endif
