#pragma once
// The one place the HD receiver meets an audio decoder.
//
// HD_NO_CODEC builds contain no audio decoder at all: every packet that
// passes its CRC becomes one HDC frame of silence (2048 stereo samples at
// 44.1 kHz). Transport, erasure counting, holdover, buffering and status run
// exactly as in a codec build, so receiver work can be measured with our own
// code only. The other branch is a private bench adapter and is never built
// unless ORC_HD_CODEC names a local codec component.
#include <cstddef>
#include <cstdint>
#ifndef HD_NO_CODEC
#include "neaacdec.h"
#endif

namespace hd_codec {
struct Frame {
    const int16_t* pcm=nullptr;
    unsigned samples=0,channels=0,rate=0;
    bool error=false;
};

#ifdef HD_NO_CODEC
class Decoder {
public:
    bool open(){live=true;return true;}
    void close(){live=false;}
    explicit operator bool()const{return live;}
    const void* handle()const{return this;}
    Frame decode(const uint8_t*,size_t){
        static const int16_t silence[4096]{};
        return {silence,4096,2,44100,false};
    }
private:
    bool live=false;
};
#else
class Decoder {
public:
    bool open(){
        h=NeAACDecOpen();
        if(h && !NeAACDecInitHDC(&h))return true;
        close();
        return false;
    }
    void close(){if(h)NeAACDecClose(h);h=nullptr;}
    explicit operator bool()const{return h!=nullptr;}
    const void* handle()const{return h;}
    Frame decode(const uint8_t* data,size_t size){
        NeAACDecFrameInfo f{};
        auto* raw=static_cast<int16_t*>(NeAACDecDecode(h,&f,const_cast<uint8_t*>(data),size));
        return {raw,unsigned(f.samples),unsigned(f.channels),unsigned(f.samplerate),f.error!=0};
    }
private:
    NeAACDecHandle h=nullptr;
};
#endif
}
