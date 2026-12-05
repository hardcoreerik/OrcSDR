// SPDX-License-Identifier: AGPL-3.0-or-later
// Host-only replay of known-clear lab-generated IQ. No RF or hardware.
#include "orcsdr_nxdn/decoder.hpp"
#include "orcsdr_nxdn/frontend.hpp"
#include "voice_gate.hpp"
#include "orcsdr_vocoder.h"
#include "dv_channelizer.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <system_error>
using namespace orcsdr::nxdn;
struct Replay {
    explicit Replay(Mode m):decoder(m){}
    Decoder decoder;
    voice::Gate gate;
    orc_vocoder vocoder{};
    std::FILE* params=nullptr;
    std::FILE* pcm=nullptr;
    unsigned frames=0,valid=0,qualified=0,rejected=0,c0=0,total=0,nonzero=0;
    uint32_t epoch=0;
    bool failed=false;
};
void observe(const FrameObservation& f,void* arg) noexcept {
    auto& r=*static_cast<Replay*>(arg);
    ++r.frames;r.valid+=f.sacch_crc_valid;
    const auto out=r.gate.consume(f,1);
    if(!out.count)return;
    if(out.call.privacy!=voice::Privacy::clear){r.failed=true;return;}
    if(r.epoch!=out.call_epoch){orc_vocoder_reset(&r.vocoder);r.epoch=out.call_epoch;}
    for(unsigned j=0;j<out.count;++j){
        ++r.qualified;
        uint8_t bits[49]{};
        int c0=0,total=0;
        const auto& wire=out.frames[j];
        if(!orc_vocoder_ambe72_parameters(wire.data(),ORC_PRIVACY_CLEAR,bits,&c0,&total)){
            ++r.rejected;orc_vocoder_reset(&r.vocoder);continue;
        }
        r.c0+=c0;r.total+=total;
        for(auto b:bits)if(std::fputc('0'+b,r.params)==EOF)r.failed=true;
        if(std::fputc('\n',r.params)==EOF)r.failed=true;
        int16_t pcm[160]{};orc_vocoder_result vr{};
        if(!orc_vocoder_dmr(&r.vocoder,wire.data(),ORC_PRIVACY_CLEAR,pcm,&vr)){r.failed=true;continue;}
        bool sound=false;
        for(auto x:pcm){sound|=x!=0;auto u=static_cast<uint16_t>(x);
            if(std::fputc(u&255,r.pcm)==EOF||std::fputc(u>>8,r.pcm)==EOF)r.failed=true;}
        r.nonzero+=sound;
    }
}
void symbol(uint8_t d,void* arg) noexcept {
    auto& r=*static_cast<Replay*>(arg);
    if(!r.decoder.feed(&d,1,nullptr,nullptr,observe,arg))r.failed=true;
}
float sample(const unsigned char* p){
    unsigned u=p[0]|(unsigned(p[1])<<8);
    return float(u>=32768?int(u)-65536:int(u))/32768.0f;
}
bool same_file(const char* a,const char* b){
    std::error_code ec;
    if(std::filesystem::equivalent(a,b,ec))return true;
    const auto x=std::filesystem::weakly_canonical(a,ec);
    const auto y=std::filesystem::weakly_canonical(b,ec);
    return !x.empty()&&x==y;
}
int main(int argc,char** argv){
    if(argc!=7)return 2;
    if(std::strcmp(argv[1],"48")&&std::strcmp(argv[1],"96"))return 2;
    const Mode m=!std::strcmp(argv[1],"48")?Mode::nxdn48:Mode::nxdn96;
    const auto chunk=std::strtoul(argv[5],nullptr,10);
    const bool compact=!std::strcmp(argv[6],"compact");
    if(!chunk||chunk>4096||(!compact&&std::strcmp(argv[6],"full")))return 2;
    Replay r(m);orc_vocoder_reset(&r.vocoder);std::srand(1);
    if(same_file(argv[2],argv[3])||same_file(argv[2],argv[4])||same_file(argv[3],argv[4]))return 2;
    auto* in=std::fopen(argv[2],"rb");
    if(!in)return 2;                         // before any output is created or emptied
    r.params=std::fopen(argv[3],"wb");r.pcm=std::fopen(argv[4],"wb");
    if(!r.params||!r.pcm)return 2;
    Frontend front(m);
    CompactFrontend half(m,m==Mode::nxdn48?24000:48000);
    orcsdr::dv::Decimator2 dec;
    std::array<unsigned char,4096*4> bytes{};
    std::array<IQSample,4096> iq{};
    std::array<orcsdr::dv::Iq48,4096> di{};
    std::array<orcsdr::dv::Iq48,2049> dout{};
    std::array<IQSample,2049> hiq{};
    while(auto n=std::fread(bytes.data(),1,chunk*4,in)){
        if(n%4)return 2;
        for(size_t i=0;i<n/4;++i)iq[i]={sample(bytes.data()+4*i),sample(bytes.data()+4*i+2)};
        if(compact&&m==Mode::nxdn48){
            for(size_t i=0;i<n/4;++i)di[i]={iq[i].re,iq[i].im};
            const auto k=dec.process(di.data(),n/4,dout.data(),dout.size());
            for(size_t i=0;i<k;++i)hiq[i]={dout[i].re,dout[i].im};
            if(!half.feed(hiq.data(),k,symbol,&r))return 2;
        }else if(compact){
            if(!half.feed(iq.data(),n/4,symbol,&r))return 2;
        }else if(!front.feed(iq.data(),n/4,symbol,&r))return 2;
    }
    if(std::ferror(in))return 2;
    std::fclose(in);
    if(std::fclose(r.params)||std::fclose(r.pcm))return 2;
    std::printf("frames=%u valid=%u qualified=%u rejected=%u c0=%u total=%u nonzero=%u facch_ok=%u facch_bad=%u\n",r.frames,r.valid,r.qualified,r.rejected,r.c0,r.total,r.nonzero,r.gate.stats().facch_ok,r.gate.stats().facch_bad);
    return r.failed?3:0;
}
