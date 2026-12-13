#pragma once
#include "audio_units.hpp"
#include <atomic>

namespace hd_transport {
// One producer and one consumer. Stop both before resetting for a tune or
// service change. Publish an entire frame's units with one release store.
template<uint32_t Capacity>
struct UnitQueue {
    static_assert(Capacity>=2 && !(Capacity&(Capacity-1)) && Capacity<=1u<<30);
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    static constexpr uint32_t mask=Capacity-1;
    using Result=AudioUnits::Result;
    AudioUnits assembler;
    std::atomic<uint32_t> write{0},read{0};
    uint8_t data[Capacity];

    void reset(uint32_t tune,unsigned hd){
        assembler.reset(tune,hd);
        write.store(0);
        read.store(0);
    }

    Result submit(uint32_t tune,int64_t guard,uint8_t* frame,size_t size,Index* accepted=nullptr){
        uint32_t pos=write.load(std::memory_order_relaxed);
        const auto limit=read.load(std::memory_order_acquire);
        const auto sink=[&](uint8_t,const uint8_t* p,size_t len){
            if(len+2>Capacity-(pos-limit)) return false;
            data[pos++&mask]=uint8_t(len);
            data[pos++&mask]=uint8_t(len>>8);
            size_t n=Capacity-(pos&mask);
            if(n>len) n=len;
            std::memcpy(data+(pos&mask),p,n);
            if(n<len) std::memcpy(data,p+n,len-n);
            pos+=uint32_t(len);
            return true;
        };
        const auto result=assembler.push(tune,guard,frame,size,sink,accepted);
        if(result==Result::ok) write.store(pos,std::memory_order_release);
        return result;
    }

    // Empty returns zero. A corrupt record returns -1. On a submit failure
    // the owner must stop, flush and reset the codec before resuming.
    int pop(uint8_t (&out)[AudioUnits::capacity]){
        uint32_t pos=read.load(std::memory_order_relaxed);
        const uint32_t available=write.load(std::memory_order_acquire)-pos;
        if(!available) return 0;
        if(available<3 || available>Capacity) return -1;
        size_t len=data[pos++&mask];
        len|=size_t(data[pos++&mask])<<8;
        if(!len || len>sizeof(out) || len+2>available) return -1;
        size_t n=Capacity-(pos&mask);
        if(n>len) n=len;
        std::memcpy(out,data+(pos&mask),n);
        if(n<len) std::memcpy(out+n,data,len-n);
        read.store(pos+uint32_t(len),std::memory_order_release);
        return int(len);
    }
};
}
