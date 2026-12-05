// SPDX-License-Identifier: AGPL-3.0-or-later
// Synthetic fixtures only; no captured identities or voice parameters.
#include "voice_gate.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

using namespace orcsdr::nxdn;
using namespace orcsdr::nxdn::voice;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); std::exit(1); } } while (0)
namespace {
Payload message(bool rate96, uint8_t cipher=0, uint8_t opcode=1) {
    return {opcode,0,static_cast<uint8_t>(0x20|(rate96?2:0)),0x12,0x34,0x56,0x78,
            static_cast<uint8_t>(cipher<<6),0,0};
}
// Independent synthetic encoder from the historical first-party test, not an
// interoperability oracle. Explicit register taps, puncturing and interleave.
std::array<uint8_t,144> encode(const Payload& m,bool bad_crc=false) {
    std::array<uint8_t,96> bits{};
    for(unsigned i=0;i<80;++i) bits[i]=(m[i/8]>>(7-i%8))&1;
    unsigned crc=0xfff;
    for(unsigned i=0;i<80;++i){
        bool feedback=((crc&0x800)!=0)!=bool(bits[i]);
        crc=(crc<<1)&0xfff;
        if(feedback)crc^=0x80f;
    }
    if(bad_crc)crc^=1;
    for(unsigned i=0;i<12;++i)bits[80+i]=(crc>>(11-i))&1;
    unsigned reg=0,n=0;
    std::array<uint8_t,144> ordered{},out{};
    for(unsigned i=0;i<bits.size();++i){
        reg=((reg<<1)|bits[i])&31;
        ordered[n++]=((reg>>4)^(reg>>3)^reg)&1;
        if(i%2)ordered[n++]=((reg>>4)^(reg>>2)^(reg>>1)^reg)&1;
    }
    CHECK(n==144);
    for(unsigned i=0;i<out.size();++i)out[i]=ordered[(i%9)*16+i/9];
    return out;
}
Frame base(bool rate96,uint64_t start){
    Frame f{};
    f.start=start;f.epoch=7;f.rate96=rate96;
    f.lich_valid=f.sacch_valid=true;
    f.rfct=2;f.function=2;f.steal=3;f.ran=7;
    for(unsigned i=0;i<f.body.size();++i)f.body[i]=uint8_t(i%7==0);
    return f;
}
Frame control(uint64_t start,Payload m,bool bad_crc=false){
    auto f=base(true,start);f.steal=0;
    auto coded=encode(m,bad_crc);
    std::copy(coded.begin(),coded.end(),f.body.begin());
    std::copy(coded.begin(),coded.end(),f.body.begin()+144);
    return f;
}
Frame part(unsigned index,uint64_t start,const Payload& m){
    auto f=base(false,start);f.structure=static_cast<uint8_t>(3-index);
    for(unsigned i=0;i<f.fragment.size();++i){
        const auto b=index*18+i;
        f.fragment[i]=(m[b/8]>>(7-b%8))&1;
    }
    return f;
}
void begin96(Gate& g){
    g.reset();
    CHECK(g.consume(control(0,message(true))).count==0);
    CHECK(g.consume(base(true,192)).count==0);
}
void test_facch(){
    const auto original=message(true);
    auto wire=encode(original);Payload decoded{};uint8_t distance=255;
    CHECK(facch(wire.data(),decoded,distance)&&distance==0&&decoded==original);
    for(unsigned i=0;i<wire.size();++i){
        auto damaged=wire;damaged[i]^=1;
        CHECK(facch(damaged.data(),decoded,distance)&&distance==1&&decoded==original);
    }
    auto bad=encode(original,true);
    CHECK(!facch(bad.data(),decoded,distance));
    wire[0]=2;CHECK(!facch(wire.data(),decoded,distance));
    CHECK(!facch(nullptr,decoded,distance));
}
void test_48(){
    Gate g;
    for(unsigned i=0;i<3;++i)CHECK(g.consume(part(i,i*192,message(false))).count==0);
    auto out=g.consume(part(3,576,message(false)));
    CHECK(out.count==16&&out.first_dibit==0&&out.call.privacy==Privacy::clear);
    CHECK(out.call.source==0x1234);
    for(unsigned cipher=1;cipher<4;++cipher){
        for(unsigned i=0;i<4;++i)CHECK(g.consume(part(i,(i+4*cipher)*192,message(false,cipher))).count==0);
        CHECK(g.call().privacy==Privacy::protected_voice);
    }
    for(unsigned i=0;i<4;++i)CHECK(g.consume(part(i,(i+16)*192,message(false,0,3))).count==0);
    CHECK(g.call().privacy!=Privacy::clear);
    g.reset();
    CHECK(g.consume(part(0,0,message(false))).count==0);
    CHECK(g.consume(part(1,192,message(false))).count==0);
    auto bad=part(2,384,message(false));bad.sacch_valid=false;
    CHECK(g.consume(bad).count==0);
    CHECK(g.consume(part(3,576,message(false))).count==0);
    g.reset();
    for(unsigned i=0;i<4;++i)CHECK(g.consume(part(i,i*192+(i>=2?192:0),message(false))).count==0);
}
// NXDN48 carries its messages four SACCH parts at a time.
Output batch48(Gate& g,unsigned first_frame,const Payload& m){
    for(unsigned i=0;i<3;++i)CHECK(!g.consume(part(i,(first_frame+i)*192,m)).ended);
    return g.consume(part(3,(first_frame+3)*192,m));
}
void test_48_ends(){
    Gate g;
    const auto call=message(false);
    const auto open=batch48(g,0,call);
    CHECK(open.count==16);
    // A matching release closes the call and leaves released speech alone.
    auto out=batch48(g,4,message(false,0,8));
    CHECK(out.ended&&out.count==0&&out.fence_epoch==open.fence_epoch);
    CHECK(out.call.privacy==Privacy::unknown&&g.stats().ends==1);
    out=batch48(g,20,call);
    CHECK(out.count==16&&out.fence_epoch==open.fence_epoch&&out.call_epoch!=open.call_epoch);
    // One naming another unit is not a release: it revokes.
    auto other=message(false,0,8);other[4]^=1;
    CHECK(batch48(g,24,other).fence_epoch!=open.fence_epoch&&g.stats().ends==1);
    // A new batch cutting a part-filled one short revokes what had been released, then decodes normally.
    g.reset();
    const auto before=batch48(g,0,call);
    g.consume(part(0,4*192,call));g.consume(part(1,5*192,call));
    CHECK(g.consume(part(0,6*192,call)).fence_epoch!=before.fence_epoch);
    for(unsigned i=1;i<3;++i)g.consume(part(i,(6+i)*192,call));
    CHECK(g.consume(part(3,9*192,call)).count==16);
}
void test_96(){
    Gate g;
    begin96(g);
    auto out=g.consume(control(384,message(true)));
    CHECK(out.count==4&&out.first_dibit==192&&out.call.privacy==Privacy::clear);
    for(unsigned cipher=1;cipher<4;++cipher){
        begin96(g);
        CHECK(g.consume(control(384,message(true,cipher))).count==0);
        CHECK(g.call().privacy==Privacy::protected_voice);
    }
    for(unsigned type: {2U,3U,5U,6U,7U}){
        auto m=message(true);m[2]=uint8_t((type<<5)|2);
        begin96(g);CHECK(g.consume(control(384,m)).count==0);
        CHECK(g.call().privacy==Privacy::unsupported);
    }
    auto unsupported=message(true);unsupported[2]=0x23;
    begin96(g);CHECK(g.consume(control(384,unsupported)).count==0);
    CHECK(g.call().privacy==Privacy::unsupported);
    auto unknown=message(true,0,3);
    begin96(g);CHECK(g.consume(control(384,unknown)).count==0);
    CHECK(g.call().privacy==Privacy::unknown);
    auto keyed=message(true);keyed[7]=1;
    begin96(g);CHECK(g.consume(control(384,keyed)).count==0);
    CHECK(g.call().privacy==Privacy::protected_voice);
    begin96(g);CHECK(g.consume(control(384,message(true),true)).count==0);
    begin96(g);auto f=control(384,message(true));f.epoch=8;
    CHECK(g.consume(f).count==0);
    begin96(g);CHECK(g.consume(control(576,message(true))).count==0);
    begin96(g);f=control(384,message(true));f.ran=8;CHECK(g.consume(f).count==0);
    begin96(g);f=control(384,message(true));f.direction=1;CHECK(g.consume(f).count==0);
    begin96(g);f=control(384,message(true));f.sacch_valid=false;CHECK(g.consume(f).count==0);
    begin96(g);f=control(384,message(true));f.body[144]=2;CHECK(g.consume(f).count==0);
    begin96(g);f=control(384,message(true));f.steal=1;CHECK(g.consume(f).count==0);
    begin96(g);f=control(384,message(true));f.steal=2;CHECK(g.consume(f).count==0);
    begin96(g);f=control(384,message(true));f.rfct=0;CHECK(g.consume(f).count==0);
    begin96(g);auto changed=message(true);changed[4]^=1;
    CHECK(g.consume(control(384,changed)).count==0);
    begin96(g);f=control(384,message(true));
    const auto different=encode(changed);
    std::copy(different.begin(),different.end(),f.body.begin()+144);
    CHECK(g.consume(f).count==0);
    begin96(g);g.reset();CHECK(g.consume(control(384,message(true))).count==0);
}
void test_control_mutations(){
    Gate g;
    // Change each logical bit, with independently recomputed valid channel
    // CRCs in both FACCH halves. No changed closing message may release held voice.
    for(unsigned bit=0;bit<80;++bit){
        begin96(g);
        auto m=message(true);
        m[bit/8]^=uint8_t(1U<<(7-bit%8));
        CHECK(g.consume(control(384,m)).count==0);
    }
    // Every nonzero cipher/key and CC option bit is fail-closed even
    // when repeated consistently, in both SACCH and FACCH call messages.
    for(unsigned byte: {1U,7U}){
        for(unsigned bit=0;bit<8;++bit){
            auto m=message(false);m[byte]=uint8_t(1U<<bit);
            g.reset();
            for(unsigned i=0;i<4;++i)CHECK(g.consume(part(i,i*192,m)).count==0);
            m[2]|=2;
            g.reset();CHECK(g.consume(control(0,m)).count==0);
            CHECK(g.consume(base(true,192)).count==0);
            CHECK(g.consume(control(384,m)).count==0);
        }
    }
}
// A matching release closes the call and leaves released speech alone; everything else still fences.
void test_release(){
    const auto release=message(true,0,8);
    auto open=[](Gate& g){
        begin96(g);
        const auto out=g.consume(control(384,message(true)));
        CHECK(out.count==4);
        return out;
    };
    Gate g;
    auto before=open(g);
    auto out=g.consume(control(576,release));
    CHECK(out.ended&&out.count==0&&out.fence_epoch==before.fence_epoch);
    CHECK(out.call.privacy==Privacy::unknown&&g.stats().ends==1);
    // A repeated release, noise or a stream jump after the end revokes nothing.
    out=g.consume(control(768,release));
    CHECK(!out.ended&&out.fence_epoch==before.fence_epoch&&g.stats().ends==1);
    auto noise=base(true,5000);noise.lich_valid=false;
    CHECK(g.consume(noise).fence_epoch==before.fence_epoch);
    // The next clear call gets a new identity token and still no fence.
    CHECK(g.consume(control(9000,message(true))).count==0);
    CHECK(g.consume(base(true,9192)).count==0);
    const auto next=g.consume(control(9384,message(true)));
    CHECK(next.count==4&&next.fence_epoch==before.fence_epoch&&next.call_epoch!=before.call_epoch);
    // Protected or unsupported voice after a normal end revokes at once.
    auto unsupported=message(true);unsupported[2]=0x23;
    for(const auto& refused:{message(true,1),unsupported}){
        g.reset();before=open(g);
        g.consume(control(576,release));
        CHECK(g.consume(control(768,refused)).fence_epoch!=before.fence_epoch);
    }
    // A release that does not match the open call, or is damaged, fences.
    for(unsigned byte:{1U,2U,3U,4U,5U,6U,7U,8U,9U}){
        g.reset();before=open(g);
        auto wrong=release;wrong[byte]^=uint8_t(byte==2?0x40:1);
        out=g.consume(control(576,wrong));
        CHECK(!out.ended&&out.fence_epoch!=before.fence_epoch);
    }
    g.reset();before=open(g);
    out=g.consume(control(576,release,true));
    CHECK(!out.ended&&out.fence_epoch!=before.fence_epoch);
    // A release arriving after a gap is a broken call, not a normal end.
    g.reset();before=open(g);
    out=g.consume(control(768,release));
    CHECK(!out.ended&&out.fence_epoch!=before.fence_epoch);
}
void test_adapter(){
    FrameObservation obs{};
    obs.mode=Mode::nxdn96;obs.sacch_crc_valid=true;obs.rf_channel=2;
    obs.functional_channel=2;obs.steal_option=3;obs.direction=1;
    obs.ran=5;obs.structure=2;obs.frame_start_dibit=192;
    obs.information_dibits.fill(3);
    auto f=from_observation(obs,42);
    CHECK(f.rate96&&f.lich_valid&&f.sacch_valid&&f.start==192&&f.epoch==42);
    CHECK(f.ran==5&&f.structure==2&&f.body[0]==1&&f.body.back()==1);
    obs.fsw_symbol_errors=1;CHECK(!from_observation(obs,42).lich_valid);
    obs.fsw_symbol_errors=0;obs.information_dibits[20]=4;CHECK(!from_observation(obs,42).lich_valid);
}
} // namespace
int main(){
    test_facch();test_48();test_48_ends();test_96();test_control_mutations();test_release();test_adapter();
    std::puts("PASS synthetic FACCH1, all 144 single-bit channel errors, clear-call bracketing, negative gate cases and production adapter");
    return 0;
}
