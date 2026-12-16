#pragma once
// Low-cost broadcast FM demodulator for 2.4 MS/s CU8 -> 240 kS/s MPX ->
// 48 kHz audio. Pure code, no platform headers: tests/fm_fast_tests.cpp runs
// it on the host against the per-sample float chain it replaces.
//
// Where the cost went in the old chain, and what replaces it:
//  - Front end: two float one-poles plus a boxcar on every one of 2.4 M
//    samples/s. Now a second-order CIC (19-tap triangle) on integers, two
//    samples per 32-bit word, I and Q as two 16-bit lanes. At the default
//    260 kHz filter width it droops about like the old pair at +-100 kHz and
//    rejects the adjacent channel (200 kHz) about 9 dB better.
//  - Stereo pilot and L-R decoding only ever drives the meters and the lock
//    flag, so it runs on a short burst at the start of each block.
//  - RDS: the mixer output is decimated to 24 kS/s before the low-pass
//    filters instead of filtering every MPX sample.
//  - The mono audio path is the same arithmetic as before.
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>

#if defined(__riscv)
extern "C" void orcsdr_fm_front_periods(const uint32_t* in,size_t periods,float* out_i,float* out_q,int32_t carry[2]);
#endif

namespace orcsdr::fm_fast {

constexpr int kDecim=10;
constexpr size_t kMaxIqOut=1700;      // 16384 complex samples / 10, plus carry
constexpr int kStereoWarmup=96,kStereoBurst=288;
constexpr int kRdsEnvSkip=32,kRdsEnvBurst=256;

inline float phase_of(float cross,float dot){
    constexpr float kQuarterPi=0.78539816339f,kThreeQuarterPi=2.35619449019f;
    const float magnitude=std::fabs(cross)+1e-10f;
    const float angle=dot>=0
        ?kQuarterPi-kQuarterPi*((dot-magnitude)/(dot+magnitude))
        :kThreeQuarterPi-kQuarterPi*((dot+magnitude)/(magnitude-dot));
    return cross<0?-angle:angle;
}

// ---- front end --------------------------------------------------------------
// A period is five words (ten I/Q pairs). The triangle over two periods is
// built from one weighted sum A = sum (10-n) x[n] and one plain sum S per
// period: this output = carry + A, next carry = 10 S - A. Total gain 100.
// A needs no multiplies: it is a sum of running sums. Even and odd pairs ride
// in the two 16-bit lanes of a word, so with lanes T = sum of sums and S,
// A = 2 (T even + T odd) - S odd.
struct Front {
    uint32_t sum_i=0,sum_q=0,sums_i=0,sums_q=0;   // partial period
    int32_t carry_i=0,carry_q=0;
    int phase=0;

    void reset(){*this=Front{};}

    // bytes must be a multiple of 4. clipped receives an estimate of the
    // number of I/Q pairs with a rail value, from one word in five.
    size_t run(const uint8_t* iq,size_t bytes,float* out_i,float* out_q,uint32_t& clipped){
        size_t n=0,word=0;
        const size_t words=bytes/4;
        const uint32_t* const in=reinterpret_cast<const uint32_t*>(__builtin_assume_aligned(iq,4));
        uint32_t si=sum_i,sq=sum_q,ti=sums_i,tq=sums_q,clip=0;
        int32_t ci=carry_i,cq=carry_q;
        int at=phase;
        auto rails=[&](uint32_t w){
            const uint32_t i0=w&0xffu,q0=(w>>8)&0xffu,i1=(w>>16)&0xffu,q1=w>>24;
            clip+=unsigned((i0-1u>253u)|(q0-1u>253u))+unsigned((i1-1u>253u)|(q1-1u>253u));
        };
        auto step=[&](uint32_t w){
            si+=w&0x00ff00ffu;sq+=(w>>8)&0x00ff00ffu;
            ti+=si;tq+=sq;
        };
        auto finish=[&]{
            const int32_t oi=int32_t(si>>16),oq=int32_t(sq>>16);
            const int32_t plain_i=int32_t(si&0xffffu)+oi,plain_q=int32_t(sq&0xffffu)+oq;
            const int32_t ai=2*int32_t((ti&0xffffu)+(ti>>16))-oi,aq=2*int32_t((tq&0xffffu)+(tq>>16))-oq;
            out_i[n]=float(ci+ai-128*100);
            out_q[n]=float(cq+aq-128*100);
            ++n;
            ci=10*plain_i-ai;cq=10*plain_q-aq;
            si=sq=ti=tq=0;
        };
        while(word<words && at!=0){
            step(in[word]);++word;
            if(++at==5){at=0;finish();}
        }
#if defined(__riscv)
        if(word+5<=words){
            const size_t periods=(words-word)/5;
            for(size_t k=0;k<periods;++k)rails(in[word+5*k]);
            int32_t carry[2]={ci,cq};
            orcsdr_fm_front_periods(in+word,periods,out_i+n,out_q+n,carry);
            ci=carry[0];cq=carry[1];n+=periods;word+=5*periods;
        }
#endif
        while(word+5<=words){
            rails(in[word]);
            for(int k=0;k<5;++k)step(in[word+k]);
            finish();
            word+=5;
        }
        while(word<words){step(in[word]);++word;++at;}
        sum_i=si;sum_q=sq;sums_i=ti;sums_q=tq;carry_i=ci;carry_q=cq;phase=at;
        clipped=clip*5u;
        return n;
    }
};

// ---- discriminator, mono audio, stereo meters -------------------------------
struct Coefficients {
    float audio_lpf_k,deemph_k;
    float pilot_cos,pilot_r2,sub_cos,sub_r2;
    float env_k,lock_on,lock_off;
};

struct Demod {
    float previous_i=0,previous_q=0;bool have_previous=false;
    float channel_filter=0,audio_sum=0,deemphasis=0,dc=0;
    int audio_phase=0;
    float pilot_y1=0,pilot_y2=0,sub_y1=0,sub_y2=0,pilot_env=0;bool stereo_locked=false;
    float diff_deemphasis=0;

    void reset(){*this=Demod{};}

    // MPX out, one value per front-end sample after the first ever.
    size_t discriminate(const float* i,const float* q,size_t n,float* mpx){
        size_t k=0,out=0;
        float pi=previous_i,pq=previous_q;
        if(!have_previous && n){pi=i[0];pq=q[0];have_previous=true;k=1;}
        for(;k<n;++k){
            const float ci=i[k],cq=q[k];
            mpx[out++]=phase_of(pi*cq-pq*ci,pi*ci+pq*cq);
            pi=ci;pq=cq;
        }
        previous_i=pi;previous_q=pq;
        return out;
    }

    // Mono audio before AGC, one value per five MPX samples.
    size_t audio(const float* mpx,size_t n,const Coefficients& c,float* out){
        float f=channel_filter,sum=audio_sum,d=deemphasis,blocker=dc;
        int phase=audio_phase;size_t count=0;
        for(size_t k=0;k<n;++k){
            f+=c.audio_lpf_k*(mpx[k]-f);
            sum+=f;
            if(++phase<5)continue;
            d+=c.deemph_k*(sum*0.2f-d);
            blocker+=0.0008f*(d-blocker);
            out[count++]=d-blocker;
            sum=0;phase=0;
        }
        channel_filter=f;audio_sum=sum;deemphasis=d;dc=blocker;audio_phase=phase;
        return count;
    }

    // Pilot, 38 kHz carrier and L-R over the burst at the start of a block.
    // Returns the number of difference samples (for L/R = mono +- diff at the
    // audio outputs after the warm-up); first is the matching audio index.
    // Call before audio() so the audio phase still refers to mpx[0].
    size_t stereo(const float* mpx,size_t n,const Coefficients& c,float* diff,size_t& first){
        const size_t end=n<size_t(kStereoBurst)?n:size_t(kStereoBurst);
        float py1=pilot_y1,py2=pilot_y2,sy1=sub_y1,sy2=sub_y2,env=pilot_env;
        float f=0,sum=0,d=diff_deemphasis;
        int phase=audio_phase;size_t audio_index=0,count=0;first=0;
        // The pilot level only updates inside the burst; scale its step so it
        // still settles in the same wall-clock time.
        const float env_k=end>size_t(kStereoWarmup)?c.env_k*float(n)/float(end-kStereoWarmup):0.0f;
        for(size_t k=0;k<end;++k){
            const float x=mpx[k];
            const float p0=x+c.pilot_cos*py1-c.pilot_r2*py2;py2=py1;py1=p0;
            const bool settled=k>=size_t(kStereoWarmup);
            if(settled){
                env+=env_k*(std::fabs(p0)-env);
                if(stereo_locked){if(env<c.lock_off)stereo_locked=false;}
                else if(env>c.lock_on)stereo_locked=true;
            }
            const float s0=p0*p0+c.sub_cos*sy1-c.sub_r2*sy2;sy2=sy1;sy1=s0;
            const float value=stereo_locked?2.0f*x*(s0/(0.5f*env*env+1.0e-6f)):0.0f;
            f+=c.audio_lpf_k*(value-f);
            sum+=f;
            if(++phase<5)continue;
            phase=0;
            if(settled){
                if(!count){first=audio_index;d=sum*0.2f;}
                d+=c.deemph_k*(sum*0.2f-d);
                diff[count++]=d;
            }
            sum=0;++audio_index;
        }
        // The resonators restart from where the burst ends; their ring-down
        // is inside the warm-up of the next block.
        pilot_y1=py1;pilot_y2=py2;sub_y1=sy1;sub_y2=sy2;pilot_env=env;diff_deemphasis=d;
        return count;
    }
};

// ---- RDS mixer --------------------------------------------------------------
// Mix MPX with the 57 kHz oscillator, decimate by 10 with the same triangle
// as the front end, then two one-poles at 24 kS/s. dump(i,q) runs at 24 kS/s
// and may change omega (the caller's Costas loop).
struct Nco {
    float i,q,inc_cos,inc_sin,omega;
    int recalc;
};
struct RdsMix {
    float sum_i=0,sum_q=0,a_i=0,a_q=0,carry_i=0,carry_q=0;
    float i1=0,q1=0,i2=0,q2=0;
    int phase=0;
    void reset(){*this=RdsMix{};}
    template<class Dump>
    void run(const float* mpx,size_t n,Nco& nco,int recalc_every,Dump&& dump){
        constexpr float kLpf=0.648f;   // about 4 kHz at 24 kS/s
        float ni=nco.i,nq=nco.q;
        for(size_t k=0;k<n;++k){
            const float t=ni*nco.inc_cos-nq*nco.inc_sin;
            nq=ni*nco.inc_sin+nq*nco.inc_cos;ni=t;
            if(++nco.recalc>=recalc_every){
                nco.recalc=0;
                const float magnitude=std::sqrt(ni*ni+nq*nq)+1.0e-9f;
                ni/=magnitude;nq/=magnitude;
                nco.inc_cos=std::cos(nco.omega);nco.inc_sin=std::sin(nco.omega);
            }
            const float xi=mpx[k]*ni,xq=mpx[k]*nq;
            const float weight=float(kDecim-phase);
            sum_i+=xi;sum_q+=xq;a_i+=weight*xi;a_q+=weight*xq;
            if(++phase<kDecim)continue;
            phase=0;
            const float vi=(carry_i+a_i)*0.01f,vq=(carry_q+a_q)*0.01f;
            carry_i=10.0f*sum_i-a_i;carry_q=10.0f*sum_q-a_q;
            sum_i=sum_q=a_i=a_q=0;
            i1+=kLpf*(vi-i1);q1+=kLpf*(vq-q1);
            i2+=kLpf*(i1-i2);q2+=kLpf*(q1-q2);
            dump(i2,q2);
        }
        nco.i=ni;nco.q=nq;
    }
};

// 57 kHz carrier level for the RDS indicator, on a burst per block.
struct RdsLevel {
    float y1=0,y2=0;
    void reset(){y1=y2=0;}
    void run(const float* mpx,size_t n,float two_r_cos,float r2,float env_k,float& env){
        const size_t end=n<size_t(kRdsEnvBurst)?n:size_t(kRdsEnvBurst);
        float a=y1,b=y2,e=env;
        const float step=end>size_t(kRdsEnvSkip)?env_k*float(n)/float(end-kRdsEnvSkip):0.0f;
        for(size_t k=0;k<end;++k){
            const float y=mpx[k]+two_r_cos*a-r2*b;b=a;a=y;
            if(k>=size_t(kRdsEnvSkip))e+=step*(std::fabs(y)-e);
        }
        y1=a;y2=b;env=e;
    }
};

struct State {
    Front front;Demod demod;RdsMix mix;RdsLevel level;
};
// Cleared by RTL_DSP FM FAST 0 to compare against the per-sample chain.
inline std::atomic<bool> enabled{true};

}
