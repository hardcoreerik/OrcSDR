#pragma once
#include <cstdint>
#include <cstring>
#include "transport.hpp"
namespace hd_transport {
struct Text {
    unsigned service,sequence;
    const char *title,*artist;
};
// Streaming HDLC deframing for the selected program's PSD bytes.
struct ProgramText {
    uint8_t buf[2048];
    unsigned used=0;
    bool sync=false,esc=false;
    char title[65]{},artist[65]{},album[65]{};
    static unsigned size32(const uint8_t* p,unsigned bits){
        unsigned n=0;
        for(int i=0;i<4;++i)n=(n<<bits)|p[i];
        return n;
    }
    bool parse(){
        if(used<17 || buf[0]!=0x21 || memcmp(buf+5,"ID3",3))return false;
        uint16_t crc=65535;
        for(unsigned i=0;i<used;++i){
            crc^=buf[i];
            for(int j=0;j<8;++j)crc=(crc>>1)^((crc&1)?0x8408:0);
        }
        if(crc!=0xf0b8 || (buf[8]!=3 && buf[8]!=4) || buf[10])return false;
        const unsigned n=size32(buf+11,7);
        if(n>used-17)return false;
        char t[65]{},a[65]{},l[65]{};
        for(unsigned i=15;i+10<=15+n && buf[i];){
            const unsigned len=size32(buf+i+4,buf[8]==4?7:8);
            if(!len || len>15+n-i-10)return false;
            auto* dst=!memcmp(buf+i,"TIT2",4)?t:!memcmp(buf+i,"TPE1",4)?a:!memcmp(buf+i,"TALB",4)?l:nullptr;
            i+=10;
            if(dst && (buf[i]==0 || buf[i]==3)){
                for(unsigned j=1;j<len && j<=64 && buf[i+j];++j){
                    const auto c=buf[i+j];dst[j-1]=c>=32 && c<127?char(c):'?';
                }
            }
            i+=len;
        }
        if(!*t && !*a && !*l)return false;
        strcpy(title,t);strcpy(artist,a);strcpy(album,l);
        return true;
    }
    unsigned generation=0,service=0,next_pdu=0;
    int64_t last=-1;
    void reset(uint32_t tune,unsigned program){
        *this={};generation=tune;service=program;
    }
    template<class Publish>
    void push(uint32_t tune,int64_t guard,const uint8_t* raw,const Service& s,Publish&& publish){
        if(tune!=generation || service!=s.number || !raw || guard<0)return;
        const int64_t delta=guard-last;
        if(last<0 || delta<512*2160-24 || delta>512*2160+24 || next_pdu!=s.pdu){
            used=0;sync=esc=false;
        }
        last=guard;next_pdu=s.pdu^1;
        for(unsigned i=s.psd;i<s.first;++i){
            if(!feed(raw+i,1))continue;
            const unsigned port=buf[1]+256u*buf[2];
            if(port==(service==1?0x5100:0x5201))
                publish(Text{service,buf[3]+256u*buf[4],title,artist});
        }
    }
    bool feed(const uint8_t* data,unsigned n){
        bool changed=false;
        for(unsigned i=0;i<n;++i){
            uint8_t c=data[i];
            if(c==126){
                if(sync && !esc && parse())changed=true;
                used=0;sync=true;esc=false;continue;
            }
            if(!sync)continue;
            if(!esc && c==125){esc=true;continue;}
            if(used==sizeof(buf)){sync=false;continue;}
            buf[used++]=esc?c^32:c;esc=false;
        }
        return changed;
    }
};
} // namespace hd_transport
