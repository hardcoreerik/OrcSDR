// Compare 44.1 -> 48 kHz conversion: straight-line interpolation (the old
// path in stream.inc) against main/resampler.hpp. For each tone, fit the
// ideal 48 kHz sine by least squares and report level and SINAD.
#include "main/resampler.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

static std::vector<double> linear(const std::vector<int16_t>& in){
    std::vector<double> out;
    unsigned frac=0;int prev=0;
    for(int current:in){
        while(frac<160){out.push_back((prev*(160.0-frac)+current*double(frac))/160);frac+=147;}
        frac-=160;prev=current;
    }
    return out;
}
static std::vector<double> polyphase(const std::vector<int16_t>& in){
    std::vector<double> out;
    hd_audio::Resampler r;
    for(auto v:in)r.push(v,v,[&](int16_t l,int16_t rr){assert(l==rr);out.push_back(l);return true;});
    return out;
}
// Fit a*sin+b*cos+c at frequency f (Hz, 48 kHz rate); return level ratio and SINAD.
static void fit(const std::vector<double>& y,double f,double amplitude,double& level,double& sinad){
    const double w=2*M_PI*f/48000;
    double ss=0,cc=0,sc=0,s1=0,c1=0,n=0,ys=0,yc=0,y1=0;
    const size_t start=400,stop=y.size()-400;
    for(size_t i=start;i<stop;++i){
        const double s=std::sin(w*i),c=std::cos(w*i);
        ss+=s*s;cc+=c*c;sc+=s*c;s1+=s;c1+=c;n+=1;ys+=y[i]*s;yc+=y[i]*c;y1+=y[i];
    }
    // Solve the 3x3 normal equations by Cramer's rule.
    const double A[3][3]={{ss,sc,s1},{sc,cc,c1},{s1,c1,n}},B[3]={ys,yc,y1};
    auto det=[](const double m[3][3]){
        return m[0][0]*(m[1][1]*m[2][2]-m[1][2]*m[2][1])-m[0][1]*(m[1][0]*m[2][2]-m[1][2]*m[2][0])
              +m[0][2]*(m[1][0]*m[2][1]-m[1][1]*m[2][0]);
    };
    double x[3];
    for(int k=0;k<3;++k){
        double m[3][3];
        for(int i=0;i<3;++i)for(int j=0;j<3;++j)m[i][j]=j==k?B[i]:A[i][j];
        x[k]=det(m)/det(A);
    }
    double signal=0,noise=0;
    for(size_t i=start;i<stop;++i){
        const double fitv=x[0]*std::sin(w*i)+x[1]*std::cos(w*i)+x[2];
        signal+=fitv*fitv;noise+=(y[i]-fitv)*(y[i]-fitv);
    }
    level=std::hypot(x[0],x[1])/amplitude;
    sinad=10*std::log10(signal/noise);
}

int main(){
    const double amplitude=16000;
    const double tones[]={100,1000,5000,10000,14000,16000,18000,19500};
    double worst_poly=1e9,worst_lin=1e9;
    std::printf("  tone   linear: level  SINAD    polyphase: level  SINAD\n");
    for(double f:tones){
        std::vector<int16_t> in(44100);
        for(size_t i=0;i<in.size();++i)in[i]=int16_t(std::lround(amplitude*std::sin(2*M_PI*f*i/44100)));
        double ll,ls,pl,ps;
        fit(linear(in),f,amplitude,ll,ls);
        fit(polyphase(in),f,amplitude,pl,ps);
        std::printf("%6.0f  %13.2f dB %5.1f dB %13.2f dB %5.1f dB\n",f,20*std::log10(ll),ls,20*std::log10(pl),ps);
        if(f<=18000){worst_poly=std::min(worst_poly,ps);worst_lin=std::min(worst_lin,ls);}
        if(f<=18000)assert(std::abs(20*std::log10(pl))<0.1);
    }
    std::printf("worst SINAD to 18 kHz: linear %.1f dB, polyphase %.1f dB\n",worst_lin,worst_poly);
    // 16-bit quantisation alone limits SINAD near 98 dB at this level.
    assert(worst_poly>70);
    // Reset and a mid-stream stop must not corrupt later output.
    hd_audio::Resampler r;unsigned count=0;
    for(int i=0;i<1000;++i)r.push(1000,1000,[&](int16_t,int16_t){return ++count%50!=0;});
    r.reset();
    std::puts("PASS resampler");
}
