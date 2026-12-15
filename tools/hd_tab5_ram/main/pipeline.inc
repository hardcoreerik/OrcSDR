// Single writer owns converter, single reader owns timing, FFT and history release.
struct Input {
    int sequence;
    unsigned crc;
    bool stress;
};
struct Report {
    int sequence, timing_us, reference_us, errors, core, watermark;
    int64_t completed;
    Timing::Estimate estimate;
    Result result;
    bool lock;
#ifdef HD_LIVE
    sis::Info info{};
#ifdef ORC_HD_DASH
    unsigned fft=0,channel=0;
    bool held=false;
#endif
#endif
};
constexpr int windows=24;
static QueueHandle_t work, reports;

static unsigned checksum(Pair* data) {
#ifdef ORC_HD_DASH
    (void)data; return 0; // Queue order and slot ownership protect the live ring.
#else
    return esp_rom_crc32_le(0,reinterpret_cast<uint8_t*>(data),4*S);
#endif
}

static void consumer(void*) {
    Result prev;
#ifdef HD_LIVE
    hd_hold::State hold;
#endif
    int next=0, elapsed=0, errors=0;
    for(;;){
        Input in;
        if(xQueueReceive(work,&in,portMAX_DELAY)!=pdTRUE) continue;
        if(in.sequence==0){
            timing.~Timing();
            new (&timing) Timing;
            prev={};
#ifdef HD_LIVE
            station.clear();
            hold={};
#endif
            next=elapsed=errors=0;
        }
        if(in.sequence!=next++) ++errors;
        auto* data=iq[in.sequence%(H/S)];
        if(checksum(data)!=in.crc) ++errors;
        auto start=esp_timer_get_time();
#ifdef ORC_HD_DASH
        // Refresh guard timing every fourth window while locked.
        static Timing::Estimate tracked{};
        static bool refresh=true;
        if(!(in.sequence%32)) refresh=prev.number<0 || !(in.sequence%128);
        if(refresh)
#endif
        for(unsigned i=0;i<period;i++){
            timing.push(data[i*stride]);
            timing.collect((in.sequence%32)*period+i);
        }
#ifdef ORC_HD_DASH
        // Wrap on a multiple of both the input ring and transmission frame.
        constexpr int cycle=38*512*32;
        const int end=(in.sequence%cycle+1)*S;
        if(in.sequence && !(in.sequence%cycle) && capture.last>=0) capture.last-=cycle*S;
#else
        const int end=(in.sequence+1)*S;
#endif
        if(end%B){
            elapsed+=esp_timer_get_time()-start;
            continue;
        }
#ifdef ORC_HD_DASH
        if(refresh){
            auto measured=timing.estimate();
            // Smooth small estimates only after a real block. A large
            // discontinuity must reach the existing lock checks unchanged.
            if(prev.number>=0){
                const int delta=(int(measured.offset)-int(tracked.offset)+S+S/2)%S-S/2;
                if(std::abs(delta)<=56 && std::abs(measured.residual-tracked.residual)<=60){
                    measured.offset=unsigned((int(tracked.offset)+S+delta/3)%S);
                    measured.residual=(2*tracked.residual+measured.residual)/3;
                }
            }
            tracked=measured;
        }
        auto e=tracked;
#else
        auto e=timing.estimate();
#endif
        const auto mid=esp_timer_get_time();
        elapsed+=mid-start;
        // Stress always performs all transforms, even without a station.
        // Offset 57 puts the earliest FFT near the oldest retained pair.
        if(in.stress) e={57,1,4,6};
#ifdef HD_LIVE
        predicted_hz=hold.locked?hold.hz:prev.hz;
#ifdef ORC_HD_DASH
        expected_number=hold.locked?(hold.number+hold.held+1)%16:-1;
        expected_epoch=hold.epoch;
#endif
#endif
        const auto cur=observe(end,e);

        writable.store(in.sequence+33,std::memory_order_release);
#ifdef HD_LIVE
        const auto verdict=hold.judge(prev,cur,F,hold_windows);
        const bool lock=verdict==hd_hold::Verdict::lock;
        sis::Info info{};
        if(verdict==hd_hold::Verdict::hold){
            // Station state and the partial frame stay; nothing is published.
            // The dashboard keeps the held window's symbols: the timing has
            // not moved, and fade-aware soft values already weaken a faded
            // symbol. HD_HOLD_ERASE restores the old erasure for comparison.
#if !defined(ORC_HD_DASH) || defined(HD_HOLD_ERASE)
            capture.erase_window();
#endif
        }else{
            info=station.finish(end,cur.number<0?-1:cur.epoch,lock);
            capture.finish(lock,station.last_side);
        }
#else
        const int dt=std::abs(cur.epoch-prev.epoch);
        const bool lock=prev.number>=0 && cur.number==(prev.number+1)%16 &&
            std::min(dt,F-dt)<=24 && std::abs(cur.hz-prev.hz)<=30;
#endif
        const auto finish=esp_timer_get_time();
        Report r{in.sequence,elapsed,int(finish-mid),errors,xPortGetCoreID(),
                 int(uxTaskGetStackHighWaterMark(nullptr)),finish,e,cur,lock};
#ifdef HD_LIVE
        r.info=info;
#ifdef ORC_HD_DASH
        r.held=verdict==hd_hold::Verdict::hold;
        r.fft=fft_us;r.channel=channel_us;
#endif
#endif
        xQueueSend(reports,&r,portMAX_DELAY);
        prev=cur;
        elapsed=0;
    }
}

static bool reserve(int seq){
    const auto start=esp_timer_get_time();
    while(seq>=writable.load(std::memory_order_acquire)){
        if(esp_timer_get_time()-start>100000) return false;
#if defined(HD_CONCURRENT) || defined(ORC_HD_DASH)
        // A ready priority-4 producer would starve the priority-2 FEC task
        // while core 1 owns history. Block for one tick before rechecking.
        static_assert(configTICK_RATE_HZ==1000);
        vTaskDelay(1);
#else
        taskYIELD();
#endif
    }
    return true;
}

#ifndef HD_LIVE
static void stress(Cu8Rate& rate){
    rate.reset(2560000);
    // Reuse a bounded deterministic data pattern. No serial pacing or RF claims.
    for(int i=rate.held;i<rate.max_pairs;++i){
        rate.input[i][0]=96+((i*23)%65);
        rate.input[i][1]=96+((i*17)%65);
    }
    writable.store(H/S);
    int busy=0, peak=0, late=0, total=0, wait=0, max_queue=0, max_lag=0;
    int max_dsp=0, errors=0, hwm=0, count=0;
    int64_t start=esp_timer_get_time();
    auto due=[start](int n){ return start+int64_t(n)*S*2000000/1488375; };
    auto collect=[&](const Report& r){
        if(r.sequence!=count*32+31 || r.core!=1 || r.errors) ++errors;
        ++count;
        int cost=r.timing_us+r.reference_us;
        if(count>1 && r.reference_us<1000) ++errors;
        total+=cost;
        max_dsp=std::max(max_dsp,cost);
        max_lag=std::max(max_lag,int(r.completed-due(r.sequence+1)));
        hwm=r.watermark;
    };
    for(int seq=0;seq<32*windows;++seq){
        while(esp_timer_get_time()<due(seq)) {}
        if(seq>=writable.load(std::memory_order_acquire)) ++wait;
        if(!reserve(seq)){reply("HD_FAIL ownership\n");esp_restart();}
        auto* data=iq[seq%(H/S)];
        const auto t=esp_timer_get_time();
        rate.request();
        rate.convert(data);
        const int cost=esp_timer_get_time()-t;
        busy+=cost;
        peak=std::max(peak,cost);
        Input in{seq,checksum(data),true};
        if(xQueueSend(work,&in,0)!=pdTRUE){reply("HD_FAIL queue\n");esp_restart();}
        max_queue=std::max(max_queue,int(uxQueueMessagesWaiting(work)));
        if(esp_timer_get_time()>due(seq+1)) ++late;
        Report r;
        while(xQueueReceive(reports,&r,0)==pdTRUE) collect(r);
    }
    while(count<windows){
        Report r;
        if(xQueueReceive(reports,&r,pdMS_TO_TICKS(500))!=pdTRUE){reply("HD_FAIL drain\n");esp_restart();}
        collect(r);
    }
    char msg[300];
    snprintf(msg,sizeof(msg),"HD_LOAD producer=%d windows=%d elapsed=%lld convert=%d peak=%d dsp=%d max_dsp=%d lag=%d queue=%d late=%d waits=%d errors=%d stack0=%d stack1=%d free=%u\n",
             xPortGetCoreID(),count,(long long)(esp_timer_get_time()-start),busy,peak,total,max_dsp,
             max_lag,max_queue,late,wait,errors,int(uxTaskGetStackHighWaterMark(nullptr)),hwm,
             unsigned(esp_get_free_heap_size()));
    reply(msg);
}
#endif
