#define HD_LIVE
#define HD_HOST
#include "../hd_tab5_ram/main/bench.cpp"
int main(int argc,char** argv){
    static Workspace storage;
    if(argc==2) target_workspace=&storage;
    static Pair history[H/S][S];
    for(int i=0;i<H/S;++i) iq[i]=history[i];
    plan.init();
    station.init();
    Result prev;
    for(int end=0;;){
        auto* data=iq[(end%H)/S];
        if(std::fread(data,4,S,stdin)!=S) break;
        for(unsigned i=0;i<period;i++){
            timing.push(data[i*stride]);
            timing.collect((end%B)/stride+i);
        }
        end+=S;
        if(end%B) continue;
        const auto e=timing.estimate();
        predicted_hz=prev.hz;
        const auto cur=observe(end,e);
        const int dt=std::abs(cur.epoch-prev.epoch);
        const bool lock=prev.number>=0 && cur.number==(prev.number+1)%16 &&
             std::min(dt,F-dt)<=24 && std::abs(cur.hz-prev.hz)<=30;
        const auto r=station.finish(end,cur.number<0?-1:cur.epoch,lock);
        capture.finish(lock,station.last_side);
        if(argc==2) std::fprintf(stderr,"directory %d %u %u %u %u\n",end/B,r.services,r.restricted,r.type[0],r.type[1]);
        printf("%d %d %d ",end/B,int(lock),r.side);
        for(auto v:r.word.bytes) printf("%02x",v);
        printf(" %s %s %u\n",r.name[0]?r.name:"-",r.country[0]?r.country:"-",r.facility);
        prev=cur;
    }
    if(argc==2){
        std::fprintf(stderr,"banks=%d broken=%u guards=%d,%d\n",capture.count,capture.broken,
                     capture.ends[0],capture.ends[1]);
        if(!capture.count) return 2;
        auto* file=std::fopen(argv[1],"wbx");
        if(!file) return 3;
        for(int i=0;i<capture.count;++i){
            Job job;
            while(job.running()) job.step(storage.bank[i]);
            if(!job.ready() || std::fwrite(storage.bytes,1,sizeof(storage.bytes),file)!=sizeof(storage.bytes)) return 4;
        }
        return std::fclose(file)!=0;
    }
}
