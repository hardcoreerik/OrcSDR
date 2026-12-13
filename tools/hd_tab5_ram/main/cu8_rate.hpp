#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#ifdef HD_PIE_RATE
#include "pie_rate.hpp"
#endif

// One rational phase accumulator, shared by I and Q. Each call emits one
// native symbol. Keep the overlap and request only unseen tuner samples.
struct Cu8Rate {
    static constexpr int taps=24, phases=64, symbol=2160, den=11907;
    static constexpr int max_pairs=(symbol*40960+den-1)/den+taps;
    int16_t table[phases+1][taps];
    uint8_t input[max_pairs][2];
    int advance, phase, held, count, clips;
#ifdef HD_PIE_RATE
    PieRate pie;
    bool accelerated=false,stage_input=false;
    int failed_phase=-1,failed_offset=-1,error_i=0,error_q=0;
    void vector_dot(int index,int row,int& a,int& b) const {
        if(!stage_input || !(index&7)){
            pie.dot(input[index],row,a,b);
            return;
        }
        alignas(16) uint8_t aligned[2*taps];
        std::memcpy(aligned,input+index,sizeof(aligned));
        pie.dot(aligned,row,a,b);
    }
    bool check_pie(){
        unsigned seed=17;
        for(int p=0;p<=phases;++p){
            for(int i=0;i<32;++i) for(auto& v:input[i]){
                seed=1664525u*seed+1013904223u;
                v=seed>>24;
            }
            for(int offset=0;offset<8;++offset){
                int a,b;
                vector_dot(offset,p,a,b);
                for(int t=0;t<taps;++t){
                    a-=input[offset+t][0]*table[p][t];
                    b-=input[offset+t][1]*table[p][t];
                }
                if(a!=-128*32768 || b!=-128*32768){
                    failed_phase=p;failed_offset=offset;
                    error_i=a+128*32768;error_q=b+128*32768;
                    return false;
                }
            }
        }
        return true;
    }
#endif

    static double i0(double x) {
        double sum=1, term=1;
        for (int k=1; k<=14; ++k) {
            term*=x*x/(4*k*k);
            sum+=term;
        }
        return sum;
    }

    bool reset(int rate) {
        if (rate!=2560000 && rate!=2400000) return false;
        advance=rate==2560000 ? 40960 : 38400;
        phase=clips=0;
        held=taps/2-1;
        std::memset(input,128,sizeof(input));
        constexpr double pi=3.141592653589793;
        for (int p=0;p<=phases;++p) {
            double weights[taps], total=0;
            for (int j=0;j<taps;++j) {
                const double d=j-held-double(p)/phases;
                const double w=i0(5.0*std::sqrt(1-d*d/144.0));
                const double a=pi*d*den/advance;
                weights[j]=w*(a==0 ? 1 : std::sin(a)/a);
                total+=weights[j];
            }
            int sum=0;
            for (int j=0;j<taps;++j) {
                table[p][j]=std::lround(32768*weights[j]/total);
                sum+=table[p][j];
            }
            table[p][held]+=32768-sum;
        }
#ifdef HD_PIE_RATE
        stage_input=false;
        failed_phase=failed_offset=-1;
        error_i=error_q=0;
        accelerated=pie.init(table) && check_pie();
        if(!accelerated && failed_offset>0){
            stage_input=true;
            accelerated=check_pie();
        }
        std::memset(input,128,sizeof(input));
#endif
        return true;
    }

    int request() {
        count=(phase+(symbol-1)*advance)/den+taps;
        return count-held;
    }

    int16_t quantize(int value) {
        const int rounded=(value+64)>>7;
        clips+=rounded<-32768 || rounded>32767;
        return static_cast<int16_t>(std::clamp(rounded,-32768,32767));
    }

    void convert(int16_t (*out)[2]) {
        int index=0;
        for (int i=0;i<symbol;++i) {
            const int row=(phase*phases+den/2)/den;
            const auto* coeff=table[row];
            // Every row sums to 32768. Fold unsigned centering into the bias.
            int a=-128*32768, b=a;
#ifdef HD_PIE_RATE
            if(accelerated) vector_dot(index,row,a,b);
            else
#endif
            for (int t=0;t<taps;++t) {
                a+=input[index+t][0]*coeff[t];
                b+=input[index+t][1]*coeff[t];
            }
            out[i][0]=quantize(a);
            out[i][1]=quantize(b);
            phase+=advance;
            index+=3;
            phase-=3*den;
            if (phase>=den) {phase-=den;++index;}
        }
        held=count-index;
        std::memmove(input,input+index,2*held);
    }
};
