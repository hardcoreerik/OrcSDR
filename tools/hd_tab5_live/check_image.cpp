#include "main/image_object.hpp"
#include <cassert>
using Image=hd_transport::ImageObject;
using Result=Image::Result;
int main(){
    Image a;
    uint8_t bytes[514]{},packet[280]{};
    auto put=[&](unsigned at,uint32_t x){
        for(unsigned i=0;i<4;++i)packet[at+i]=uint8_t(x>>(8*i));
    };
    packet[0]=24;packet[2]=3;
    put(8,1);put(16,513);put(20,Image::jpeg);
    auto feed=[&](unsigned n){return a.push(bytes,513,1,50,8,3,packet,n);};
    for(unsigned n=0;n<280;++n)assert(feed(n)==Result::ignored);
    put(16,65537);assert(feed(280)==Result::ignored);
    put(16,513);put(4,0xffffffff);assert(feed(280)==Result::ignored);
    put(4,0);packet[24]=1;
    assert(feed(280)==Result::partial && a.remaining==2);
    assert(feed(280)==Result::ignored && a.remaining==2);
    packet[24]=2;assert(feed(280)==Result::conflict && !a.size);
    put(20,Image::png);assert(feed(280)==Result::partial);
    packet[0]=8;put(4,2);packet[8]=3;
    assert(feed(10)==Result::ignored);
    assert(feed(9)==Result::partial);
    put(4,1);packet[8]=4;
    assert(a.push(bytes,513,1,50,9,3,packet,264)==Result::ignored);
    assert(a.push(bytes,513,1,50,8,4,packet,264)==Result::ignored);
    assert(feed(264)==Result::complete && a.mime==Image::png);
    assert(bytes[0]==2 && bytes[256]==4 && bytes[512]==3 && !bytes[513]);
    a.age(1,90050);assert(a.size==513); // finished art outlives the partial limit
    a.age(1,50+Image::complete_ms);assert(!a.size && feed(264)==Result::ignored);
    packet[0]=24;put(4,0);put(8,1);assert(feed(280)==Result::partial);
    a.age(2,51);assert(!a.size);
}
