#include "main/transport.hpp"
#include <cstdio>
using namespace hd_transport;

// Local pipe only. Never write the packet contents to a terminal.
int main(){
    static uint8_t raw[frame_size];
    Index info{};
    if(parse(nullptr,frame_size,info)!=Status::size ||
       parse(raw,frame_size-1,info)!=Status::size) return 2;
    for(;;){
        const auto got=std::fread(raw,1,sizeof(raw),stdin);
        if(!got) return std::feof(stdin)?0:3;
        if(got!=frame_size) return 4;
        info.tail=999;
        info.service[0].number=9;
        const auto status=parse(raw,got,info);
        if(status!=Status::ok){
            if(info.tail || info.service[0].number) return 5;
            std::printf("reject %u\n",unsigned(status));
            continue;
        }
        // Fingerprint the entire compacted payload, including unparsed tail.
        uint32_t digest=2166136261u;
        for(size_t i=0;i<payload_size;++i) digest=(digest^raw[i])*16777619u;
        std::printf("ok %u %u %u",digest,unsigned(info.tail),unsigned(info.count));
        for(const auto& s:info.service){
            if(!s.number)continue;
            std::printf(" %u %u %u %u %u %u %u",unsigned(s.number),unsigned(s.pdu),
                        unsigned(s.sequence),unsigned(s.count),unsigned(s.base),
                        unsigned(s.psd),unsigned(s.first));
            for(unsigned i=0;i<s.count;++i) std::printf(" %zu",end(raw,s,i));
        }
        std::puts("");
    }
}
