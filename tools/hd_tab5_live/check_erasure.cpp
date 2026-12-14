// Private input: a contiguous pair of raw P1 frames on stdin.
#include "main/audio_units.hpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <vector>
using namespace hd_transport;
using Frame=std::array<uint8_t,frame_size>;
constexpr int step=512*2160;
int main(){
    constexpr auto fixed=payload_size-219;
    assert(valid_audio_end(fixed,true));
    assert(valid_audio_end(fixed-1,false));
    assert(valid_audio_end(fixed-95,false));
    assert(!valid_audio_end(fixed-96,false));
    assert(!valid_audio_end(fixed-1,true));
    assert(!valid_audio_end(fixed+1,false));
    Frame frames[2];
    assert(fread(frames,1,sizeof frames,stdin)==sizeof frames);
    auto test=[&](int channel,int damaged,int which,int part){
        AudioUnits units{};
        units.reset(1,channel);
        std::vector<std::vector<uint8_t>> packets;
        for(int i=0;i<2;i++){
            auto raw=frames[i];
            if(i==which){
                auto clean=raw;
                Index idx;
                assert(parse(clean.data(),clean.size(),idx)==Status::ok);
                const auto& s=idx.service[damaged-1];
                const int j=part<0?s.count-1:part;
                const auto pos=j?end(clean.data(),s,j-1):s.first;
                assert(pos<116176/8); // test mutation precedes PCI
                raw[pos]^=1;
                auto strict=raw;
                assert(parse(strict.data(),strict.size(),idx)==Status::crc);
            }
            auto sink=[&](uint8_t,const uint8_t* p,size_t n){
                if(p)packets.emplace_back(p,p+n);
                else {assert(!n);packets.emplace_back();}
                return true;
            };
            assert(units.push(1,i*step,raw.data(),raw.size(),sink,nullptr,true)==AudioUnits::Result::ok);
        }
        return packets;
    };
    for(int ch:{1,2}){
        auto clean=test(ch,0,-1,0);
        assert(test(ch,3-ch,0,3)==clean);
        auto broken=test(ch,ch,0,3);
        assert(broken.size()==clean.size());
        unsigned missing=0;
        for(size_t i=0;i<clean.size();++i){
            if(broken[i].empty())++missing;
            else assert(broken[i]==clean[i]);
        }
        assert(missing==1);
    }
    auto tail=test(1,1,0,-1);
    auto head=test(1,1,1,0);
    assert(tail==head && tail!=test(1,0,-1,0));
    puts("PASS isolated bad CRC, intact other service, split-unit erasure");
}
