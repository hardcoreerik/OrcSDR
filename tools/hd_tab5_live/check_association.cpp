#include "main/program_text.hpp"
#include <cassert>
using namespace hd_transport;
static bool tag(ProgramText& t,unsigned port,int mode,bool bad=false){
    uint8_t b[48]={0x21,uint8_t(port),uint8_t(port>>8),0,0,'I','D','3',3,0,0,0,0,0,12,
                   'T','I','T','2',0,0,0,2,0,0,0,'X',
                   'X','H','D','R',0,0,0,8,0,0,0x36,0x75,0x4b,0xbe,0,2,0x34,0x12};
    unsigned n=27;
    if(mode>=0){
        n=mode==1?43:45;
        b[14]=n-15;b[34]=n-37;b[41]=mode;b[42]=mode==1?0:2;
    }
    unsigned crc=65535;
    for(unsigned i=0;i<n;++i){
        crc^=b[i];
        for(int j=0;j<8;++j)crc=(crc>>1)^((crc&1)?0x8408:0);
    }
    b[n++]=uint8_t(~crc)^bad;b[n++]=uint8_t(~crc>>8);
    memcpy(t.buf,b,n);t.used=n;
    return t.parse();
}
int main(){
    ProgramText t{};
    t.reset(1,1);
    assert(tag(t,0x5100,0) && t.art_id==0x1234);
    assert(!tag(t,0x5201,-1) && t.art_id==0x1234);
    assert(!tag(t,0x5100,-1,true) && t.art_id==0x1234);
    assert(tag(t,0x5100,1) && t.art_id==-1);
    assert(tag(t,0x5100,0) && tag(t,0x5100,-1) && t.art_id==-1);
    assert(tag(t,0x5100,0) && tag(t,0x5100,3) && t.art_id==-1);
    for(unsigned i=3;i<=8;++i){
        t.reset(2,i);
        assert(tag(t,0x5200+i-1,0) && t.art_id==0x1234);
        assert(!tag(t,0x5201,0));
    }
    t.reset(2,2);
    assert(t.art_id==-1 && tag(t,0x5201,0) && t.art_id==0x1234);
}
