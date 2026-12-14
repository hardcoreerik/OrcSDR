#pragma once
#include "transport.hpp"
#include <cstring>

namespace hd_transport {
// One selected program, one owner. No media queue, allocation or codec.
// Call reset for an explicit tune or service selection. The caller owns
// generation numbers and supplies a monotonically extended guard sample index.
struct AudioUnits {
    enum class Result { ok, stale, invalid, gap, oversize, busy };
    static constexpr size_t capacity=1024;
    uint8_t scratch[capacity];
    int64_t previous=0;
    uint32_t generation=0;
    uint16_t held=0;
    bool lost_tail=false;
    uint8_t selected=0, next_pdu=0, tail_seq=0;

    void reset(uint32_t tune,unsigned service){
        generation=tune;
        selected=(service>=1 && service<=8)?uint8_t(service):0;
        held=0;lost_tail=false;
    }
    Result fail(Result result){
        held=0;lost_tail=false;
        return result;
    }

    // Sink must consume/copy bytes synchronously. False drops the remaining
    // frame and the pending tail. Previously accepted units cannot be recalled.
    template<class Sink>
    Result push(uint32_t tune,int64_t guard,uint8_t* raw,size_t size,Sink&& sink,
                Index* accepted=nullptr,bool allow_erasures=false){
        // Opt-in live sink receives (nullptr,0) once per damaged unit.
        // Never pass unverified payload bytes to the codec.
        if(accepted) *accepted={};
        if(tune!=generation) return Result::stale;
        if(!selected || guard<0) return fail(Result::invalid);
        Index index;
        const auto status=parse(raw,size,index,allow_erasures);
#ifdef ORC_HD_DASH
        if(status!=Status::ok)hd_log("HD_TRANSPORT status=%d count=%u ext=%u h=%02x/%02x/%02x\n",
            int(status),unsigned((raw[12]>>1)&63),raw[13],raw[8],raw[11],raw[12]);
#endif
        if(status!=Status::ok) return fail(Result::invalid);
        const Service& s=index.service[selected-1];
        if(s.number!=selected || s.pdu>1) return fail(Result::invalid);
        if(held || lost_tail){
            const int64_t delta=guard-previous;
            if(!s.leading_fragment || delta<512*2160-24 || delta>512*2160+24 ||
               s.pdu!=next_pdu || ((s.sequence+63)&63)!=tail_seq)
                return fail(Result::gap);
        }

        // Validate every length before the first callback, including a join.
        size_t pos=s.first;
        for(unsigned j=0;j<s.count;++j){
            const size_t stop=end(raw,s,j);
            if(stop-pos-1+(j==0?held:0)>capacity) return fail(Result::oversize);
            pos=stop;
        }
        pos=s.first;
        for(unsigned j=0;j<s.count;++j){
            const size_t stop=end(raw,s,j);
            const size_t bytes=stop-pos-1;
            const uint8_t seq=uint8_t((s.sequence+j+64-unsigned(s.leading_fragment))&63);
            const bool corrupt=(s.damaged>>j)&1;
            if(j+1==s.count && s.trailing_fragment && corrupt){
                lost_tail=true;
                tail_seq=seq;
            }else if(!j && s.leading_fragment && (lost_tail || corrupt)){
                if((lost_tail || held) && !sink(seq,nullptr,0))return fail(Result::busy);
                held=0;lost_tail=false;
            }else if(corrupt){
                if(!sink(seq,nullptr,0))return fail(Result::busy);
            }else if(!j && s.leading_fragment){
                if(held){
                    std::memcpy(scratch+held,raw+pos,bytes);
                    if(!sink(seq,scratch,held+bytes)) return fail(Result::busy);
                    held=0;
                }
            } else if(j+1==s.count && s.trailing_fragment){
                std::memcpy(scratch,raw+pos,bytes);
                held=uint16_t(bytes);
                tail_seq=seq;
            } else if(!sink(seq,raw+pos,bytes)) return fail(Result::busy);
            pos=stop;
        }
        previous=guard;
        next_pdu=s.pdu^1;
        if(accepted) *accepted=index;
        return Result::ok;
    }
};
}
