#include "main/aas_stream.hpp"
#include "main/program_image.hpp"
#include <cassert>
#include <vector>
using namespace hd_transport;
using Bytes=std::vector<uint8_t>;
static Bytes frame(Bytes body){
    unsigned crc=65535;
    for(auto b:body){
        crc^=b;
        for(int j=0;j<8;++j)crc=(crc>>1)^((crc&1)?0x8408:0);
    }
    body.push_back(uint8_t(~crc));body.push_back(uint8_t(~crc>>8));
    Bytes wire{126};
    for(auto b:body){
        if(b==125 || b==126){wire.push_back(125);b^=32;}
        wire.push_back(b);
    }
    wire.push_back(126);
    return wire;
}
int main(){
    Bytes body{0x21,0x34,0x12,4,0,24,0,7,0,0,0,0,0,1,0,0,0,0,0,0,0,
               0,1,0,0,0x9c,0x3e,0x65,0x1e};
    body.resize(body.size()+256,126);
    auto packet=frame(body);
    for(unsigned skip=0;skip<259;++skip){
        Bytes wire(skip,126);
        for(size_t i=0;i<packet.size();++i){
            if(i%255==0)wire.insert(wire.end(),{125,58,226,66});
            wire.push_back(packet[i]);
        }
        AasStream stream{};
        uint8_t data[256]{};
        ProgramImage image{};
        Guide guide{};
        guide.art_port[0]=guide.art_port[1]=0x1234;
        image.select(guide,1,7,1);
        unsigned received=0;
        auto take=[&](uint16_t port,const uint8_t* p,size_t n){
            assert(port==0x1234);
            image.receive(data,sizeof data,1,port,p,n);
            assert(image.complete_bytes()==256);
            ++received;
        };
        for(size_t j=0;j<wire.size();j+=82)
            stream.feed(wire.data()+j,std::min<size_t>(82,wire.size()-j),take);
        assert(received==1 && data[255]==126);
        image.select(guide,2,7,2);
        assert(!image.complete_bytes());
        image.select(guide,2,-1,3);
        assert(!image.accepts(0x1234));
        for(int fault=0;fault<3;++fault){
            auto bad=wire;
            if(fault==0)bad[skip+6]^=1;
            if(fault==1)bad[skip+259]^=1;
            stream={};
            stream.feed(bad.data(),skip+120,take);
            if(fault==2)stream={};
            stream.feed(bad.data()+skip+120,bad.size()-skip-120,take);
            assert(received==1);
        }
    }
}
