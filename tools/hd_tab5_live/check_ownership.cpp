// Host regression for ownership across speculative window boundaries.
#define HD_LIVE
#define HD_HOST
#define HD_CONCURRENT
#include "../hd_tab5_ram/main/bench.cpp"
#include <cassert>

namespace {
static int published;
static void publish_frame(int index){
    assert(index==published);
    ++published;
}
static void symbol(int n){
    capture.collect(n*S,x,0,0,station);
}
static void reset_case(){
    capture=Capture{};
    released=0;
    published=0;
}
}

int main(){
    static Workspace storage;
    target_workspace=&storage;
    station.init();
    assert(observe(0,{}).number==-1 && !published);
    station.epoch=station.last_side=0;
    for(auto& bin:x) bin={1,2};
    for(int n=0;n<1024;++n){
        symbol(n);
        if(n==519) capture.finish(true,0);
    }
    assert(published==1 && capture.pending_end==1023*S);
    const auto prior=storage.bank[0];
    for(auto& bin:x) bin={-3,1};
    x[357]={7,5};
    symbol(1024);
    assert(capture.stalled && prior==storage.bank[0]);
    capture.finish(true,0);
    assert(published==2);
    reset_case();
    for(int n=0;n<2048;++n){
        symbol(n);
        if(n%32==7){
            capture.finish(true,0);
            released=published;
        }
    }
    capture.finish(true,0);
    assert(published==4 && !capture.stalled && !capture.broken);
    assert(prior!=storage.bank[0]);
    for(int k=0;k<4;++k) assert(capture.ends[k]==((k+1)*512-1)*S);
    reset_case();
    for(int n=0;n<520;++n) symbol(n);
    capture.finish(false,-1);
    assert(!published && !capture.next && capture.pending_end<0 && capture.broken==1);
    puts("PASS blocked reuse, four-bank rotation, invalidated partial window");
}
