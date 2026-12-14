#pragma once
#include "service_guide.hpp"

namespace hd_transport {
// Fixed-channel block alignment and HDLC framing have independent boundaries.
// Hold one packet across blocks. Never pass a partial or failed CRC to a sink.
struct AasStream {
    uint8_t packet[2048];
    unsigned marker=0,remaining=0,used=0;
    bool active=false,escaped=false;
    int64_t last=-1;

    void reset(){
        marker=remaining=used=0;
        active=escaped=false;
        last=-1;
    }
    template<class Sink>
    void feed(const uint8_t* bytes,size_t length,Sink&& sink){
        constexpr uint8_t sync[]={125,58,226,66};
        while(length--){
            const auto b=*bytes++;
            if(!remaining){
                if(b!=sync[marker]){
                    active=escaped=false;
                    used=0;
                    marker=b==sync[0]?1:0;
                }else if(++marker==4){
                    marker=0;
                    remaining=255;
                }
                continue;
            }
            --remaining;
            if(b==126){
                if(active && !escaped && used>=7 && packet[0]==0x21 &&
                   Guide::valid_crc(packet,used))
                    sink(read16(packet+1),packet+5,used-7);
                active=true;escaped=false;used=0;
            }else if(active){
                if(!escaped && b==125){escaped=true;continue;}
                if(used==sizeof(packet)){active=false;continue;}
                packet[used++]=escaped?b^32:b;
                escaped=false;
            }
        }
    }

    template<class Sink>
    bool push(Guide& guide,int64_t guard,const uint8_t* tail,size_t size,Sink&& sink){
        if(guard<0 || !guide.valid_layout(tail,size)){reset();return false;}
        const auto delta=last<0?0:guard-last;
        if(last<0 || delta<512*2160-24 || delta>512*2160+24)reset();
        last=guard;
        // Allow immediate acquisition of a short guide before block sync.
        bool updated=guide.read(tail,size);
        feed(tail+118,82,[&](uint16_t port,const uint8_t* p,size_t n){
            if(port==0x20){
                Guide candidate{};
                if(candidate.describe(p,n)){guide=candidate;updated=true;}
            }else sink(port,p,n);
        });
        return updated;
    }
};
}
