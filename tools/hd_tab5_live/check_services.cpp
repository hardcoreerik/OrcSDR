#include "main/transport.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace hd_transport;

// Synthetic compacted P1 multiplex. No audio or captured RF data.
static uint8_t payload[payload_size];
static unsigned gf(unsigned a,unsigned b){
    unsigned r=0;
    while(b){
        if(b&1)r^=a;
        a=(a<<1)^((a&128)?0x11d:0);b>>=1;
    }
    return r;
}
static void parity(uint8_t* p){
    unsigned poly[9]={1};
    for(unsigned root=1;root<=8;++root){
        for(int i=root;i>=0;--i)
            poly[i]=(i?poly[i-1]:0)^gf(poly[i],root==8?0x1d:1u<<root);
    }
    uint8_t tmp[96]{};
    memcpy(tmp+8,p+8,88);
    for(int i=95;i>=8;--i){
        const unsigned c=tmp[i];
        for(int k=0;k<=8;++k)tmp[i-8+k]^=gf(c,poly[k]);
    }
    memcpy(p,tmp,8);
    assert(clean(p));
}
static void build(unsigned services){
    memset(payload,0,sizeof payload);
    constexpr size_t total=payload_size-219;
    for(unsigned i=0;i<services;++i){
        const size_t begin=i*total/services, length=(i+1)*total/services-begin;
        auto* p=payload+begin;
        p[12]=0x84;p[13]=95;p[18]=0x90+2*i;p[19]=0xa0;
        for(unsigned j=0;j<2;++j){
            const size_t end=j?length:length/2;
            p[14+2*j]=uint8_t(end-1);p[15+2*j]=uint8_t((end-1)>>8);
            p[j?length/2:96]=255; // initial CRC value, then all zeros
        }
        parity(p);
    }
}
int main(){
    Index idx{};
    for(unsigned n=1;n<=8;++n){
        build(n);
        assert(parse_compact(payload,payload_size,idx,false)==Status::ok);
        assert(idx.count==n && idx.mask==((1u<<n)-1));
        assert(idx.service[n-1].number==n);
        assert(idx.tail==payload_size-219);
        payload[96]^=1;
        assert(parse_compact(payload,payload_size,idx,false)==Status::crc && !idx.mask);
    }
    build(3);
    payload[18]=0x92;parity(payload);
    assert(parse_compact(payload,payload_size,idx,false)==Status::profile && !idx.mask);
    build(9);
    assert(parse_compact(payload,payload_size,idx,false)!=Status::ok && !idx.mask);
    puts("PASS synthetic one to eight services, CRC, duplicate and excess service rejection");
}
