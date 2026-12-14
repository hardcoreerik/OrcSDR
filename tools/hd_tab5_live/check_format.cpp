#include "main/image_format.hpp"
#include <cstdio>
#include <cassert>
int main(){
    uint32_t h[3];
    static uint8_t bytes[65536];
    while(fread(h,1,sizeof h,stdin)==sizeof h){
        assert(h[1]<=sizeof bytes && fread(bytes,1,h[1],stdin)==h[1]);
        auto shape=hd_transport::inspect_image(bytes,h[1],h[0]);
        assert(bool(shape.width)==bool(h[2]));
        if(h[2])assert(shape.width==240 && shape.height==180);
    }
}
