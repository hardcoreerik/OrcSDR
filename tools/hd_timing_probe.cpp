// Host timing experiment, native CS16LE input. No station or frame decoder.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>

namespace {
using C = std::complex<float>;
using Clock = std::chrono::steady_clock;
constexpr double rate = 744187.5;
constexpr double pi = 3.141592653589793;
constexpr unsigned spacing = 2048, stride = 4, period = 2160 / stride;
constexpr unsigned lag = spacing / stride, guard = period - lag;
constexpr unsigned symbols = 32, span = period * symbols;
constexpr unsigned delay = 12;
struct Timing {
    std::array<C, 2*delay+1> history{};
    std::array<float, delay+1> coeff{};
    std::array<C, lag> delayed{};
    std::array<C, period> products{};
    unsigned index=0;
    float power=0;

    Timing() {
        // Independent symmetric bandpass for both digital sidebands.
        // Retain only one in four products. The filter is not an audio path.
        for (unsigned i=0; i<=delay; ++i) {
            const double a=2*pi*122000/rate, b=2*pi*204000/rate;
            const double ideal=i ? (std::sin(b*i)-std::sin(a*i))/(pi*i) : (b-a)/pi;
            coeff[i]=float(ideal*(.54+.46*std::cos(pi*i/delay)));
        }
    }

    void push(const std::int16_t* iq) {
        for (unsigned i=0; i<stride; ++i) {
            history[index]=C(iq[2*i],iq[2*i+1]);
            if (++index==history.size()) index=0;
        }
    }

    void collect(unsigned t) {
        unsigned a=index, b=index?index-1:history.size()-1;
        C filtered{};
        for (unsigned j=delay; j>0; --j) {
            filtered += coeff[j]*(history[a]+history[b]);
            if (++a==history.size()) a=0;
            b=b?b-1:history.size()-1;
        }
        filtered += coeff[0]*history[a];
        // Use the earlier sample's phase within the symbol as the bin.
        if (t>=lag) products[(t-lag)%period]+=filtered*std::conj(delayed[t%lag]);
        delayed[t%lag]=filtered;
        power+=std::norm(filtered);
    }

    struct Estimate { unsigned offset; float strength, prominence, residual; };

    Estimate estimate() {
        C mean{};
        for(auto z:products) mean+=z;
        mean/=float(period);
        C sum{}, best{};
        for(unsigned i=0;i<guard;i++) sum+=products[i]-mean;
        unsigned peak=0;
        float squares=0;
        for(unsigned i=0;i<period;++i){
            squares+=std::norm(sum);
            if(std::norm(sum)>std::norm(best)){peak=i;best=sum;}
            sum+=products[(i+guard)%period]-products[i];
        }
        const float strength=std::abs(best)*period/(power*guard+1.f);
        const float prominence=std::abs(best)/std::sqrt(squares/period+1.f);
        const float residual=std::arg(best)*rate/(2*pi*spacing);
        const unsigned offset=(peak*stride+stride-1+period*stride-delay)%(period*stride);
        power=0;
        products.fill({});
        return {offset,strength,prominence,residual};
    }
};
static_assert(sizeof(Timing)<10000);
}

#ifndef HD_TIMING_LIBRARY
int main() {
    static Timing timing;
    static std::array<std::int16_t,2*2160> input;
    unsigned blocks=0, groups=0;
    long long ns=0;
    while(auto bytes=std::fread(input.data(),1,sizeof(input),stdin)) {
        if(bytes%4) return 2;
        if(bytes!=sizeof(input)) break;
        const auto start=Clock::now();
        for(unsigned j=0;j<period;++j) {
            timing.push(input.data()+2*j*stride);
            timing.collect((blocks%symbols)*period+j);
        }
        ++blocks;
        if(blocks%symbols==0) {
            const auto s=timing.estimate();
            ++groups;
            ns+=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
            std::printf("timing %u %u %.5f %.5f %.4f\n",blocks*2160,s.offset,s.strength,s.prominence,s.residual);
        } else ns+=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
    }
    if(std::ferror(stdin)||!groups)return 3;
    std::printf("summary %u %zu %zu %lld\n",groups,sizeof(timing),sizeof(input),ns);
}
#endif
