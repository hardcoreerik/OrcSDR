#pragma once
#include <cstdint>

// P4-only experiment. Two XACC dot products share three extended IQ loads.
// Keep the register mapping local to this filter and verify it before use.
struct PieRate {
    alignas(16) int16_t weights[65][2][48];

    bool init(const int16_t (&table)[65][24]) {
        alignas(16) uint8_t order[16];
        alignas(16) int16_t lanes[16];
        for(int i=0;i<16;++i) order[i]=i;
        register uint8_t* src asm("a0")=order;
        register int16_t* dst asm("a1")=lanes;
        asm volatile(
            "esp.vldext.u8.ip q0,q1,%0,16\n"
            "esp.vst.128.ip q0,%1,16\n"
            "esp.vst.128.ip q1,%1,16\n"
            : "+&r"(src), "+&r"(dst) :: "memory");
        unsigned seen=0;
        for(int i:lanes){
            if(i<0 || i>=16) return false;
            seen|=1u<<i;
        }
        if(seen!=65535) return false;
        for(int p=0;p<=64;++p)
            for(int j=0;j<48;++j){
                const int k=16*(j/16)+lanes[j%16];
                weights[p][k%2][j]=table[p][k/2];
                weights[p][1-k%2][j]=0;
            }
        return true;
    }

    inline void dot(const uint8_t* src,int row,int& a,int& b) const {
        alignas(16) int64_t results[2];
        // P4 vector load/store operands must use the compact register bank.
        register int64_t* dst asm("a2")=results;
        register const uint8_t* input asm("a0")=src;
        register decltype(&weights[row][0][0]) w asm("a1")=weights[row][0];
        register unsigned saved asm("a3");
        register unsigned mode asm("a4");
#define HD_DOT \
            "esp.zero.xacc\n" \
            "esp.vld.128.ip q6,%1,16\n" \
            "esp.vmulas.s16.xacc.ld.ip q7,%1,16,q0,q6\n" \
            "esp.vmulas.s16.xacc.ld.ip q6,%1,16,q1,q7\n" \
            "esp.vmulas.s16.xacc.ld.ip q7,%1,16,q2,q6\n" \
            "esp.vmulas.s16.xacc.ld.ip q6,%1,16,q3,q7\n" \
            "esp.vmulas.s16.xacc.ld.ip q7,%1,16,q4,q6\n" \
            "esp.vmulas.s16.xacc q5,q7\n" \
            "esp.st.s.xacc.ip %2,8\n"
        asm volatile(
            "esp.movx.r.cfg %3\n"
            "ori %4,%3,2\n"
            "esp.movx.w.cfg %4\n"
            "esp.vldext.u8.ip q0,q1,%0,16\n"
            "esp.vldext.u8.ip q2,q3,%0,16\n"
            "esp.vldext.u8.ip q4,q5,%0,16\n"
            HD_DOT HD_DOT
            "esp.movx.w.cfg %3\n"
            : "+&r"(input), "+&r"(w), "+&r"(dst), "=&r"(saved), "=&r"(mode) :: "memory");
#undef HD_DOT
        a=int(results[0])-128*32768;
        b=int(results[1])-128*32768;
    }
};
