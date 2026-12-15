// Checks the adaptive reference tracker in main/channel_track.hpp.
#include "main/channel_track.hpp"
#include <cstdio>
#include <random>

using hd_channel::Tracker;
using hd_channel::Z;
static int failures=0;
#define CHECK(x) do{if(!(x)){std::printf("FAIL line %d: %s\n",__LINE__,#x);++failures;}}while(0)

// A channel across 11 references: a few taps, each rotating at its own rate.
struct Channel {
    float rate[3];
    Z at(int j,int symbol)const{
        Z h{};
        for(int k=0;k<3;++k){
            const float a=0.35f*float(j)*float(k+1)+rate[k]*float(symbol);
            h+=std::polar(k?0.6f:1.f,a);
        }
        return h;
    }
};

// Mean squared estimate error per reference over the last symbols, and the
// choice the tracker settled on.
static float run(const Channel& ch,float noise,int symbols,int* choice,
                 Z jump=Z(1,0),int jump_at=-1){
    Tracker t;t.reset();
    std::mt19937 rng(7);
    std::normal_distribution<float> n(0,noise);
    double err=0;int counted=0;
    Z gain(1,0);
    for(int s=0;s<symbols;++s){
        if(s==jump_at)gain=jump;
        Z raw[11],truth[11];
        for(int j=0;j<11;++j){
            truth[j]=gain*ch.at(j,s);
            raw[j]=truth[j]+Z(n(rng),n(rng));
        }
        t.track(1,raw);
        if(s>=symbols/2){
            for(int j=0;j<11;++j)err+=std::norm(raw[j]-truth[j]);
            counted+=11;
        }
    }
    *choice=t.choice(1);
    return float(err/counted);
}

int main(){
    const float noise=0.3f;               // per component; raw error = 0.18
    const float raw_error=2*noise*noise;
    int choice=-1;

    // Still channel: strongest averaging, error well below a single symbol's.
    const float still=run({{0,0,0}},noise,400,&choice);
    CHECK(choice==Tracker::choices-1);
    CHECK(still<0.25f*raw_error);

    // Fast, frequency-selective channel: averaging must back off and never
    // do worse than using each symbol alone.
    const float fast=run({{0.f,0.6f,-0.9f}},noise,400,&choice);
    CHECK(choice<=1);
    CHECK(fast<1.05f*raw_error);

    // Slow change: some averaging still pays.
    const float slow=run({{0.f,0.01f,-0.015f}},noise,400,&choice);
    CHECK(choice>=2);
    CHECK(slow<0.5f*raw_error);

    // A common gain and phase step is not lag: stay on strong averaging.
    run({{0,0,0}},noise,400,&choice,std::polar(0.4f,2.f),300);
    CHECK(choice==Tracker::choices-1);

    // Reset forgets the old channel.
    Tracker t;
    Z a[11],b[11];
    for(int j=0;j<11;++j){a[j]=Z(1,0);b[j]=Z(0,float(j));}
    t.track(0,a);t.track(0,a);t.reset();t.track(0,b);
    bool same=true;
    for(int j=0;j<11;++j)same&=b[j]==Z(0,float(j));
    CHECK(same);

    std::printf("still %.4f fast %.4f slow %.4f raw %.4f\n",still,fast,slow,raw_error);
    std::printf("%s\n",failures?"FAILED":"PASS");
    return failures?1:0;
}
