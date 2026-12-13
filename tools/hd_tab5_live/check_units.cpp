#include "main/audio_units.hpp"
#include <cassert>
#include <cstdio>
using namespace hd_transport;
using R=AudioUnits::Result;
static uint8_t frames[2][frame_size], work[frame_size];
constexpr int period=512*2160;
int main(){
    AudioUnits receiver;
    while(std::fread(frames,1,sizeof(frames),stdin)==sizeof(frames)){
        for(unsigned service=1;service<=2;++service){
            receiver.reset(1,service);
            unsigned calls=0;
            auto sink=[&](uint8_t seq,const uint8_t* p,size_t len){
                uint32_t digest=2166136261u;
                for(size_t i=0;i<len;++i) digest=(digest^p[i])*16777619u;
                std::printf("%u %u %zu %u\n",service,unsigned(seq),len,digest);
                ++calls;
                return true;
            };
            auto feed=[&](int i,int guard,auto&& output){
                std::memcpy(work,frames[i],frame_size);
                return receiver.push(1,guard,work,frame_size,output);
            };
            assert(feed(0,0,sink)==R::ok);
            assert(receiver.push(0,period,nullptr,0,sink)==R::stale && receiver.held);
            assert(feed(1,period+24,sink)==R::ok);
            const auto emitted=calls;
            auto accept=[&](uint8_t,const uint8_t*,size_t){++calls;return true;};
            assert(feed(0,3*period,accept)==R::gap && !receiver.held);
            assert(calls==emitted);
            assert(feed(0,4*period,accept)==R::ok);
            receiver.held=AudioUnits::capacity;
            auto before=calls;
            assert(feed(1,5*period,accept)==R::oversize && !receiver.held && calls==before);
            assert(feed(0,0,accept)==R::ok);
            receiver.tail_seq^=1;
            assert(feed(1,period,accept)==R::gap && !receiver.held);
            assert(feed(0,0,accept)==R::ok);
            receiver.next_pdu^=1;
            assert(feed(1,period,accept)==R::gap && !receiver.held);
            assert(feed(0,0,accept)==R::ok);
            receiver.reset(1,3-service);
            assert(!receiver.held);
            assert(feed(1,period,accept)==R::ok);
            std::memcpy(work,frames[0],frame_size);
            work[222]^=1;
            before=calls;
            assert(receiver.push(1,2*period,work,frame_size,accept)==R::invalid);
            assert(!receiver.held && calls==before);
            auto reject=[](uint8_t,const uint8_t*,size_t){return false;};
            assert(feed(0,0,accept)==R::ok);
            assert(feed(1,period,reject)==R::busy && !receiver.held);
            receiver.reset(2,9);
            assert(receiver.push(2,0,work,frame_size,accept)==R::invalid);
        }
    }
    return std::ferror(stdin)?1:0;
}
