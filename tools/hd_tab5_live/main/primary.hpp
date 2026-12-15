#pragma once
#ifdef ORC_HD_DASH
#include "pilots.hpp"
#endif
// Adaptive channel tracking is on in the dashboard build; HD_CE_OFF compares.
#if defined(ORC_HD_DASH) && !defined(HD_CE_OFF) && !defined(HD_CE_TRACK)
#define HD_CE_TRACK
#endif
#ifdef HD_CE_TRACK
#include "channel_track.hpp"
#endif
// Fade-aware soft values are on in the dashboard build; HD_SOFT_PER_SYMBOL compares.
#if defined(ORC_HD_DASH) && !defined(HD_SOFT_PER_SYMBOL) && !defined(HD_SOFT_CSI)
#define HD_SOFT_CSI
#endif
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
#ifdef HD_CE_TRACK
// About 740 bytes: keep it out of internal RAM. Reset at the start of each run.
static EXT_RAM_BSS_ATTR hd_channel::Tracker tracker;
static int tracker_shift;
#endif
#ifdef HD_SOFT_STATS
static bool soft_start_anywhere=false;   // test bed: recording replay only
#endif
// The producer owns a bank until lock is confirmed for the final window.
struct Capture {
    float points[720];
    int count=0, next=0, last=-1, orientation=-1;
    // Hold the completed bank until this window's lock is confirmed. Later
    // symbols in the same window can already start the next bank.
    int pending_end=-1;
    unsigned broken=0;
#ifdef HD_SOFT_CSI
    float level=0;unsigned levels=0;
#endif
#ifdef ORC_HD_DASH
    // Per-bank soft-value health: values near zero carry little evidence.
    unsigned weak=0,symbols=0,shift_peak=0;
#endif
#ifdef HD_SOFT_STATS
    double soft_abs=0,soft_sq=0;long long soft_n=0;   // test bed only
#endif
    int ends[capture_limit]{};
    bool stalled=false;
    // Where this window started writing, so a held window can be erased.
    int mark=0, mark_bank=0;
    static int8_t* bank_at(int number){
        const int slot=number%capture_limit;
#ifdef HD_SPEAKER
        return slot<2 ? target_workspace->bank[slot].data() : extra_banks[slot-2].data();
#else
        return target_workspace->bank[slot%2].data();
#endif
    }
    // A zero soft value is an erasure: the FEC gets no evidence, not a guess.
    void erase_window(){
        const int now=count+(pending_end>=0);
        for(int b=mark_bank;b<=now;++b){
            const int from=b==mark_bank?mark:0, to=b==now?next:512;
            if(from>=to) continue;
            auto* out=bank_at(b);
            for(int i=720*from;i<720*to;++i) out[layout::physical(i)]=0;
        }
        mark=next;mark_bank=now;
    }
    void discard(){
        if(next || pending_end>=0) ++broken;
        next=0;last=orientation=pending_end=-1;
#ifdef HD_SOFT_CSI
        level=0;levels=0;
#endif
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
#ifdef HD_SOFT_STATS
        // Test bed only: a recording shorter than a frame may never reach a
        // frame start after lock, so begin wherever lock first lands.
        if(soft_start_anywhere && next==0 && last<0) next=index;
#endif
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
#ifdef ORC_HD_DASH
        sis::Z refs[11];
#endif
        for(int group=0;group<20;++group){
            const int lo=group<10?-546+19*group:356+19*(group-10);
            auto pilot=[&](int k){
                const auto a=read(k)*float(sis::Decoder::sign(k,index%32,index/32));
                return primary_fft::Plan::mul(a,sis::Z(.5f,-.5f));
            };
#ifdef ORC_HD_DASH
            const int column=group%10;
            if(!column){
                for(int j=0;j<=10;++j)refs[j]=pilot(lo+19*j);
#ifdef HD_CE_TRACK
                // A new run (after discard or restart) or a new bin shift
                // starts fresh: old history belongs to another channel view.
                if(!group && (last<0 || shift!=tracker_shift)){tracker.reset();tracker_shift=shift;}
                tracker.track(group/10,refs);
#endif
                hd_pilots::smooth(refs);
            }
            const auto first=refs[column];
            const auto step=(refs[column+1]-first)*(1.f/19);
#else
            const auto first=pilot(lo);
            const auto step=(pilot(lo+19)-first)*(1.f/19);
#endif
            for(int d=1;d<=18;++d){
                const auto value=primary_fft::Plan::mul(read(lo+d),std::conj(first+step*float(d)));
                points[pos++]=value.real();
                points[pos++]=value.imag();
                magnitude+=std::abs(value.real())+std::abs(value.imag());
            }
        }
        if(!std::isfinite(magnitude) || magnitude<=0){discard();return;}
#ifdef HD_SOFT_CSI
        // A slow level, not a per-symbol one: a symbol in a fade keeps its
        // smaller values, so the decoder trusts it less. A plain mean over the
        // first 256 symbols of a run, then about 0.75 s of memory.
        level+=(magnitude-level)/float(levels<256?++levels:256);
        const float scale=(720.f*48)/level;
#else
        // Per-symbol normalization lets us release FFT data immediately.
        const float scale=(720.f*48)/magnitude;
#endif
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
#ifdef ORC_HD_DASH
            weak+=std::abs(x)<16.f;
#endif
#ifdef HD_SOFT_STATS
            soft_abs+=std::abs(x);soft_sq+=x*x;++soft_n;
#endif
        }
#ifdef ORC_HD_DASH
        ++symbols;
        shift_peak=std::max(shift_peak,unsigned(std::abs(shift)));
#endif
        last=guard;
        if(++next==512){pending_end=guard;next=0;}
    }
    void finish(bool locked,int side){
        if(!locked || (last>=0 && side!=orientation)){
            discard();mark=0;mark_bank=count;return;
        }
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
        mark=next;mark_bank=count;
    }
};
static Capture capture;
}
