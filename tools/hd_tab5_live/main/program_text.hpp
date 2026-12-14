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
    char title[65]{},artist[65]{},album[65]{},genre[65]{};
    static unsigned size32(const uint8_t* p,unsigned bits){
        unsigned n=0;
        for(int i=0;i<4;++i)n=(n<<bits)|p[i];
        return n;
    }
    static unsigned psd_port(unsigned number){
        return number==1?0x5100:number>=2 && number<=8?0x5200+number-1:0;
    }
    // The panel font draws ASCII, so fold what it can to the plain letter.
    static char plain(uint32_t c){
        if(c>=32 && c<127)return char(c);
        if(c>=0xc0 && c<=0xff){
            constexpr char fold[]="AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
            return fold[c-0xc0];
        }
        if(c==0x2018 || c==0x2019)return '\'';
        if(c==0x201c || c==0x201d)return '"';
        if(c==0x2013 || c==0x2014)return '-';
        return '?';
    }
    // ID3 text: 0 ISO-8859-1, 1 UTF-16 with BOM, 2 UTF-16BE, 3 UTF-8. Writes at
    // most 64 characters into a zeroed 65-byte field and stops at a terminator.
    static void decode_text(char* dst,unsigned encoding,const uint8_t* p,unsigned n){
        unsigned out=0,i=0;
        bool big=encoding==2;
        if(encoding==1 && n>=2){
            if(p[0]==0xfe && p[1]==0xff){big=true;i=2;}
            else if(p[0]==0xff && p[1]==0xfe)i=2;
        }
        while(out<64 && i<n){
            uint32_t c;
            if(encoding==1 || encoding==2){
                if(n-i<2)break;
                c=big?(p[i]<<8)|p[i+1]:(p[i+1]<<8)|p[i];
                i+=2;
                if(c>=0xdc00 && c<=0xdfff)continue; // one '?' per surrogate pair
            }else{
                c=p[i++];
                if(encoding==3 && c>=0x80){
                    const unsigned more=c>=0xf0 && c<=0xf4?3:c>=0xe0 && c<0xf0?2:c>=0xc2 && c<0xe0?1:0;
                    c&=more==3?7:more==2?15:31;
                    unsigned got=0;
                    while(got<more && i<n && (p[i]&0xc0)==0x80){c=(c<<6)|(p[i++]&63);++got;}
                    if(!more || got!=more)c=0xfffd;
                }
            }
            if(!c)break;
            dst[out++]=plain(c);
        }
    }
    int art_id=-1;
    bool parse(){
        if(used<17 || buf[0]!=0x21 || memcmp(buf+5,"ID3",3))return false;
        // Reject unrelated ports before committing either text or artwork.
        if(service && (service>8 || read16(buf+1)!=psd_port(service)))return false;
        int image=-1;
        bool association=false;
        uint16_t crc=65535;
        for(unsigned i=0;i<used;++i){
            crc^=buf[i];
            for(int j=0;j<8;++j)crc=(crc>>1)^((crc&1)?0x8408:0);
        }
        if(crc!=0xf0b8 || (buf[8]!=3 && buf[8]!=4) || buf[10])return false;
        for(unsigned j=11;j<15;++j)if(buf[j]&128)return false;
        const unsigned n=size32(buf+11,7);
        if(n>used-17)return false;
        char t[65]{},a[65]{},l[65]{},g[65]{};
        for(unsigned i=15;i+10<=15+n && buf[i];){
            if(buf[8]==4)for(unsigned j=i+4;j<i+8;++j)if(buf[j]&128)return false;
            const unsigned len=size32(buf+i+4,buf[8]==4?7:8);
            if(!len || len>15+n-i-10)return false;
            auto* dst=!memcmp(buf+i,"TIT2",4)?t:!memcmp(buf+i,"TPE1",4)?a:!memcmp(buf+i,"TALB",4)?l:!memcmp(buf+i,"TCON",4)?g:nullptr;
            if(!memcmp(buf+i,"XHDR",4)){
                const auto* p=buf+i+10;
                // Only accept an unambiguous program image association.
                image=-1;
                if(!association && len==8 && !buf[i+8] && !buf[i+9] &&
                   read16(p)==0x7536 && read16(p+2)==0xbe4b &&
                   p[4]==0 && p[5]==2)image=read16(p+6);
                association=true;
            }
            i+=10;
            if(dst && buf[i]<=3)decode_text(dst,buf[i],buf+i+1,len-1);
            i+=len;
        }
        if(!*t && !*a && !*l && !*g)return false;
        art_id=image;
        strcpy(title,t);strcpy(artist,a);strcpy(album,l);strcpy(genre,g);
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
            if(port && port==psd_port(service))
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
