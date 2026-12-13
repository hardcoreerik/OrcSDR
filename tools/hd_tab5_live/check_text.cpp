#include "main/program_text.hpp"
#include <cassert>
#include <cstdio>
using namespace hd_transport;
static uint8_t frames[2][frame_size];
constexpr int period=512*2160;

static uint32_t fingerprint(const char* s){
    uint32_t v=2166136261u;
    while(*s) v=(v^uint8_t(*s++))*16777619u;
    return v;
}
int main(){
    while(std::fread(frames,1,sizeof(frames),stdin)==sizeof(frames)){
        Index index[2];
        for(int i=0;i<2;++i)
            assert(parse(frames[i],frame_size,index[i])==Status::ok);
        for(unsigned j=0;j<2;++j){
            ProgramText parser{};
            parser.reset(1,j+1);
            for(int i=0;i<2;++i)
                parser.push(1,i*period,frames[i],index[i].service[j],[](const Text& t){
                    std::printf("%u %u %u %u\n",unsigned(t.service),unsigned(t.sequence),
                                fingerprint(t.title),fingerprint(t.artist));
                });
            // Isolate a message spanning the boundary. No other flags.
            auto a=index[0].service[j],b=index[1].service[j];
            while(a.psd+1<a.first && frames[0][a.first-1]!=126) --a.first;
            assert(frames[0][a.first-1]==126);
            a.psd=a.first-1;
            a.first=index[0].service[j].first;
            unsigned stop=b.psd;
            while(stop<b.first && frames[1][stop]!=126) ++stop;
            assert(stop<b.first);
            b.first=uint16_t(stop+1);
            int accepted=0;
            auto record=[&](const Text&){++accepted;};
            auto start=[&](){
                parser.reset(1,j+1);
                parser.push(1,0,frames[0],a,record);
            };
            start();
            parser.push(1,period,frames[1],b,record);
            assert(accepted==1);
            start();
            parser.push(1,2*period,frames[1],b,record);
            start();
            parser.reset(2,j+1);
            parser.push(2,period,frames[1],b,record);
            start();
            parser.push(2,period,frames[1],b,record);
            start();
            b.pdu^=1;
            parser.push(1,period,frames[1],b,record);
            b.pdu^=1;
            frames[1][stop-1]^=1;
            start();
            parser.push(1,period,frames[1],b,record);
            frames[1][stop-1]^=1;
            parser.reset(1,2-j);
            a.number=b.number=uint8_t(2-j);
            parser.push(1,0,frames[0],a,record);
            parser.push(1,period,frames[1],b,record);
            assert(accepted==1);
        }
    }
    return std::ferror(stdin)?1:0;
}
