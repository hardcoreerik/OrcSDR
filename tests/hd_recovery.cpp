#include "recovery.hpp"
#include <cassert>
#include <cstdio>
using namespace hd_recovery;
int main(){
    // Switching at an arbitrary stereo sample must preserve the old
    // service's sample count, without appending new PCM or zero padding.
    int16_t pcm[204];
    for(unsigned samples=2;samples<=202;samples+=2){
        for(auto& x:pcm)x=9600;
        const auto tag=finish_service(pcm,samples,2);
        assert(tag.service==2 && tag.samples==samples);
        assert(pcm[samples-1]==0 && pcm[samples-2]==0);
        assert(pcm[samples]==9600 && pcm[samples+1]==9600);
        for(unsigned i=2;i<samples;i+=2)
            assert(pcm[i]<=pcm[i-2] && pcm[i]==pcm[i+1]);
    }
    assert(!finish_service(nullptr,0,1).samples);
    Block ring[3]={{2,20},{1,80},{1,64}};
    assert(front_service(ring,4,2)==1);
    assert(front_service(ring,4,1)==2);
    assert(front_service(ring,4,0)==0);
    assert(front_service(ring,0,1)==0);
    assert(front_service(ring,1,2)==2);
    Admission admission;
    assert(admission.observe(1934000)==Decision::wait);
    assert(admission.observe(1972000)==Decision::wait);
    assert(admission.observe(1783000)==Decision::decline);
    admission={};
    assert(admission.observe(1330000)==Decision::wait);
    assert(admission.observe(1375000)==Decision::start);
    admission={};
    assert(admission.observe(1900000)==Decision::wait);
    assert(admission.observe(1410000)==Decision::wait);
    assert(admission.observe(1250000)==Decision::start);
    BufferWatch watch;
    assert(!watch.expired(0,false,0));
    assert(!watch.expired(15999,false,0));
    assert(watch.expired(16000,false,0));
    assert(!watch.expired(17000,true,0));
    assert(!watch.expired(24999,false,1));
    assert(watch.expired(25000,false,1));
    assert(watch.expired(25001,true,3));
    assert(!watch.expired(25002,true,0));
    Retry retry;
    assert(retry.allowed(91900000,0));
    retry.finished(91900000,1000,true);
    assert(!retry.allowed(91900000,15999));
    assert(retry.allowed(91900000,16000));
    assert(retry.allowed(96100000,1001));
    retry.finished(91900000,0xfffffff0,false);
    assert(!retry.allowed(91900000,0x20));
    assert(retry.allowed(91900000,300000));
    retry.finished(91900000,400000,false,true);
    assert(retry.allowed(91900000,400001));
    retry.finished(91900000,401000,true,true);
    assert(retry.allowed(91900000,401001));
    for(unsigned service=2;service<=8;++service){
        assert(retrySecondary(service,false));
        assert(!retrySecondary(service,true));
    }
    assert(!retrySecondary(9,false));
    assert(!retrySecondary(0,false));
    assert(!retrySecondary(1,false));
    assert(!retrySecondary(2,true));
    puts("PASS acquisition and stall deadlines, cooldown, timer wrap, HD2 isolation");
}
