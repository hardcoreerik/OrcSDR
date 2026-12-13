// Standalone check against a double-precision direct DFT at every bin.
#include "main/primary_fft.hpp"
#include <cstdio>
#include <random>
int main() {
    using namespace primary_fft;
    Plan plan;
    plan.init();
    std::mt19937 rng(918);
    std::uniform_int_distribution<int> sample(-32768,32767);
    Z x[length], in[length];
    for (int trial=0; trial<4; ++trial) {
        for (int i=0; i<length; ++i) {
            Z z;
            if (trial==0) z=i==731 ? Z(32767,-32768) : Z();
            if (trial==1) z=Z(-32768,32767);
            if (trial==2) z=std::polar(32767.f,float(-6.283185307179586*546*i/length));
            if (trial==3) z=Z(sample(rng),sample(rng));
            in[i]=x[plan.reverse[i]]=z;
        }
        plan.transform(x);
        double energy=0, error=0;
        for (int k=0; k<length; ++k) {
            std::complex<double> ref{};
            for (int i=0; i<length; ++i)
                ref+=std::complex<double>(in[i])*std::polar(1.,-6.283185307179586*k*i/length);
            energy+=std::norm(ref);
            error+=std::norm(ref-std::complex<double>(x[k]));
        }
        std::printf("%d relative_rms=%.8g\n",trial,std::sqrt(error/energy));
        if (!(error < 1e-12*energy)) return 1;
    }
}
