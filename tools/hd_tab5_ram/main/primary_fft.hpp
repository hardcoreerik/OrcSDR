#pragma once
#include <complex>
#include <cmath>

namespace primary_fft {
using Z = std::complex<float>;
constexpr int length = 2048;
struct Plan {
    Z roots[3*length/4];
    unsigned short reverse[length];

    void init() {
        for (int i=0; i<3*length/4; ++i)
            roots[i] = std::polar(1.f, float(-6.283185307179586*i/length));
        reverse[0] = 0;
        for (int i=1; i<length; ++i)
            reverse[i] = (reverse[i/2]>>1) | ((i&1)*(length/2));
    }

    // Finite CS16 input and unit rotations bound every intermediate.
    static inline Z mul(Z a, Z b) {
        return {a.real()*b.real()-a.imag()*b.imag(),
                a.real()*b.imag()+a.imag()*b.real()};
    }

    // Binary-reversed input. The middle two legs of each radix-4 group
    // therefore enter in the order 2,1. Finish in natural frequency order.
    void transform(Z* x) const {
        for (int i=0; i<length; i+=2) {
            const Z a=x[i], b=x[i+1];
            x[i]=a+b;
            x[i+1]=a-b;
        }
        for (int span=8; span<=length; span*=4) {
            const int q=span/4, stride=length/span;
            for (int base=0; base<length; base+=span) {
                for (int j=0, k=0; j<q; ++j, k+=stride) {
                    Z* p=x+base+j;
                    const Z a=p[0], b=mul(p[q],roots[2*k]);
                    const Z c=mul(p[2*q],roots[k]), d=mul(p[3*q],roots[3*k]);
                    const Z even=a+b, odd=a-b, sum=c+d, diff=c-d;
                    const Z rot(diff.imag(),-diff.real());
                    p[0]=even+sum;
                    p[q]=odd+rot;
                    p[2*q]=even-sum;
                    p[3*q]=odd-rot;
                }
            }
        }
    }
};
} // namespace primary_fft
