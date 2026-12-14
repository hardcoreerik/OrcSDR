// Input is private multiplex data. No audio or data objects are exported.
#include "main/aas_stream.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace hd_transport;
int main(){
    uint8_t frame[frame_size];
    int observed=0;
    Guide guide{};
    AasStream stream{};
    while(fread(frame,1,sizeof frame,stdin)==sizeof frame){
        Index idx{};
        assert(parse(frame,sizeof frame,idx)==Status::ok);
        const auto* data=frame+idx.tail;
        const auto size=payload_size-idx.tail;
        if(observed%2==0){guide={};stream.reset();}
        if(data[size-1]!=0x99)assert(!Guide{}.read(data,size));
        if(!stream.push(guide,observed*512*2160,data,size,[](uint16_t,const uint8_t*,size_t){})){
            fprintf(stderr,"bad guide %d %zu %02x %02x\n",observed,size,data[118],data[200]);
            return 1;
        }
        assert(guide.services==3 && !guide.images && !guide.logos);
        assert(!strcmp(guide.names[0],"MPS") && !strcmp(guide.names[1],"SPS1"));
        assert(guide.type[0]==22 && guide.type[1]==0);
        assert(!guide.read(data,size-1));
        for(size_t j=0;j<size;++j)assert(!guide.read(data,j));
        frame[idx.tail+130]^=1;
        assert(!guide.read(data,size));
        assert(guide.services==3 && !strcmp(guide.names[0],"MPS"));
        ++observed;
    }
    assert(observed);
    printf("PASS %d service guides, CRC and truncation checks\n",observed);
}
