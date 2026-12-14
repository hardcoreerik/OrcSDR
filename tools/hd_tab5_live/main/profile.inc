// Diagnostic sampling only. A scheduler tick records the interrupted task,
// not time spent in interrupts. Report these estimates separately from wall time.
static TaskHandle_t hd_tasks[4],idle_task[2];
static std::atomic<unsigned> sample_count[2][4];
// Monotonic across report_samples() so per-call deltas cannot race
// the five-second bucket reset. Only the core 0 tick hook writes this.
static std::atomic<unsigned> audio_ticks{};
static std::atomic<bool> sampling{};
static_assert(std::atomic<unsigned>::is_always_lock_free);
static void IRAM_ATTR sample_tick(){
    const unsigned core=xPortGetCoreID();
    const auto current=xTaskGetCurrentTaskHandle();
    const unsigned bucket=current==idle_task[core]?0:
        current==hd_tasks[core]?1:current==hd_tasks[core?2:3]?2:3;
    if(!core && bucket==2)audio_ticks.fetch_add(1,std::memory_order_relaxed);
    sample_count[core][bucket].fetch_add(1,std::memory_order_relaxed);
}
static void start_samples(){
    for(int core=0;core<2;++core){
        idle_task[core]=xTaskGetIdleTaskHandleForCore(core);
        for(auto& v:sample_count[core])v=0;
    }
    if(esp_register_freertos_tick_hook_for_cpu(sample_tick,0)!=ESP_OK)return;
    if(esp_register_freertos_tick_hook_for_cpu(sample_tick,1)!=ESP_OK){
        esp_deregister_freertos_tick_hook_for_cpu(sample_tick,0);
        return;
    }
    sampling=true;
}
static void stop_samples(){
    if(!sampling.exchange(false))return;
    for(int core=0;core<2;++core)esp_deregister_freertos_tick_hook_for_cpu(sample_tick,core);
}
static void report_samples(){
    if(!sampling)return;
    unsigned values[2][4],total[2]{};
    for(int c=0;c<2;++c){
        for(int i=0;i<4;++i){
            values[c][i]=sample_count[c][i].exchange(0);
            total[c]+=values[c][i];
        }
        if(!total[c])return;
        for(auto& v:values[c])v=(v*1000+total[c]/2)/total[c];
    }
    hd_log("HD_CPU ticks0=%u ticks1=%u idle0=%u idle1=%u input=%u primary=%u fec=%u audio=%u\n",
           total[0],total[1],values[0][0],values[1][0],values[0][1],values[1][1],values[1][2],values[0][2]);
}
