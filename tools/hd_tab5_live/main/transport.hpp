#pragma once
#include <cstddef>
#include <cstdint>

// Standalone MP1 bench. Owner supplies a writable P1 frame, never shared IQ.
// Validate clean mode-zero headers only. Unsupported profiles fail closed.
namespace hd_transport {
constexpr size_t frame_size=18272, payload_size=frame_size-3;
enum class Status { ok, size, pci, header, profile, locator, crc, extent };
struct Service {
    uint16_t base,psd,first;
    uint8_t number,pdu,sequence,count;
    bool leading_fragment,trailing_fragment;
    uint64_t damaged=0;
};
struct Index {
    Service service[8];
    uint8_t count,mask,last;
    uint16_t tail;
};

inline uint16_t read16(const uint8_t* p){
    return uint16_t(p[0]) | (uint16_t(p[1])<<8);
}

inline bool clean(const uint8_t* header){
    for(unsigned root=1;root<=8;++root){
        unsigned value=0;
        for(int j=95;j>=0;--j){
            for(unsigned k=0;k<root;++k)
                value=(value<<1)^((value&128)?0x11d:0);
            value^=header[j];
        }
        if(value) return false;
    }
    return true;
}

// RS(96,88) over GF(256), polynomial 0x11d, roots alpha^1..alpha^8.
// header[j] is the coefficient of x^j. Correct up to four byte errors in
// place; the result is accepted only if every syndrome is zero afterwards.
namespace rs {
struct Field {
    uint8_t exp[512],log[256];
    Field(){
        unsigned v=1;
        for(unsigned i=0;i<255;++i){
            exp[i]=exp[i+255]=uint8_t(v);
            log[v]=uint8_t(i);
            v<<=1;
            if(v&256)v^=0x11d;
        }
        exp[510]=exp[511]=exp[0];
        log[0]=0;
    }
    uint8_t mul(uint8_t a,uint8_t b)const{return a&&b?exp[log[a]+log[b]]:0;}
    uint8_t div(uint8_t a,uint8_t b)const{return a?exp[log[a]+255-log[b]]:0;}
};
inline const Field& field(){static const Field f;return f;}
}

inline bool repair(uint8_t* header){
    constexpr int n=96,t=4;
    const auto& f=rs::field();
    uint8_t s[2*t];
    bool zero=true;
    for(int i=0;i<2*t;++i){
        uint8_t v=0;
        const uint8_t a=f.exp[i+1];
        for(int j=n-1;j>=0;--j)v=uint8_t(f.mul(v,a)^header[j]);
        s[i]=v;
        zero&=!v;
    }
    if(zero)return true;
    // Berlekamp-Massey.
    uint8_t lambda[2*t+1]{1},prior[2*t+1]{1},next[2*t+1];
    int degree=0,shift=1;
    uint8_t last=1;
    for(int k=0;k<2*t;++k){
        uint8_t d=s[k];
        for(int i=1;i<=degree;++i)d^=f.mul(lambda[i],s[k-i]);
        if(!d){++shift;continue;}
        const uint8_t scale=f.div(d,last);
        for(int i=0;i<=2*t;++i)next[i]=lambda[i];
        for(int i=0;i+shift<=2*t;++i)next[i+shift]^=f.mul(scale,prior[i]);
        if(2*degree<=k){
            for(int i=0;i<=2*t;++i)prior[i]=lambda[i];
            degree=k+1-degree;last=d;shift=1;
        }else ++shift;
        for(int i=0;i<=2*t;++i)lambda[i]=next[i];
    }
    if(degree>t)return false;
    for(int i=degree+1;i<=2*t;++i)if(lambda[i])return false;
    // Omega = S(x) * Lambda(x) mod x^2t, S(x)=s0 + s1 x + ...
    uint8_t omega[2*t]{};
    for(int i=0;i<2*t;++i)for(int j=0;j<=i && j<=degree;++j)omega[i]^=f.mul(lambda[j],s[i-j]);
    // Chien search over the 96 used positions, then Forney (first root 1).
    int positions[t],found=0;
    uint8_t values[t];
    for(int j=0;j<n;++j){
        const uint8_t inverse=f.exp[(255-j)%255];
        uint8_t v=0,p=1;
        for(int i=0;i<=degree;++i){v^=f.mul(lambda[i],p);p=f.mul(p,inverse);}
        if(v)continue;
        if(found==degree)return false;
        uint8_t num=0,den=0;p=1;
        for(int i=0;i<2*t;++i){num^=f.mul(omega[i],p);p=f.mul(p,inverse);}
        p=1;
        for(int i=1;i<=degree;i+=2){den^=f.mul(lambda[i],p);p=f.mul(p,f.mul(inverse,inverse));}
        if(!den)return false;
        positions[found]=j;values[found]=f.div(num,den);
        ++found;
    }
    if(found!=degree)return false;
    uint8_t fixed[n];
    for(int j=0;j<n;++j)fixed[j]=header[j];
    for(int i=0;i<found;++i)fixed[positions[i]]^=values[i];
    if(!clean(fixed))return false;
    for(int j=0;j<n;++j)header[j]=fixed[j];
    return true;
}

inline bool intact(const uint8_t* p,size_t n){
    uint8_t crc=255;
    for(size_t i=0;i<n;++i){
        crc^=p[i];
        for(int j=0;j<8;++j)
            crc=uint8_t((crc<<1)^((crc&128)?0x31:0));
    }
    return crc==0;
}

// Packet end is exclusive, including the CRC byte. Use only after parse succeeds.
inline size_t end(const uint8_t* data,const Service& s,unsigned j){
    return size_t(s.base)+1+read16(data+s.base+14+2*j);
}

// The fixed channel is anchored to the end of this multiplex. A short
// unused gap cannot carry another 96-byte service header. Never let a
// damaged final packet move the boundary or consume fixed-channel data.
inline bool valid_audio_end(size_t end,bool damaged_last){
    constexpr size_t fixed=payload_size-219;
    return end==fixed || (!damaged_last && end<fixed && fixed-end<96);
}

inline Status parse_compact(uint8_t* data,size_t dst,Index& out,bool allow_erasures){
    out={};
    if(!data || dst!=payload_size)return Status::size;
    constexpr size_t fixed=payload_size-219;
    Index candidate{};
    size_t base=0;
    while(base+96<=fixed){
        if(candidate.count==8)return Status::extent;
        auto* h=data+base;
        if(!repair(h)) return Status::header;
        unsigned count=(h[12]>>1)&63;
        // Packet boundaries are independent for each service. A frame
        // may start or end exactly on an audio unit boundary.
        if((h[8]&63) || !(h[12]&128) || count<2 || count>63)return Status::profile;
        const unsigned ext=14+count*2;
        const unsigned first=unsigned(h[13])+1;
        if(base+first>=fixed || ext+3>first)return Status::extent;
        if((h[ext]&0xf0)!=0x90)return Status::profile;
        const unsigned i=(h[ext]>>1)&7;
        if(candidate.mask&(1u<<i))return Status::profile;
        candidate.mask|=1u<<i;
        candidate.last=i;
        ++candidate.count;
        unsigned type=ext+1+2*(h[ext]&1);
        if(type+2>first || (h[type]&0xfe)!=0xa0)return Status::profile;
        auto& s=candidate.service[i];
        s.leading_fragment=h[11]&2;
        s.trailing_fragment=h[11]&4;
        s.base=uint16_t(base);
        s.psd=uint16_t(base+type+2);
        s.first=uint16_t(base+h[13]+1);
        s.number=uint8_t(i+1);
        s.pdu=uint8_t((h[8]>>6)|((h[9]&1)<<2));
        s.sequence=uint8_t((h[11]>>3)|((h[12]&1)<<5));
        s.count=uint8_t(count);
        size_t pos=s.first;
        for(unsigned j=0;j<count;++j){
            const size_t stop=end(data,s,j);
            if(stop<=pos+1 || stop>fixed) return Status::locator;
            if(!intact(data+pos,stop-pos)){
                if(!allow_erasures)return Status::crc;
                s.damaged|=uint64_t(1)<<j;
            }
            pos=stop;
        }
        base=pos;
    }
    if(!candidate.count)return Status::extent;
    const auto& last=candidate.service[candidate.last];
    if(!valid_audio_end(base,(last.damaged>>(last.count-1))&1))return Status::extent;
    candidate.tail=uint16_t(payload_size-219);
    out=candidate;
    return Status::ok;
}

inline Status parse(uint8_t* data,size_t size,Index& out,bool allow_erasures=false){
    out={};
    if(!data || size!=frame_size) return Status::size;
    constexpr size_t start=116176/8,stride=1248/8;
    uint32_t pci=0;
    for(size_t i=0;i<24;++i) pci=(pci<<1)|(data[start+i*stride]>>7);
    if(pci!=0xe3634c) return Status::pci;
    // PCI bits are all byte MSBs. Compact the suffix in place, writing strictly
    // behind the read cursor. From this point the input is consumed on failure too.
    size_t dst=start,next=start;
    unsigned bits=0,value=0;
    for(size_t i=start;i<size;++i){
        if(i==next && next<start+24*stride){
            value=(value<<7)|(data[i]&127);
            bits+=7;
            next+=stride;
        } else {
            value=(value<<8)|data[i];
            bits+=8;
        }
        if(bits>=8){
            bits-=8;
            data[dst++]=uint8_t(value>>bits);
            value&=(1u<<bits)-1;
        }
    }
    if(dst!=payload_size || bits) return Status::size;
    return parse_compact(data,dst,out,allow_erasures);
}
}
