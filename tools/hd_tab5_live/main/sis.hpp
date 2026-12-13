#pragma once
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>

// MP1 only, using the indexing, pilot model and CRC in tools/hd_pids.py.
namespace sis {
using Z=std::complex<float>;
struct Word {
    uint8_t bytes[10]{};
    unsigned field(int start,int count) const {
        unsigned v=0;
        for(int i=start;i<start+count;++i)
            v=v*2+((bytes[i/8]>>(7-i%8))&1);
        return v;
    }
    bool valid() const {
        unsigned reg=0;
        for(int i=67;i>=-16;--i){
            reg=reg*2+(i>=0?field(i,1):0);
            if(reg&65536) reg^=0x1080b;
        }
        unsigned crc=0;
        for(int i=0;i<16;++i) crc=crc*2+((reg>>i)&1);
        return ((crc^0x955)&4095)==field(68,12);
    }
};
struct Info {
    Word word;
    int side=-1;
    char name[8]{};
    unsigned facility=0;
    char country[3]{};
    unsigned services=0,restricted=0;
    uint8_t type[8]{},sound[8]{};
};

struct Directory {
    struct Entry { unsigned key=0,seen=0; bool confirmed=false; } programs[8];
    char station[8]{};
    void update(unsigned serial,Info& info){
        if(!info.name[0] || std::strcmp(station,info.name)!=0){
            *this={};
            std::memcpy(station,info.name,sizeof(station));
        }
        if(!station[0]) return;
        const auto& w=info.word;
        unsigned mask=0,conflict=0;
        unsigned candidates[8]{};
        if(info.side>=0 && !w.field(0,1)){
            for(int pos=2;pos<=(w.field(1,1)?33:2);pos+=31){
                if(w.field(pos,4)!=6) break;
                const int at=pos+4;
                unsigned p=w.field(at+3,6);
                if(p>=8 || w.field(at,2) || w.field(at+17,5)) continue;
                unsigned key=w.field(at,27);
                if((mask&(1u<<p)) && candidates[p]!=key) conflict=1;
                mask|=1u<<p;
                candidates[p]=key;
            }
        }
        for(int p=0;p<8;++p){
            auto& entry=programs[p];
            const unsigned bit=1u<<p;
            if(!conflict && (mask&bit)){
                bool repeated=entry.seen && serial>entry.seen && serial-entry.seen<=16 &&
                    entry.key==candidates[p];
                entry={candidates[p],serial,repeated};
            }else if(serial-entry.seen>=16) entry={};
            if(entry.confirmed){
                info.services|=bit;
                if((entry.key>>24)&1) info.restricted|=bit;
                info.type[p]=(entry.key>>10)&255;
                info.sound[p]=entry.key&31;
            }
        }
    }
};

struct Decoder {
    static constexpr int symbol=2160, block=32*symbol, frame=16*block;
    struct Soft {
        int tag=-1;
        unsigned mask=0;
        float m[2][200];
    } soft[2];
    Directory directory;
    Z correction[191];
    uint64_t decisions[80];
    float score[2][64];
    int epoch=-1,offset=0,last_side=-1;
    unsigned name_seen=0,id_seen=0,name_key=0,id_key=0;
    bool name_ok=false,id_ok=false;

    void clear(){
        for(auto& s:soft){s.tag=-1;s.mask=0;}
        directory={};
        epoch=last_side=-1;
        name_seen=id_seen=0;
        name_ok=id_ok=false;
    }
    void init(){
        clear();
        for(int i=0;i<=190;++i)
            correction[i]=std::polar(1.f,float(-2*3.141592653589793*56*(356+i)/2048));
    }
    static int parity(unsigned v){
        v^=v>>16;v^=v>>8;v^=v>>4;v^=v>>2;v^=v>>1;
        return v&1;
    }
    bool decode(const float* m,Word& word){
        std::fill_n(score[0],64,0.f);
        for(int step=0;step<160;++step){
            const int i=step%80;
            const float* p=m+5*(i/2)+3*(i&1);
            const float a=p[0],b=p[1],c=(i&1)?0:p[2];
            const auto* in=score[step&1];
            auto* out=score[1-(step&1)];
            uint64_t bits=0;
            for(unsigned k=0;k<32;++k){
                const unsigned v=k*2;
                const float g=(parity(v&0133)?a:-a)+(parity(v&0171)?b:-b)+(parity(v&0165)?c:-c);
                const float l=in[v],r=in[v+1];
                out[k]=std::max(l+g,r-g);
                out[k+32]=std::max(l-g,r+g);
                if(step>=80){
                    bits|=uint64_t(r-g>l+g)<<k;
                    bits|=uint64_t(r+g>l-g)<<(k+32);
                }
            }
            if(step>=80) decisions[i]=bits;
        }
        unsigned state=std::max_element(score[0],score[0]+64)-score[0];
        const unsigned end=state;
        word={};
        for(int i=79;i>=0;--i){
            word.bytes[i/8]|=(state>>5)<<(i%8);
            state=(state*2+((decisions[i]>>state)&1))%64;
        }
        if(state!=end) return false;
        unsigned seed=1023;
        for(int i=0;i<80;++i){
            const unsigned bit=(seed^(seed>>9))&1;
            word.bytes[i/8]^=bit<<(i%8);
            seed=(seed>>1)|(bit<<10);
        }
        return word.valid();
    }
    static int sign(int bin,int row,int count){
        const int id=((std::abs(bin)-356)/19)%4;
        unsigned mask=(1u<<1)|(1u<<2)|(1u<<5)|(1u<<9)|(1u<<21)|(1u<<22)|(1u<<23)|(1u<<30);
        mask|=(id>>1)<<10|(id&1)<<11|parity(id)<<13|parity(count)<<20;
        for(int b=0;b<4;++b) mask|=((count>>b)&1)<<(19-b);
        return parity(mask&(~0u>>(31-row)))?1:-1;
    }
    void collect(int guard,const Z* bins,float residual,float predicted){
        if(epoch<0) return;
        offset=std::lround((predicted-residual)*(2048.f/744187.5f));
        if(std::abs(offset)>8) return;
        const int delta=guard-epoch+frame;
        const int absolute=(delta+symbol/2)/symbol;
        if(std::abs(delta-absolute*symbol)>24) return;
        const int row=absolute%32,count=absolute/32%16;
        constexpr int positions[]={18,29,8,19,30,9,20,31,10,21};
        constexpr int cols[]={1,12,23,34,9,20,31,6,17,28};
        int i=0;
        while(i<10 && positions[i]!=row) ++i;
        if(i==10) return;
        auto& s=soft[count%2];
        if(s.tag!=count){s.tag=count;s.mask=0;}
        s.mask|=1u<<i;
        const int gap=1+cols[i]/2;
        const float f=gap/19.f;
        for(int side=0;side<2;++side){
            auto read=[&](int bin){
                const int k=side?bin:-bin;
                Z v=bins[(k+offset+2048)%2048];
                if(!side) v=std::conj(v);
                const auto rot=correction[std::abs(bin)-356];
                return v*(bin>0?rot:std::conj(rot));
            };
            constexpr int order[]={5,1,9,3,7,4,8,0,6,2};
            for(int j=0;j<20;++j){
                int partition=2*order[j%10]+j/10;
                int lo=partition<10?-546+19*partition:356+19*(partition-10);
                Z a=read(lo)*float(sign(lo,row,count));
                Z b=read(lo+19)*float(sign(lo+19,row,count));
                Z gain=(a*(1-f)+b*f)*Z(.5f,-.5f);
                Z point=read(lo+gap)*std::conj(gain);
                s.m[side][20*i+j]=(cols[i]&1)?point.imag():point.real();
            }
        }
    }

    void update(unsigned serial,int side,const Word& word,Info& out){
        if(side>=0 && side!=last_side){
            directory={};name_ok=id_ok=false;name_seen=id_seen=0;last_side=side;
        }

        if(side>=0 && !word.field(0,1)){
            const bool name=word.field(2,4)==1;
            if(name && word.field(26,2)<2){
                const unsigned key=word.field(6,22);
                name_ok=name_seen && serial-name_seen<=16 && key==name_key;
                name_key=key;name_seen=serial;
            }
            const int pos=name && word.field(1,1)?28:2;
            if(word.field(pos,4)==0 && !word.field(pos+14,3)){
                const unsigned key=word.field(pos+4,32);
                id_ok=id_seen && serial-id_seen<=16 && key==id_key;
                id_key=key;id_seen=serial;
            }
        }
        if(serial-name_seen>=16){name_ok=false;name_seen=0;}
        if(serial-id_seen>=16){id_ok=false;id_seen=0;}
        if(name_ok){
            for(int j=0;j<4;++j){
                unsigned ch=(name_key>>(17-5*j))&31;
                if(ch>=26){out.name[0]=0;return;}
                out.name[j]='A'+ch;
            }
            if(name_key&1) std::memcpy(out.name+4,"-FM",4);
        }
        if(id_ok && (id_key>>27)<26 && ((id_key>>22)&31)<26){
            out.country[0]='A'+(id_key>>27);
            out.country[1]='A'+((id_key>>22)&31);
            out.facility=id_key&0x7ffff;
        }
    }

    Info finish(int end,int current,bool locked){
        Info out;
        if(!locked){clear();epoch=current;return out;}
        epoch=current;
        const int count=((end+32-current+frame)/block+15)%16;
        auto& s=soft[count%2];
        if(s.tag==count && s.mask==1023){
            Word w[2];
            const bool a=decode(s.m[0],w[0]),b=decode(s.m[1],w[1]);
            if(a!=b){out.side=b?1:0;out.word=w[out.side];}
            s.mask=0;
        }
        update(end/block,out.side,out.word,out);
        directory.update(end/block,out);
        return out;
    }
};
} // namespace sis
