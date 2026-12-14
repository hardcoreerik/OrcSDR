#pragma once
#include "transport.hpp"
#include <cstring>

namespace hd_transport {
// Fixed-channel SIG messages in the supported mode-zero P1 multiplex.
// Ignore partial blocks until the first flag. Commit a complete guide atomically.
struct Guide {
    char names[8][25]{};
    uint8_t type[8]{};
    uint16_t art_port[8]{},logo_port[8]{};
    unsigned services=0,images=0,logos=0;

    static bool valid_crc(const uint8_t* p,size_t n){
        uint16_t crc=0xffff;
        while(n--){
            crc^=*p++;
            for(unsigned j=0;j<8;++j)crc=(crc>>1)^((crc&1)?0x8408:0);
        }
        return crc==0xf0b8;
    }
    static uint32_t le32(const uint8_t* p){
        return read16(p)|(uint32_t(read16(p+2))<<16);
    }
    bool describe(const uint8_t* p,size_t n){
        int id=-1;
        while(n){
            const auto tag=*p++;--n;
            if((tag&0xf0)==0x40){
                if(n<3)return false;
                const unsigned number=read16(p);
                id=(tag==0x40 && number && number<=8)?int(number)-1:-1;
                p+=3;n-=3;
                continue;
            }
            if((tag&0xf0)!=0x60 || !n || !*p || *p>n)return false;
            const unsigned len=*p-1;
            ++p;--n;
            if(id>=0){
                if(tag==0x69){
                    if(len<1 || p[0]!=0)return false;
                    for(unsigned j=1;j<len && j<=24 && p[j];++j)
                        names[id][j-1]=p[j]>=32 && p[j]<127?char(p[j]):'?';
                }else if(tag==0x66){
                    if(len<11 || p[1]!=id)return false;
                    type[id]=p[2];
                    services|=1u<<id;
                }else if(tag==0x67){
                    if(len<12)return false;
                    const unsigned port=read16(p+1);
                    const auto mime=le32(p+8);
                    if(port && mime==0xbe4b7536u){images|=1u<<id;art_port[id]=port;}
                    if(port && mime==0xd9c72536u){logos|=1u<<id;logo_port[id]=port;}
                }
            }
            n-=len;p+=len;
        }
        return services!=0;
    }

    bool valid_layout(const uint8_t* tail,size_t size)const{
        // 18-byte control channel + width byte. Mode 0, one 82-byte
        // fixed subchannel. Its data may begin between block markers.
        if(!tail || size!=219)return false;
        // A corrupted width marker can only be tolerated once the current
        // tune has established the layout. Both inner CRCs remain mandatory.
        if(tail[218]!=0x99 && (!services || (tail[218]>>4)==(tail[218]&15)))return false;
        const auto* control=tail+200;
        if(control[0]!=126 || control[12]!=126 || !valid_crc(control+1,11) ||
           read16(control+2)!=0 || read16(control+4)!=82)return false;
        return true;
    }
    bool read(const uint8_t* tail,size_t size){
        if(!valid_layout(tail,size))return false;
        uint8_t packet[82];
        unsigned used=0;
        bool synced=false,escaped=false;
        for(unsigned j=118;j<200;++j){
            // A 259-byte block marker can interrupt even a single HDLC
            // message. No more than one can fit in this subchannel.
            if(j+4<=200 && le32(tail+j)==0x42e23a7du){j+=3;continue;}
            uint8_t b=tail[j];
            if(b==126){
                if(synced && !escaped && used>=7 && packet[0]==0x21 &&
                   read16(packet+1)==0x20 && valid_crc(packet,used)){
                    Guide candidate{};
                    if(!candidate.describe(packet+5,used-7))return false;
                    *this=candidate;
                    return true;
                }
                used=0;synced=true;escaped=false;
            }else if(synced){
                if(!escaped && b==125){escaped=true;continue;}
                packet[used++]=escaped?b^32:b;
                escaped=false;
            }
        }
        return false;
    }
};
}
