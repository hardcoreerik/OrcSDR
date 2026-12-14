#pragma once
#include "image_object.hpp"
namespace hd_transport {
// Preflight the container before M5GFX sees broadcast data. Pixel decoding
// is a separate check. Restrict this path to baseline JPEG and RGB(A) PNG.
struct Shape {
    unsigned width=0,height=0;
    bool allowed()const{return width && height && width<=512 && height<=512;}
};
inline Shape inspect_image(const uint8_t* p,size_t n,uint32_t mime){
    if(!p || n<12 || n>ImageObject::limit)return {};
    Shape shape{};
    auto big=[](const uint8_t* q){
        return (uint32_t(q[0])<<24)|(uint32_t(q[1])<<16)|(uint32_t(q[2])<<8)|q[3];
    };
    if(mime==ImageObject::png){
        if(memcmp(p,"\x89PNG\r\n\x1a\n",8))return {};
        bool pixels=false;
        for(size_t i=8;n-i>=12;){
            const auto len=big(p+i);
            if(len>n-i-12)return {};
            auto tag=p+i+4;
            auto data=tag+4;
            uint32_t crc=~0u;
            for(size_t j=0;j<len+4;++j){
                crc^=tag[j];
                for(int k=0;k<8;++k)crc=(crc>>1)^((crc&1)?0xedb88320u:0u);
            }
            if(~crc!=big(data+len))return {};
            if(i==8){
                if(len!=13 || memcmp(tag,"IHDR",4))return {};
                shape={big(data),big(data+4)};
                if(!shape.allowed() || data[8]!=8 || (data[9]!=2 && data[9]!=6) ||
                   data[10] || data[11] || data[12])return {};
            }else if(!memcmp(tag,"IDAT",4))pixels|=len!=0;
            else if(!memcmp(tag,"IEND",4))return pixels && !len && n-i==12?shape:Shape{};
            else if(!(tag[0]&32) || !memcmp(tag,"acTL",4))return {};
            i+=len+12;
        }
        return {};
    }
    if(mime!=ImageObject::jpeg || p[0]!=255 || p[1]!=216)return {};
    for(size_t i=2;n-i>=4;){
        if(p[i++]!=255)return {};
        const auto marker=p[i++];
        const size_t len=(p[i]<<8)|p[i+1];
        if(len<2 || len>n-i)return {};
        if(marker==192){
            if(shape.width || len<11 || p[i+2]!=8)return {};
            const unsigned channels=p[i+7];
            if((channels!=1 && channels!=3) || len!=8+3*channels)return {};
            shape={unsigned(p[i+5])*256+p[i+6],unsigned(p[i+3])*256+p[i+4]};
            if(!shape.allowed())return {};
        }else if(marker==218){
            if(!shape.allowed() || len<8 || len!=6u+2u*p[i+2] || n-i<=len+2)return {};
            for(i+=len;i<n;++i){
                if(p[i]!=255)continue;
                if(++i>=n)return {};
                if(p[i]==217)return i+1==n?shape:Shape{};
                if(p[i] && (p[i]<208 || p[i]>215))return {};
            }
            return {};
        }else if(marker!=196 && marker!=219 && marker!=221 && marker!=254 &&
                 (marker<224 || marker>239))return {};
        i+=len;
    }
    return {};
}
}
