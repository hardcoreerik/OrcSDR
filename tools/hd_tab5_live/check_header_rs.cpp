// RS(96,88) header repair: every pattern of up to four byte errors is fixed,
// heavier damage is rejected or, rarely, miscorrected into another codeword.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <random>
#include "main/transport.hpp"
using namespace hd_transport;

int main(){
    const auto& f=rs::field();
    // Generator g(x) = prod (x - alpha^i), i = 1..8.
    uint8_t g[9]{1};
    for(int i=1;i<=8;++i){
        uint8_t next[9]{};
        for(int j=0;j<=8;++j){
            if(j)next[j]^=g[j-1];
            next[j]^=f.mul(g[j],f.exp[i]);
        }
        std::memcpy(g,next,9);
    }
    std::mt19937 rng(96);
    auto codeword=[&](uint8_t* c){
        uint8_t m[88];
        for(auto& v:m)v=uint8_t(rng());
        std::memset(c,0,96);
        for(int i=0;i<88;++i)for(int j=0;j<=8;++j)c[i+j]^=f.mul(m[i],g[j]);
        assert(clean(c));
    };
    for(int errors=0;errors<=4;++errors){
        for(int trial=0;trial<20000;++trial){
            uint8_t c[96],r[96];
            codeword(c);
            std::memcpy(r,c,96);
            int used[4];
            for(int e=0;e<errors;++e){
                int at;
                bool again;
                do{at=int(rng()%96);again=false;for(int k=0;k<e;++k)again|=used[k]==at;}while(again);
                used[e]=at;
                r[at]^=uint8_t(1+rng()%255);
            }
            assert(repair(r));
            assert(!std::memcmp(r,c,96));
        }
    }
    unsigned rejected=0,wrong=0,total=0;
    for(int errors=5;errors<=12;++errors)for(int trial=0;trial<20000;++trial){
        uint8_t c[96],r[96];
        codeword(c);
        std::memcpy(r,c,96);
        for(int e=0;e<errors;++e)r[rng()%96]^=uint8_t(1+rng()%255);
        if(clean(r))continue;
        ++total;
        if(!repair(r))++rejected;
        else{assert(clean(r));wrong+=std::memcmp(r,c,96)!=0;}
    }
    std::printf("header RS PASS: 0-4 errors corrected 100000/100000; 5-12 errors rejected %u/%u, miscorrected %u\n",
        rejected,total,wrong);
}
