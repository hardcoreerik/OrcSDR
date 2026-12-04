// SPDX-License-Identifier: AGPL-3.0-or-later
// Host-only integration contract; no firmware/task/recorder changes.
// Synthetic gate frames, with an optional private known-speech AMBE72 input.
#define main nxdn_gate_unit_main
#include "../../components/orcsdr_nxdn_voice/tests/test_gate.cpp"
#undef main
#include "dv_voice_audio.hpp"
#include "orcsdr_vocoder.h"
#include <fstream>
#include <string>
#include <vector>
#include <cstring>
using orcsdr::dv_voice::Engine;
using orcsdr::dv_voice::Config;
using orcsdr::dv_voice::Listen;

namespace {
// Single-owner prototype, not a thread-safe firmware mailbox.
// Only the already-qualified gate Output is accepted. Explicit discontinuity
// discards pending and buffered audio; a normal end drains validated tail.
// No identities or DMR recorder hooks are exposed.
struct Bridge {
    Engine engine;
    orc_vocoder codec{};
    std::array<Wire,16> pending{};
    unsigned count=0,next=0,frames=0,rejected=0;
    uint32_t epoch=0;
    bool active=false;
    bool begin(){
        orc_vocoder_reset(&codec);
        if(!engine.begin())return false;
        engine.set_enabled(true);engine.set_agc(true);
        return true;
    }
    void reset(){
        count=next=0;active=false;
        orc_vocoder_reset(&codec);
        engine.reset_stream();
    }
    bool accept(const Output& q,uint32_t now){
        if(q.call.privacy==Privacy::protected_voice){
            reset();engine.note_protected_stream(now);return false;
        }
        if(q.call.privacy!=Privacy::clear){reset();return false;}
        if(!q.count)return true;
        if(q.count!=4&&q.count!=16){reset();return false;}
        if(active&&epoch!=q.call_epoch)reset();
        if(next!=count){reset();return false;}
        if(!active){epoch=q.call_epoch;active=true;}
        count=q.count;next=0;pending=q.frames;
        return true;
    }
    unsigned service(uint32_t now){
        const auto status=engine.snapshot(now);
        if(!status.enabled||status.muted||status.listen!=Listen::automatic){
            reset();return 0;
        }
        unsigned n=0;
        while(next<count&&n<3){
            uint8_t b[49]{};
            int16_t pcm[160]{};
            const auto& w=pending[next++];
            orc_vocoder_result res{};
            if(!orc_vocoder_ambe72_parameters(w.data(),ORC_PRIVACY_CLEAR,b,nullptr,nullptr)){
                ++rejected;orc_vocoder_reset(&codec);
            } else if(!orc_vocoder_dmr(&codec,w.data(),ORC_PRIVACY_CLEAR,pcm,&res)||
                      std::strchr(res.flags,'E')||std::strchr(res.flags,'R')){
                std::fill(std::begin(pcm),std::end(pcm),0);
                ++rejected;orc_vocoder_reset(&codec);
            }
            engine.handle_pcm8k(pcm,epoch,0,0,false,now);
            ++frames;++n;
        }
        return n;
    }
    bool end(uint32_t now){
        if(next!=count)return false;
        engine.end_pcm8k_call(now);active=false;orc_vocoder_reset(&codec);return true;
    }
};

void set_words(Frame& f,const Wire* words){
    for(unsigned j=0;j<4;++j)for(unsigned i=0;i<72;++i)
        f.body[j*72+i]=(words[j][i/8]>>(7-i%8))&1;
}

Output batch(Gate& g,bool rate96,unsigned index,const Wire* words){
    Output out{};
    if(rate96){
        if(index==0)CHECK(g.consume(control(0,message(true))).count==0);
        auto f=base(true,(2*index+1)*192);set_words(f,words);
        CHECK(g.consume(f).count==0);
        out=g.consume(control((2*index+2)*192,message(true)));
        CHECK(out.count==4);
    }else{
        for(unsigned i=0;i<4;++i){
            auto f=part(i,(index*4+i)*192,message(false));set_words(f,words+4*i);
            out=g.consume(f);CHECK(out.count==(i==3?16:0));
        }
    }
    return out;
}
void lifecycle_tests(){
    Bridge b;CHECK(b.begin());
    Gate g;
    std::array<Wire,16> w{};
    w.fill(Wire{0xac,0xaa,0x40,0x20,0x00,0x44,0x40,0x80,0x80}); // ETSI null
    auto q=batch(g,false,0,w.data());
    CHECK(b.accept(q,1000));
    CHECK(b.service(1000)==3);
    CHECK(b.engine.buffered_samples()==2880);
    auto bad=q;bad.call.privacy=Privacy::protected_voice;
    CHECK(!b.accept(bad,1001));CHECK(b.engine.buffered_samples()==0);
    CHECK(b.service(1002)==0);
    int16_t tmp[960];CHECK(b.engine.pull(tmp,960,2000)==0);
    CHECK(b.accept(q,3000));CHECK(!b.accept(q,3001)); // backlog fails closed
    CHECK(b.engine.buffered_samples()==0&&b.service(3002)==0);
    CHECK(b.accept(q,4000));CHECK(b.service(4000)==3);
    b.engine.set_muted(true);CHECK(b.service(4001)==0);
    CHECK(b.engine.buffered_samples()==0);
    b.engine.set_muted(false);
    CHECK(b.accept(q,5000));CHECK(b.service(5000)==3);
    b.reset();CHECK(b.engine.buffered_samples()==0&&b.service(5001)==0);
    CHECK(b.engine.snapshot(5001).source_id==0&&b.engine.snapshot(5001).destination_id==0);
}
void play(bool rate96,const std::vector<Wire>& words,const char* out_path){
    Bridge b;CHECK(b.begin());
    Gate g;std::srand(1);
    const unsigned group=rate96?4:16,interval=group*20;
    unsigned index=0;uint32_t now=1000;
    uint64_t samples=0,nonzero=0;int peak=0;
    int16_t out[240]{};
    std::ofstream file;
    if(out_path){file.open(out_path,std::ios::binary);CHECK(file.good());}
    const uint32_t last=1000+uint32_t(words.size()/group-1)*interval;
    for(;now<=last+interval+1000;now+=5){
        if(now<=last&&(now-1000)%interval==0){
            CHECK(b.accept(batch(g,rate96,index,words.data()+index*group),now));
            ++index;
        }
        CHECK(b.service(now)<=3);
        if(now==last+interval)CHECK(b.end(now));
        auto n=b.engine.pull(out,240,now);
        samples+=n;
        for(size_t i=0;i<n;++i){
            nonzero+=out[i]!=0;peak=std::max(peak,std::abs(int(out[i])));
            if(file.is_open()){const uint16_t v=uint16_t(out[i]);file.put(char(v&255));file.put(char(v>>8));}
        }
    }
    const auto st=b.engine.snapshot(now).stats;
    CHECK(index*group==words.size()&&b.frames==words.size());
    CHECK(samples==words.size()*960&&st.underruns==0&&st.overruns==0);
    CHECK(b.engine.buffered_samples()==0&&b.rejected==0);
    if(out_path)CHECK(file.good());
    std::printf("NXDN%u batches=%u frames=%u pcm48_samples=%llu nonzero_samples=%llu peak=%d underruns=%llu overruns=%llu\n",
        rate96?96:48,index,b.frames,(unsigned long long)samples,(unsigned long long)nonzero,peak,
        (unsigned long long)st.underruns,(unsigned long long)st.overruns);
}
}
int main(int argc,char** argv){
    lifecycle_tests();
    std::vector<Wire> words(304,Wire{0xac,0xaa,0x40,0x20,0x00,0x44,0x40,0x80,0x80});
    if(argc==4){
        std::ifstream f(argv[1]);std::string hex;
        for(auto& w:words){
            CHECK(bool(f>>hex)&&hex.size()==18&&hex.find_first_not_of("0123456789abcdefABCDEF")==std::string::npos);
            for(unsigned j=0;j<9;++j)w[j]=uint8_t(std::stoul(hex.substr(2*j,2),nullptr,16));
        }
    }else CHECK(argc==1);
    play(false,words,argc==4?argv[2]:nullptr);
    play(true,words,argc==4?argv[3]:nullptr);
    std::puts("PASS host-only NXDN gated AMBE-to-existing PCM engine contract");
    return 0;
}
