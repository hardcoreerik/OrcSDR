#pragma once
// 44.1 kHz -> 48 kHz stereo sample-rate conversion for HD audio.
//
// Polyphase windowed sinc: 160 phases (48000/44100 = 160/147), 48 taps per
// phase, Kaiser window. Passband to about 18 kHz, images and aliases above
// 22 kHz attenuated by roughly 70 dB. Replaces straight-line interpolation,
// which dulls the top octave and folds images back into the audio band.
// Output position t = k - delay + phase/160 input samples, where k is the
// newest input; the delay is fixed at half the filter length.
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <new>

namespace hd_audio {
class Resampler {
public:
    static constexpr int up=160, down=147, taps=48;

    explicit Resampler(float gain=1.f):gain(gain){reset();}

    void reset(){
        for(auto& channel:history)for(auto& v:channel)v=0;
        head=0;phase=0;
    }

    // Push one stereo input sample. emit(l,r) receives each output sample
    // and returns false to stop (for example when the ring is full).
    // False also when the 30 KB filter table could not be allocated.
    template<class Emit>
    bool push(int16_t left,int16_t right,Emit&& emit){
        const Table* coefficients=table();
        if(!coefficients)return false;
        head=(head+taps-1)%taps;
        history[0][head]=history[0][head+taps]=left;
        history[1][head]=history[1][head+taps]=right;
        while(phase<up){
            const float* h=coefficients->row[phase];
            const float* l=history[0]+head;
            const float* r=history[1]+head;
            // Four running sums per channel, so each multiply-add does not wait
            // for the previous one to leave the P4's FPU pipeline.
            float a0=0,a1=0,a2=0,a3=0,b0=0,b1=0,b2=0,b3=0;
            static_assert(taps%4==0,"unrolled by four");
            for(int j=0;j<taps;j+=4){
                a0+=h[j]*l[j];a1+=h[j+1]*l[j+1];a2+=h[j+2]*l[j+2];a3+=h[j+3]*l[j+3];
                b0+=h[j]*r[j];b1+=h[j+1]*r[j+1];b2+=h[j+2]*r[j+2];b3+=h[j+3]*r[j+3];
            }
            const float a=(a0+a1)+(a2+a3),b=(b0+b1)+(b2+b3);
            if(!emit(clip(a*gain),clip(b*gain)))return false;
            phase+=down;
        }
        phase-=up;
        return true;
    }

private:
    struct Table {
        float row[up][taps];
        Table(){
            constexpr double pi=3.14159265358979323846;
            constexpr double cutoff=20000.0/44100.0;   // cycles per input sample
            constexpr double beta=7.0;
            constexpr double half=taps/2.0;
            auto bessel=[](double x){
                double sum=1,term=1;
                for(int k=1;k<30;++k){term*=(x/(2*k))*(x/(2*k));sum+=term;}
                return sum;
            };
            const double norm=bessel(beta);
            for(int p=0;p<up;++p){
                double total=0;
                double row_d[taps];
                for(int j=0;j<taps;++j){
                    // History index j holds input k-j; output time is
                    // k-half+1-(up-p)/up, so the tap distance is below.
                    const double x=(half-1)-j+double(up-p)/up;
                    const double s=x==0?2*cutoff:std::sin(2*pi*cutoff*x)/(pi*x);
                    const double w=std::abs(x)>=half?0:bessel(beta*std::sqrt(1-(x/half)*(x/half)))/norm;
                    row_d[j]=s*w;total+=row_d[j];
                }
                // Unity gain at DC for every phase.
                for(int j=0;j<taps;++j)row[p][j]=float(row_d[j]/total);
            }
        }
    };
    // Heap, not static storage: on the Tab5 large heap blocks go to PSRAM,
    // while a 30 KB static would take scarce internal RAM.
    static const Table* table(){
        static const Table* t=[]{
            void* memory=std::malloc(sizeof(Table));
            return memory?new(memory) Table:static_cast<Table*>(nullptr);
        }();
        return t;
    }
    static int16_t clip(float v){
        v+=v<0?-.5f:.5f;
        return int16_t(v>32767.f?32767.f:v<-32768.f?-32768.f:v);
    }
    float history[2][2*taps];
    int head;
    int phase;
    float gain;
};
}
