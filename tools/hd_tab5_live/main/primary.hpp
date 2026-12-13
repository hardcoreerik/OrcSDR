#pragma once
#define HD_P1_EMBEDDED
#include "../../hd_p1_replay.cpp"

namespace {
#if defined(HD_SPEAKER)
#ifdef HD_CONCURRENT
#error "Speaker trial uses post-capture decoding"
#endif
constexpr int capture_limit=4;
static Bank* extra_banks;
#ifdef ORC_HD_DASH
static std::atomic<int> consumed{};
static void publish_live(int seq,int guard);
#endif
#elif defined(HD_CONCURRENT)
constexpr int capture_limit=4;
static std::atomic<int> released{};
static void publish_frame(int index);
#else
constexpr int capture_limit=2;
#endif
// The producer owns a bank until lock is confirmed for the final window.
struct Capture {
    float points[720];
    int count=0, next=0, last=-1, orientation=-1;
    // Hold the completed bank until this window's lock is confirmed. Later
    // symbols in the same window can already start the next bank.
    int pending_end=-1;
    unsigned broken=0;
    int ends[capture_limit]{};
    bool stalled=false;
    void discard(){
        if(next || pending_end>=0) ++broken;
        next=0;last=orientation=pending_end=-1;
    }
    void collect(int guard,const sis::Z* bins,float residual,float predicted,
                 const sis::Decoder& decoder){
        if(!target_workspace || stalled ||
#ifndef ORC_HD_DASH
           count+(pending_end>=0)>=capture_limit ||
#endif
           decoder.last_side<0 || decoder.epoch<0) return;
        // The 37-FFT window overlaps its predecessor by five symbols.
        if(last>=0 && guard<=last+24) return;
        const int symbol=sis::Decoder::symbol;
        const int delta=guard-decoder.epoch+sis::Decoder::frame;
        const int seq=(delta+symbol/2)/symbol;
        const int shift=std::lround((predicted-residual)*(2048.f/744187.5f));
        if(std::abs(delta-seq*symbol)>24 || std::abs(shift)>8){discard();return;}
        const int index=seq%512;
        if(last>=0 && (std::abs(guard-last-symbol)>24 || orientation!=decoder.last_side || next!=index))
            discard();
        if(index!=next) return;
#ifdef HD_CONCURRENT
        // Even speculative writes across a window boundary require ownership.
        if(!index && count+(pending_end>=0)-released.load()>=2){
            stalled=true;
            return;
        }
#endif
        orientation=decoder.last_side;
        auto read=[&](int bin){
            const int k=orientation?bin:-bin;
            sis::Z value=bins[(k+shift+2048)%2048];
            if(!orientation) value=std::conj(value);
            const auto rot=decoder.correction[std::abs(bin)-356];
            return primary_fft::Plan::mul(value,bin>0?rot:std::conj(rot));
        };
        float magnitude=0;
        int pos=0;
        for(int group=0;group<20;++group){
            const int lo=group<10?-546+19*group:356+19*(group-10);
            auto pilot=[&](int k){
                const auto a=read(k)*float(sis::Decoder::sign(k,index%32,index/32));
                return primary_fft::Plan::mul(a,sis::Z(.5f,-.5f));
            };
            const auto first=pilot(lo);
            const auto step=(pilot(lo+19)-first)*(1.f/19);
            for(int d=1;d<=18;++d){
                const auto value=primary_fft::Plan::mul(read(lo+d),std::conj(first+step*float(d)));
                points[pos++]=value.real();
                points[pos++]=value.imag();
                magnitude+=std::abs(value.real())+std::abs(value.imag());
            }
        }
        if(!std::isfinite(magnitude) || magnitude<=0){discard();return;}
        // Per-symbol normalization lets us release FFT data immediately.
        const float scale=(720.f*48)/magnitude;
        const int slot=(count+(pending_end>=0))%capture_limit;
#ifdef ORC_HD_DASH
        if(count+(pending_end>=0)-consumed.load()>=capture_limit){stalled=true;return;}
#endif
#ifdef HD_SPEAKER
        auto* out=slot<2 ? target_workspace->bank[slot].data() : extra_banks[slot-2].data();
#else
        auto* out=target_workspace->bank[slot%2].data();
#endif
        for(int i=0;i<720;i++){
            const float x=std::clamp(points[i]*scale,-127.f,127.f);
            out[layout::physical(720*index+i)]=int(x+(x<0?-.5f:.5f));
        }
        last=guard;
        if(++next==512){pending_end=guard;next=0;}
    }
    void finish(bool locked,int side){
        if(!locked || (last>=0 && side!=orientation)){discard();return;}
        if(pending_end>=0){
#ifdef ORC_HD_DASH
            publish_live(count++,pending_end);
#else
            ends[count++]=pending_end;
#endif
            pending_end=-1;
#ifdef HD_CONCURRENT
            publish_frame(count-1);
#endif
#ifndef ORC_HD_DASH
            if(count==capture_limit) last=orientation=-1;
#endif
        }
    }
};
static Capture capture;
}
