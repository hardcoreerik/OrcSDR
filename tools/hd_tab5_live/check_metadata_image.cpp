// Synthetic regressions for artwork freshness. No broadcast data.
#include "main/program_image.hpp"
#include <cstdio>
using namespace hd_transport;

static int failures=0;
#define CHECK(x) do{if(!(x)){std::printf("FAIL line %d: %s\n",__LINE__,#x);++failures;}}while(0)

static uint8_t packet[24+256];
// Fragment `seq` of a `total`-byte JPEG object. Fragment 0 carries the object header.
static size_t fragment(unsigned lot,unsigned seq,unsigned total,uint8_t fill){
    memset(packet,0,sizeof packet);
    auto put=[](unsigned at,uint32_t x){for(int i=0;i<4;++i)packet[at+i]=uint8_t(x>>(8*i));};
    const unsigned header=seq?8:24,left=total-seq*256,body=left<256?left:256;
    packet[0]=uint8_t(header);packet[2]=uint8_t(lot);packet[3]=uint8_t(lot>>8);
    put(4,seq);
    if(!seq){put(8,1);put(16,total);put(20,ImageObject::jpeg);}
    memset(packet+header,fill,body);
    return header+body;
}

int main(){
    static uint8_t data[4096];
    Guide guide{};
    guide.art_port[0]=0x1234;
    auto feed=[&](ProgramImage& image,uint32_t now,unsigned seq,unsigned total){
        const auto n=fragment(7,seq,total,uint8_t(seq+1));
        image.receive(data,sizeof data,now,0x1234,packet,n);
    };
    { // A finished cover stays while the song still points at it.
        ProgramImage image{};
        image.select(guide,1,7,1000);
        feed(image,1000,0,512);feed(image,2000,1,512);
        CHECK(image.complete_bytes()==512);
        image.select(guide,1,7,1000+90000);
        CHECK(image.complete_bytes()==512);
        image.select(guide,1,7,1000+600000);
        CHECK(image.complete_bytes()==512);
        // Bounded all the same: a reused object ID cannot pin old art forever.
        image.select(guide,1,7,2000+ImageObject::complete_ms);
        CHECK(!image.complete_bytes());
    }
    { // A slow object that keeps making progress is not thrown away mid-way.
        ProgramImage image{};
        image.select(guide,1,7,0);
        for(unsigned seq=0;seq<4;++seq){
            const uint32_t now=seq*60000;
            image.select(guide,1,7,now);
            feed(image,now,seq,1024);
        }
        CHECK(image.complete_bytes()==1024);
    }
    { // A stalled partial still expires; duplicates are not progress.
        ProgramImage image{};
        image.select(guide,1,7,0);
        feed(image,0,0,768);
        feed(image,60000,0,768);
        image.select(guide,1,7,60000);
        CHECK(image.object.size==768);
        image.select(guide,1,7,ImageObject::idle_ms);
        CHECK(!image.object.size);
    }
    { // Millisecond counter wrap must not expire a fresh object.
        ProgramImage image{};
        const uint32_t start=0xffffff00u;
        image.select(guide,1,7,start);
        feed(image,start,0,512);feed(image,start+1000,1,512);
        image.select(guide,1,7,start+2000);
        CHECK(image.complete_bytes()==512);
    }
    { // Another title, service or session clears at once.
        ProgramImage image{};
        image.select(guide,1,7,0);
        feed(image,0,0,256);
        CHECK(image.complete_bytes()==256);
        image.select(guide,1,8,1);
        CHECK(!image.complete_bytes());
    }
    { // Station logo: advertised port only, one object, never expires once whole.
        Guide g{};
        g.logo_port[0]=0x2000;g.logo_port[1]=0x2001;g.art_port[0]=0x1234;
        ProgramLogo logo{};
        logo.select(g,1,0);
        auto give=[&](uint32_t now,uint16_t channel,unsigned lot,unsigned seq,unsigned total){
            const auto n=fragment(lot,seq,total,uint8_t(lot+seq));
            logo.receive(data,sizeof data,now,channel,packet,n);
        };
        give(0,0x1234,9,0,256);
        CHECK(!logo.object.size);                 // the song-art port is not a logo
        give(0,0x2000,9,1,512);
        CHECK(!logo.object.size);                 // cannot start without the header
        give(0,0x2000,9,0,512);
        give(1,0x2000,10,0,256);                  // another object in the carousel
        CHECK(logo.object.id==9 && !logo.complete_bytes());
        give(2,0x2000,9,1,512);
        CHECK(logo.complete_bytes()==512 && data[0]==9 && data[256]==10);
        give(3,0x2000,10,0,256);
        CHECK(logo.object.id==9 && data[0]==9);   // a shown buffer is not rewritten
        logo.select(g,1,3+10*ImageObject::complete_ms);
        CHECK(logo.complete_bytes()==512);
        logo.select(Guide{},1,4);
        CHECK(logo.complete_bytes()==512);        // guide briefly missing
        logo.select(g,2,5);
        CHECK(!logo.complete_bytes() && logo.accepts(0x2001) && !logo.accepts(0x2000));
        // A stalled partial frees the slot for the next object.
        give(5,0x2001,11,0,512);
        logo.select(g,2,5+ImageObject::idle_ms);
        CHECK(!logo.object.size);
        logo.select(Guide{},3,6);
        CHECK(!logo.accepts(0x2001));             // no advertised logo for HD3
    }
    if(!failures)std::printf("check_metadata_image: all passed\n");
    return failures?1:0;
}
