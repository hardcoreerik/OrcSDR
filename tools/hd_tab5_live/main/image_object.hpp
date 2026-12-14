#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace hd_transport {
// One advertised image port per collector. Feed only AAS payloads with
// verified framing and CRC. The caller owns storage and changes generation
// on a retune, program change or new artwork association.
struct ImageObject {
    static constexpr uint32_t jpeg=0x1e653e9c, png=0x4f328ca0;
    static constexpr unsigned limit=65536, stride=256;
    // A partial object is dropped after this long without a new fragment. A
    // finished one is bounded too, so a reused object ID cannot pin old art.
    static constexpr uint32_t idle_ms=90000, complete_ms=900000;
    uint8_t* buffer=nullptr;
    uint8_t seen[limit/stride/8]{};
    uint32_t generation=0,touched=0,size=0,mime=0,expiry=0;
    uint16_t port=0,id=0,remaining=0;
    enum class Result { ignored, partial, complete, conflict };
    static uint32_t word(const uint8_t* p){
        return p[0]|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);
    }
    void age(uint32_t epoch,uint32_t now){
        // Unsigned subtraction keeps this right across the 32-bit wrap.
        if(epoch!=generation || now-touched>=(remaining?idle_ms:complete_ms)) *this={};
    }
    Result push(uint8_t* dest,size_t capacity,uint32_t epoch,uint32_t now,
                uint16_t channel,uint16_t expected,const uint8_t* p,size_t n){
        age(epoch,now);
        if(!channel || !dest || !p || n<8 || p[0]<8 || p[0]>n ||
           (p[2]|(p[3]<<8))!=expected)return Result::ignored;
        const unsigned header=p[0], seq=word(p+4);
        if(seq>=limit/stride || n-header>stride)return Result::ignored;
        const bool same=buffer==dest && size && id==expected && port==channel;
        uint32_t length=size,kind=mime,date=expiry;
        if(header>8){
            if(header<24 || word(p+8)!=1)return Result::ignored;
            date=word(p+12);length=word(p+16);kind=word(p+20);
            if(!length || length>limit || (kind!=jpeg && kind!=png))return Result::ignored;
        }else if(!same)return Result::ignored;
        const unsigned offset=seq*stride;
        if(length>capacity || offset>=length ||
           n-header!=(length-offset<stride?length-offset:stride))return Result::ignored;
        if(!same || size!=length || kind!=mime || date!=expiry){
            *this={};
            buffer=dest;generation=epoch;size=length;mime=kind;expiry=date;
            port=channel;id=expected;remaining=(size+stride-1)/stride;
        }
        const uint8_t bit=1u<<(seq%8);
        if(seen[seq/8]&bit){
            if(!memcmp(dest+offset,p+header,n-header))return Result::ignored;
            *this={};
            return Result::conflict;
        }
        memcpy(dest+offset,p+header,n-header);
        seen[seq/8]|=bit;
        touched=now; // Only new bytes count as progress, never a repeat.
        return --remaining?Result::partial:Result::complete;
    }
};
}
