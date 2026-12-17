// New low-cost FM chain (dsp/fm_fast.hpp) against the per-sample float chain
// it replaces, on the same synthetic CU8 station.
#include "fm_fast.hpp"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <complex>
#include <cstdio>
#include <random>
#include <vector>

using namespace orcsdr::fm_fast;
static constexpr double kPi2=6.283185307179586;
static constexpr double kFs=2400000,kMpx=240000;
static const Coefficients kC{0.34f,0.2424f,1.688612f,0.923002f,1.003726f,0.849089f,0.00014f,0.016f,0.009f};

struct Scene { double cnr_db; double adjacent_db; double left_hz,right_hz; bool adjacent; };

static std::vector<int> rds_symbols(size_t count){
    std::mt19937 rng(5);std::vector<int> v(count);
    for(auto& x:v)x=(rng()&1)?1:-1;
    return v;
}
// RDS baseband at time t: biphase symbols at 1187.5 bit/s.
static double rds_wave(const std::vector<int>& bits,double t){
    const double pos=t*1187.5;const size_t n=size_t(pos);const double frac=pos-double(n);
    return bits[n%bits.size()]*std::sin(kPi2*frac);
}

static std::vector<uint8_t> station(const Scene& s,double seconds){
    const size_t n=size_t(seconds*kFs)/8192*8192;
    std::vector<uint8_t> iq(n*2);
    const auto bits=rds_symbols(4000);
    std::mt19937 rng(11);std::normal_distribution<double> noise(0,1);
    const double carrier=40.0;
    const double sigma=carrier*std::pow(10.0,-s.cnr_db/20)/std::sqrt(2.0);
    const double adjacent=carrier*std::pow(10.0,s.adjacent_db/20);
    double phase=0,other=1.0;
    for(size_t i=0;i<n;++i){
        const double t=i/kFs;
        const double l=s.left_hz>0?std::sin(kPi2*s.left_hz*t):0,r=s.right_hz>0?std::sin(kPi2*s.right_hz*t):0;
        const double pilot=std::sin(kPi2*19000*t);
        const double mpx=0.40*(l+r)/2+0.40*(l-r)/2*std::sin(kPi2*38000*t)+0.09*pilot
                         +0.045*rds_wave(bits,t)*std::sin(kPi2*57000*t);
        phase+=kPi2*75000*mpx/kFs;
        double re=carrier*std::cos(phase),im=carrier*std::sin(phase);
        if(s.adjacent){
            other+=kPi2*(200000+60000*std::sin(kPi2*3000*t))/kFs;
            re+=adjacent*std::cos(other);im+=adjacent*std::sin(other);
        }
        re+=sigma*noise(rng);im+=sigma*noise(rng);
        iq[2*i]=uint8_t(std::clamp(std::lround(re+128),0l,255l));
        iq[2*i+1]=uint8_t(std::clamp(std::lround(im+128),0l,255l));
    }
    return iq;
}

struct Result {
    std::vector<float> mpx,audio,diff_abs,mono_abs;
    std::vector<std::complex<double>> rds;
    bool locked=false;
};

// The old chain, sample by sample (main.cpp demodulate_fm before this change).
static Result old_chain(const std::vector<uint8_t>& iq){
    Result out;
    const float k=1.0f-std::exp(-3.14159265f*260000.f/2400000.f);
    float li=0,lq=0,si=0,sq=0,pi=0,pq=0;int rf=0;bool have=false;
    Demod d;float diff_f=0,diff_sum=0,dd=0,f=0,sum=0,de=0,dc=0;int phase=0;
    float py1=0,py2=0,sy1=0,sy2=0,env=0;bool locked=false;
    float ni=1,nq=0;const float inc=1.492257f,ic=std::cos(inc),is=std::sin(inc);
    float a=0,b=0,a2=0,b2=0;int slicer=0,renorm=0;
    for(size_t o=0;o<iq.size();o+=2){
        li+=k*(float(int(iq[o])-128)-li);lq+=k*(float(int(iq[o+1])-128)-lq);
        si+=li;sq+=lq;
        if(++rf!=10)continue;
        rf=0;const float i=si*0.1f,q=sq*0.1f;si=sq=0;
        if(have){
            const float x=phase_of(pi*q-pq*i,pi*i+pq*q);
            out.mpx.push_back(x);
            const float p0=x+kC.pilot_cos*py1-kC.pilot_r2*py2;py2=py1;py1=p0;
            env+=kC.env_k*(std::fabs(p0)-env);
            if(locked){if(env<kC.lock_off)locked=false;}else if(env>kC.lock_on)locked=true;
            const float s0=p0*p0+kC.sub_cos*sy1-kC.sub_r2*sy2;sy2=sy1;sy1=s0;
            const float diff=locked?2.0f*x*(s0/(0.5f*env*env+1.0e-6f)):0.0f;
            f+=kC.audio_lpf_k*(x-f);sum+=f;
            diff_f+=kC.audio_lpf_k*(diff-diff_f);diff_sum+=diff_f;
            if(++phase==5){
                de+=kC.deemph_k*(sum*0.2f-de);dc+=0.0008f*(de-dc);
                dd+=kC.deemph_k*(diff_sum*0.2f-dd);
                out.audio.push_back(de-dc);
                out.mono_abs.push_back(std::fabs(de-dc));out.diff_abs.push_back(std::fabs(dd));
                sum=diff_sum=0;phase=0;
            }
            const float t=ni*ic-nq*is;nq=ni*is+nq*ic;ni=t;
            if(++renorm==64){renorm=0;const float m=std::sqrt(ni*ni+nq*nq);ni/=m;nq/=m;}
            a+=0.0993f*(x*ni-a);b+=0.0993f*(x*nq-b);a2+=0.0993f*(a-a2);b2+=0.0993f*(b-b2);
            if(++slicer==10){slicer=0;out.rds.push_back({a2,b2});}
        }
        pi=i;pq=q;have=true;
    }
    out.locked=locked;
    return out;
}

static Result new_chain(const std::vector<uint8_t>& iq,size_t block){
    Result out;
    Front front;Demod demod;RdsMix mix;
    Nco nco{1.492257f,1.492257f};
    static float i[kMaxIqOut],q[kMaxIqOut],mpx[kMaxIqOut],audio[kMaxIqOut/5+2],diff[kStereoBurst];
    for(size_t o=0;o<iq.size();o+=block){
        const size_t bytes=std::min(block,iq.size()-o);
        uint32_t clipped=0;
        const size_t n=front.run(iq.data()+o,bytes,i,q,clipped);
        const size_t m=demod.discriminate(i,q,n,mpx);
        size_t first=0;
        const size_t pairs=demod.stereo(mpx,m,kC,diff,first);
        const size_t count=demod.audio(mpx,m,kC,audio);
        out.mpx.insert(out.mpx.end(),mpx,mpx+m);
        out.audio.insert(out.audio.end(),audio,audio+count);
        for(size_t p=0;p<pairs && first+p<count;++p){
            out.mono_abs.push_back(std::fabs(audio[first+p]));out.diff_abs.push_back(std::fabs(diff[p]));
        }
        mix.run(mpx,m,nco,64,[&](float a,float b){out.rds.push_back({a,b});});
    }
    out.locked=demod.stereo_locked;
    return out;
}

// Ratio of a fitted tone to everything else, after settling.
static double sinad(const std::vector<float>& y,double hz){
    const size_t from=4800,to=y.size()-100;
    double ss=0,cc=0,sc=0,ys=0,yc=0,mean=0;
    for(size_t i=from;i<to;++i)mean+=y[i];
    mean/=double(to-from);
    for(size_t i=from;i<to;++i){
        const double s=std::sin(kPi2*hz*i/48000),c=std::cos(kPi2*hz*i/48000),v=y[i]-mean;
        ss+=s*s;cc+=c*c;sc+=s*c;ys+=v*s;yc+=v*c;
    }
    const double det=ss*cc-sc*sc,a=(ys*cc-yc*sc)/det,b=(yc*ss-ys*sc)/det;
    double signal=0,rest=0;
    for(size_t i=from;i<to;++i){
        const double f=a*std::sin(kPi2*hz*i/48000)+b*std::cos(kPi2*hz*i/48000),e=y[i]-mean-f;
        signal+=f*f;rest+=e*e;
    }
    return 10*std::log10(signal/rest);
}
// RDS symbol SNR: best delay and complex gain onto the transmitted waveform.
static double rds_snr(const std::vector<std::complex<double>>& y){
    const auto bits=rds_symbols(4000);
    const size_t from=2400,to=y.size()-50;
    double best=-99;
    for(double delay=0;delay<0.0015;delay+=1.0/96000){
        std::complex<double> cross=0;double energy=0,total=0;
        for(size_t i=from;i<to;++i){
            const double r=rds_wave(bits,(i+1)/24000.0-delay);
            cross+=y[i]*r;energy+=r*r;total+=std::norm(y[i]);
        }
        const double explained=std::norm(cross)/energy;
        best=std::max(best,10*std::log10(explained/(total-explained)));
    }
    return best;
}
static double mean(const std::vector<float>& v){
    double s=0;for(size_t i=v.size()/4;i<v.size();++i)s+=v[i];
    return s/double(v.size()-v.size()/4);
}

int main(){
    struct Case {const char* name;Scene scene;};
    const Case cases[]={
        {"clean",{50,0,1000,1000,false}},{"cnr25",{25,0,1000,1000,false}},{"cnr15",{15,0,1000,1000,false}},
        {"cnr10",{10,0,1000,1000,false}},{"adj+10dB",{35,10,1000,1000,true}},{"adj+20dB",{35,20,1000,1000,true}},
        {"left only",{35,0,1000,0,false}},
    };
    std::printf("case         audio SINAD old/new   RDS SNR old/new   L-R/L+R meter old/new  lock\n");
    bool ok=true;
    for(const auto& c:cases){
        const auto iq=station(c.scene,0.6);
        const auto o=old_chain(iq),n=new_chain(iq,16384);
        const double oa=sinad(o.audio,1000),na=sinad(n.audio,1000),orr=rds_snr(o.rds),nr=rds_snr(n.rds);
        const double om=mean(o.diff_abs)/mean(o.mono_abs),nm=mean(n.diff_abs)/mean(n.mono_abs);
        std::printf("%-12s %8.1f %8.1f dB %8.1f %8.1f dB %10.2f %8.2f        %d/%d\n",c.name,oa,na,orr,nr,om,nm,o.locked,n.locked);
        ok=ok && na>oa-1.0 && nr>orr-1.0 && n.locked==o.locked;
        if(c.scene.right_hz==0)ok=ok && std::fabs(nm-om)<0.15*om;
    }
    // The block levelling against the per-sample original.
    {
        std::mt19937 rng(3);std::normal_distribution<float> x(0,1);
        std::vector<float> in(48000);std::vector<int16_t> got(in.size());
        for(size_t i=0;i<in.size();++i)in[i]=x(rng)*(i<24000?0.4f:2.5f);
        const float scale=9000;
        Shaper shaper{1.0f,0.0f,0.0f,0};shaper.run(in.data(),in.size(),scale,got.data());
        float g=1,l=0,last=0;uint32_t fade=0;int worst=0;
        for(size_t i=0;i<in.size();++i){
            float v=in[i]*scale*g;l=0.995f*l+0.005f*std::fabs(v);
            if(l>350){g=0.98f*g+0.02f*(4800.0f/l);g=std::clamp(g,0.15f,2.8f);}
            const float u=v/12000.0f,uu=u*u;
            v=uu<9?12000.0f*u*(27+uu)/(27+9*uu):(v<0?-12000.0f:12000.0f);
            if(fade<192){v*=float(fade)/192.0f;++fade;}
            v=0.9f*v+0.1f*last;last=v;
            const int ref=int(std::clamp(std::lround(v),-15000l,15000l));
            worst=std::max(worst,std::abs(ref-int(got[i])));
        }
        std::printf("levelling: worst difference %d of 15000\n",worst);
        assert(worst<=2);
    }
    // Block size must not change the output (state carries across blocks).
    const auto iq=station({30,0,1000,400,false},0.1);
    const auto a=new_chain(iq,16384),b=new_chain(iq,4*1237);
    assert(a.mpx.size()==b.mpx.size() && a.audio.size()==b.audio.size());
    for(size_t i=0;i<a.mpx.size();++i)assert(a.mpx[i]==b.mpx[i]);
    // The audio filter works five samples at a time, so where a block ends
    // changes the rounding and nothing else.
    for(size_t i=0;i<a.audio.size();++i)assert(std::fabs(a.audio[i]-b.audio[i])<1e-5f);
    std::puts(ok?"PASS fm_fast":"FAIL fm_fast: worse than the old chain");
    return ok?0:1;
}
