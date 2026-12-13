// Host pipe adapter. Only send packets to a private pipe.
#include "main/program_receiver.hpp"
#include <cassert>
#include <cstdio>
#include <unistd.h>
#include <sys/stat.h>
using namespace hd_transport;
using R=AudioUnits::Result;
static uint8_t raw[2][frame_size],work[frame_size],unit[AudioUnits::capacity];

template<unsigned N>
R submit(UnitQueue<N>& q,int i,int offset){
    std::memcpy(work,raw[i],frame_size);
    return q.submit(1,i*512*2160+offset,work,sizeof(work));
}

int main(int argc,char** argv){
    struct stat output{};
    if(argc!=2 || fstat(STDOUT_FILENO,&output) || !S_ISFIFO(output.st_mode)) return 2;
    if(std::fread(raw,1,sizeof(raw),stdin)!=sizeof(raw) || std::getchar()!=EOF) return 3;
    unsigned hd=argv[1][0]-'0';
    if(hd!=1 && hd!=2) return 4;
    static ProgramReceiver<32768> receiver;
    auto& q=receiver.audio;
    auto emit=[](const Text& text){
        auto hash=[](const char* s){
            uint32_t v=2166136261u;
            while(*s) v=(v^uint8_t(*s++))*16777619u;
            return v;
        };
        std::fprintf(stderr,"%u %u %u %u\n",unsigned(text.service),unsigned(text.sequence),
                     hash(text.title),hash(text.artist));
    };
    auto unexpected=[](const Text&){assert(false);};
    receiver.reset(1,hd);
    // Deliberately wrap both the uint32_t cursor and a length prefix.
    q.read=UINT32_MAX;
    q.write=UINT32_MAX;
    std::memcpy(work,raw[0],frame_size);
    assert(receiver.submit(1,0,work,frame_size,emit)==R::ok);
    unsigned first=q.write.load()-q.read.load();
    std::memcpy(work,raw[1],frame_size);
    assert(receiver.submit(0,512*2160,work,frame_size,unexpected)==R::stale);
    assert(receiver.submit(1,512*2160,work,frame_size,emit)==R::ok);
    unsigned total=q.write.load()-q.read.load();
    // Compare against a single-frame ring drained between arrivals.
    static UnitQueue<16384> small;
    small.reset(1,hd);
    small.read=16100;
    small.write=16100;
    assert(submit(small,0,0)==R::ok);
    unsigned used=0;
    uint8_t other[AudioUnits::capacity];
    while(used<total){
        if(used==first) assert(submit(small,1,0)==R::ok);
        const int n=receiver.pop(unit);
        assert(n>0 && n==small.pop(other) && !std::memcmp(unit,other,n));
        if(std::putchar(n&255)==EOF || std::putchar(n>>8)==EOF ||
           std::fwrite(unit,1,n,stdout)!=size_t(n)) return 5;
        used+=n+2;
    }
    assert(used==total && !q.pop(unit) && !small.pop(other));
    // Fill capacity so some units fit but publication of the burst fails.
    small.reset(1,hd);
    assert(submit(small,0,0)==R::ok);
    const auto saved=small.write.load();
    const auto required=total-first;
    small.read=saved-(16384-required+1);
    assert(submit(small,1,0)==R::busy);
    assert(small.write.load()==saved && !small.assembler.held);
    small.reset(2,3-hd);
    assert(!small.pop(other) && submit(small,0,0)==R::stale);
    receiver.reset(2,3-hd);
    std::memcpy(work,raw[0],frame_size);
    work[222]^=1;
    assert(receiver.submit(2,0,work,frame_size,unexpected)==R::invalid);
    assert(receiver.needs_reset && !receiver.pop(unit));
    std::memcpy(work,raw[0],frame_size);
    assert(receiver.submit(2,0,work,frame_size,unexpected)==R::invalid);
    static ProgramReceiver<1024> tiny;
    tiny.reset(3,hd);
    assert(tiny.submit(3,0,work,frame_size,unexpected)==R::busy);
    assert(tiny.needs_reset && !tiny.pop(unit));
    std::fprintf(stderr,"%u %u %zu %zu\n",first,total-first,sizeof(small),sizeof(receiver));
}
