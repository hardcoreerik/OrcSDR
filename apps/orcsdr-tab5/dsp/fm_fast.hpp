#pragma once
// Low-cost broadcast FM demodulator for 2.4 MS/s CU8 -> 240 kS/s MPX ->
// 48 kHz audio. Pure code, no platform headers: tests/fm_fast_tests.cpp runs
// it on the host against the per-sample float chain it replaces.
//
// Where the cost went in the old chain, and what replaces it:
//  - Front end: two float one-poles plus a boxcar on every one of 2.4 M
//    samples/s. Now a second-order CIC (19-tap triangle) on integers, on the
//    P4 vector unit (fm_fast_front.S). At the default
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
#include <cstring>

#if defined(__riscv)
extern "C" void orcsdr_fm_front_simd(const uint8_t* start,size_t groups,float* out_i,float* out_q);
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

// ---- output levelling -------------------------------------------------------
// The receiver's AGC, soft limiter, fade-in and smoothing, a block at a time
// with the state in registers. Same arithmetic as shape_audio_sample().
inline int32_t round_away(float x){
#if defined(__riscv)
    int32_t r;asm("fcvt.w.s %0,%1,rmm":"=r"(r):"f"(x));return r;
#else
    return int32_t(std::lround(x));
#endif
}
struct Shaper {
    float gain,level,last_out;
    uint32_t fade_in;
    void run(const float* in,size_t n,float scale,int16_t* out){
        float g=gain,l=level,last=last_out;
        uint32_t fade=fade_in;
        for(size_t k=0;k<n;++k){
            float x=in[k]*scale*g;
            l=0.995f*l+0.005f*std::fabs(x);
            if(l>350.0f){
                g=0.98f*g+96.0f/l;
                if(g<0.15f)g=0.15f;
                if(g>2.8f)g=2.8f;
            }
            const float u=x*(1.0f/12000.0f),uu=u*u;
            if(uu<9.0f)x=12000.0f*u*(27.0f+uu)/(27.0f+9.0f*uu);
            else x=x<0.0f?-12000.0f:12000.0f;
            if(fade<192){x*=float(fade)*(1.0f/192.0f);++fade;}
            x=0.90f*x+0.10f*last;
            last=x;
            int32_t s=round_away(x);
            if(s<-15000)s=-15000;
            if(s>15000)s=15000;
            out[k]=int16_t(s);
        }
        gain=g;level=l;last_out=last;fade_in=fade;
    }
};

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
    // number of I/Q pairs with a rail value, from one word in twenty.
    size_t run(const uint8_t* iq,size_t bytes,float* out_i,float* out_q,uint32_t& clipped){
        size_t n=0,word=0;
        const size_t words=bytes/4;
        const uint32_t* const in=reinterpret_cast<const uint32_t*>(__builtin_assume_aligned(iq,4));
        uint32_t si=sum_i,sq=sum_q,ti=sums_i,tq=sums_q,clip=0;
        int32_t ci=carry_i,cq=carry_q;
        int at=phase;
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
        // Whole periods until one starts on a vector boundary with a vector
        // pair of history behind it, then four periods at a time.
        while(word+5<=words && (word<8 || (reinterpret_cast<uintptr_t>(in+word)&15u))){
            for(int k=0;k<5;++k)step(in[word+k]);
            finish();
            word+=5;
        }
        if(word+20<=words){
            const size_t groups=(words-word)/20;
            orcsdr_fm_front_simd(iq+4*word,groups,out_i+n,out_q+n);
            n+=4*groups;word+=20*groups;
            // The carry for what follows comes from the last period alone.
            for(int k=0;k<5;++k)step(in[word-5+k]);
            const int32_t oi=int32_t(si>>16),oq=int32_t(sq>>16);
            ci=10*(int32_t(si&0xffffu)+oi)-(2*int32_t((ti&0xffffu)+(ti>>16))-oi);
            cq=10*(int32_t(sq&0xffffu)+oq)-(2*int32_t((tq&0xffffu)+(tq>>16))-oq);
            si=sq=ti=tq=0;
        }
#endif
        while(word+5<=words){
            for(int k=0;k<5;++k)step(in[word+k]);
            finish();
            word+=5;
        }
        while(word<words){step(in[word]);++word;++at;}
        sum_i=si;sum_q=sq;sums_i=ti;sums_q=tq;carry_i=ci;carry_q=cq;phase=at;
        // A rail byte is 00 or FF: one word in twenty stands for the block.
        for(size_t k=0;k<words;k+=20){
            const uint32_t w=in[k];
            const uint32_t i0=w&0xffu,q0=(w>>8)&0xffu,i1=(w>>16)&0xffu,q1=w>>24;
            clip+=unsigned((i0-1u>253u)|(q0-1u>253u))+unsigned((i1-1u>253u)|(q1-1u>253u));
        }
        clipped=clip*20u;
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
        // Four at a time: the samples are independent, so their operations
        // overlap instead of each waiting for the one before.
        for(;k+4<=n;k+=4,out+=4){
            const float i0=i[k],i1=i[k+1],i2=i[k+2],i3=i[k+3];
            const float q0=q[k],q1=q[k+1],q2=q[k+2],q3=q[k+3];
            const float c0=pi*q0-pq*i0,c1=i0*q1-q0*i1,c2=i1*q2-q1*i2,c3=i2*q3-q2*i3;
            const float d0=pi*i0+pq*q0,d1=i0*i1+q0*q1,d2=i1*i2+q1*q2,d3=i2*i3+q2*q3;
            mpx[out]=phase_of(c0,d0);mpx[out+1]=phase_of(c1,d1);
            mpx[out+2]=phase_of(c2,d2);mpx[out+3]=phase_of(c3,d3);
            pi=i3;pq=q3;
        }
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
        auto one=[&](float x){
            f+=c.audio_lpf_k*(x-f);
            sum+=f;
            if(++phase<5)return;
            phase=0;
            d+=c.deemph_k*(sum*0.2f-d);
            blocker+=0.0008f*(d-blocker);
            out[count++]=d-blocker;
            sum=0;
        };
        size_t k=0;
        while(k<n && phase!=0)one(mpx[k++]);
        // Five samples of the one-pole and their sum, written out: with
        // r = 1-k, the filter ends at r^5 f + sum k r^(4-j) x[j] and the five
        // outputs add up to the same kind of dot product, so nothing waits on
        // the sample before.
        float end_x[5],sum_x[5],r_power=1,sum_f=0,prefix=0;
        const float r=1.0f-c.audio_lpf_k;
        for(int j=4;j>=0;--j){
            end_x[j]=c.audio_lpf_k*r_power;
            prefix+=r_power;
            sum_x[j]=c.audio_lpf_k*prefix;
            r_power*=r;
            sum_f+=r_power;
        }
        const float end_f=r_power;
        for(;k+5<=n;k+=5){
            const float x0=mpx[k],x1=mpx[k+1],x2=mpx[k+2],x3=mpx[k+3],x4=mpx[k+4];
            const float total=sum_f*f+((sum_x[0]*x0+sum_x[1]*x1)+(sum_x[2]*x2+sum_x[3]*x3))+sum_x[4]*x4;
            f=end_f*f+((end_x[0]*x0+end_x[1]*x1)+(end_x[2]*x2+end_x[3]*x3))+end_x[4]*x4;
            d+=c.deemph_k*(total*0.2f-d);
            blocker+=0.0008f*(d-blocker);
            out[count++]=d-blocker;
        }
        while(k<n)one(mpx[k++]);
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
// 57 kHz at 240 kS/s is exactly 19/80 of a turn per sample, so the nominal
// oscillator is an 80-entry table. The MPX is mixed with the table, decimated
// by 10 with the same triangle as the front end, and only then rotated by the
// phase the caller's Costas loop has added (omega - nominal, a few hertz),
// followed by two one-poles at 24 kS/s. dump(i,q) may change nco.omega.
struct Nco {
    float omega,nominal;
};
struct RdsTable {
    float c[80],s[80];
    RdsTable(){
        for(int k=0;k<80;++k){
            const float turn=6.283185307f*float((19*k)%80)/80.0f;
            c[k]=std::cos(turn);s[k]=std::sin(turn);
        }
    }
};
struct RdsMix {
    float sum_i=0,sum_q=0,a_i=0,a_q=0,carry_i=0,carry_q=0;
    float i1=0,q1=0,i2=0,q2=0;
    float rot_i=1,rot_q=0;
    int phase=0,index=0,recalc=0;
    void reset(){*this=RdsMix{};}
    template<class Dump>
    void run(const float* mpx,size_t n,Nco& nco,int recalc_every,Dump&& dump){
        static const RdsTable table;
        constexpr float kLpf=0.648f;   // about 4 kHz at 24 kS/s
        float si=sum_i,sq=sum_q,ai=a_i,aq=a_q;
        int at=phase,t=index;
        auto output=[&]{
            // weighted = sum over n of (10-n) x[n] = sum of running sums.
            const float vi=(carry_i+ai)*0.01f,vq=(carry_q+aq)*0.01f;
            carry_i=10.0f*si-ai;carry_q=10.0f*sq-aq;
            si=sq=ai=aq=0;
            // Residual rotation: one step per output is ten input samples.
            const float step=(nco.omega-nco.nominal)*float(kDecim);
            const float ci=1.0f-0.5f*step*step,cq=step;
            const float ri=rot_i*ci-rot_q*cq,rq=rot_i*cq+rot_q*ci;
            rot_i=ri;rot_q=rq;
            if(++recalc>=recalc_every){
                recalc=0;
                const float unit=1.0f/(std::sqrt(rot_i*rot_i+rot_q*rot_q)+1.0e-9f);
                rot_i*=unit;rot_q*=unit;
            }
            const float yi=vi*rot_i-vq*rot_q,yq=vi*rot_q+vq*rot_i;
            i1+=kLpf*(yi-i1);q1+=kLpf*(yq-q1);
            i2+=kLpf*(i1-i2);q2+=kLpf*(q1-q2);
            dump(i2,q2);
        };
        auto one=[&](float x){
            const float xi=x*table.c[t],xq=x*table.s[t];
            if(++t==80)t=0;
            // Weights 10..1: the sum of running sums.
            si+=xi;sq+=xq;ai+=si;aq+=sq;
            if(++at<kDecim)return;
            at=0;
            output();
        };
        size_t k=0;
        while(k<n && at!=0)one(mpx[k++]);
        // Whole periods: two interleaved halves, so no add waits on the last.
        for(;k+kDecim<=n;k+=kDecim){
            const float* x=mpx+k;
            const float* c=table.c+t;
            const float* sn=table.s+t;
            float pi0=0,pq0=0,wi0=0,wq0=0,pi1=0,pq1=0,wi1=0,wq1=0;
#pragma GCC unroll 5
            for(int j=0;j<kDecim;j+=2){
                const float i0=x[j]*c[j],q0=x[j]*sn[j],i1=x[j+1]*c[j+1],q1=x[j+1]*sn[j+1];
                pi0+=i0;pq0+=q0;pi1+=i1;pq1+=q1;
                wi0+=float(kDecim-j)*i0;wq0+=float(kDecim-j)*q0;
                wi1+=float(kDecim-1-j)*i1;wq1+=float(kDecim-1-j)*q1;
            }
            si=pi0+pi1;sq=pq0+pq1;ai=wi0+wi1;aq=wq0+wq1;
            t+=kDecim;if(t==80)t=0;
            output();
        }
        while(k<n)one(mpx[k++]);
        sum_i=si;sum_q=sq;a_i=ai;a_q=aq;phase=at;index=t;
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

// Largest value of the last eight blocks. Eight stereo bursts cover about as
// many samples as one whole block, so the meters peak as they did.
struct PeakHold {
    float recent[8]={};
    unsigned at=0;
    float push(float value){
        recent[at++&7u]=value;
        float top=0;
        for(float v:recent)top=v>top?v:top;
        return top;
    }
};

struct State {
    Front front;Demod demod;RdsMix mix;RdsLevel level;PeakHold left,right;
};
// Cleared by RTL_DSP FM FAST 0 to compare against the per-sample chain.
inline std::atomic<bool> enabled{true};

}
