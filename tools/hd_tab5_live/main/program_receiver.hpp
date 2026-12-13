#pragma once
#include "program_text.hpp"
#include "unit_queue.hpp"

namespace hd_transport {
// Single producer. The audio consumer uses pop only. Quiesce both owners
// before reset, and use a fresh generation for every service or tune change.
template<uint32_t Capacity>
struct ProgramReceiver {
    using Result=AudioUnits::Result;
    UnitQueue<Capacity> audio;
    ProgramText text[2];
    bool needs_reset=true;

    void reset(uint32_t tune,unsigned service){
        audio.reset(tune,service);
        for(unsigned i=0;i<2;++i) text[i].reset(tune,i+1);
        needs_reset=service<1 || service>2;
    }

    // The audio parser consumes the mutable input once. Both text streams
    // borrow the compacted payload only until this synchronous call returns.
    template<class Publish>
    Result submit(uint32_t tune,int64_t guard,uint8_t* frame,size_t size,Publish&& publish){
        if(needs_reset) return Result::invalid;
        Index accepted;
        const auto result=audio.submit(tune,guard,frame,size,&accepted);
        if(result==Result::stale) return result;
        if(result!=Result::ok){
            needs_reset=true;
            return result;
        }
        for(unsigned i=0;i<2;++i)
            text[i].push(tune,guard,frame,accepted.service[i],publish);
        return Result::ok;
    }

    int pop(uint8_t (&out)[AudioUnits::capacity]){return audio.pop(out);}
};
}
