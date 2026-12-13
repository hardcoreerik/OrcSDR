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
};
struct Index {
    Service service[2];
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

inline Status parse(uint8_t* data,size_t size,Index& out){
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
    Index candidate{};
    size_t base=0;
    for(unsigned i=0;i<2;++i){
        if(base+96>dst) return Status::extent;
        const auto* h=data+base;
        if(!clean(h)) return Status::header;
        unsigned count=(h[12]>>1)&63;
        // Packet boundaries are independent for each service. A frame
        // may start or end exactly on an audio unit boundary.
        if((h[8]&63) || !(h[12]&128) || count<2 || count>63)return Status::profile;
        const unsigned ext=14+count*2;
        const unsigned first=unsigned(h[13])+1;
        if(base+first>=dst || ext+3>first)return Status::extent;
        if((h[ext]&0xfe)!=(0x90+i*2))return Status::profile;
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
            if(stop<=pos+1 || stop>dst) return Status::locator;
            if(!intact(data+pos,stop-pos)) return Status::crc;
            pos=stop;
        }
        base=pos;
    }
    if(dst-base!=219) return Status::extent;
    candidate.tail=uint16_t(base);
    out=candidate;
    return Status::ok;
}
}
