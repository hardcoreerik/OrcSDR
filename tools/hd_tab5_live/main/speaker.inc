// Private, receive-only Tab5 experiment. No SD, NVS writes or PC audio.
constexpr size_t pcm_limit=capture_limit*34*4096;
static int16_t* pcm;
static size_t pcm_size;
static unsigned selected=1;
#ifndef ORC_HD_DASH
static unsigned volume=78;
#endif
#ifndef ORC_HD_DASH
static bool playing=false;
#endif
static TaskHandle_t decoder_task,controller;
static StaticTask_t decoder_control;

#ifdef ORC_HD_DASH
static std::atomic<const char*> phase{"Ready"};
static void status_line(const char* message){phase.store(message);}
#else
static void status_line(const char* state){
    auto& screen=M5.Display;
    screen.fillRect(44,254,1190,160,0);
    screen.setTextColor(0x07ff);
    screen.setCursor(54,268);
    screen.setTextSize(4);
    screen.printf("HD%u   %s",selected,state);
    screen.setCursor(54,350);
    screen.setTextSize(3);
    screen.setTextColor(0xffff);
    screen.printf("RAM clip  %.2f sec     Volume  %u / 255",pcm_size/88200.0,volume);
}
static bool speaker_init(){
    auto cfg=M5.config();
    cfg.internal_spk=true;
    cfg.internal_mic=false;
    cfg.clear_display=true;
    M5.begin(cfg);
    auto& screen=M5.Display;
    if(screen.width()<screen.height()) screen.setRotation(1);
    screen.fillScreen(0);
    screen.setTextSize(3);
    screen.setTextColor(0x07ff);
    screen.setCursor(54,43);
    screen.print("OrcSDR    /    HD RADIO    /    CAPTURE AND REPLAY");
    screen.setTextSize(7);
    screen.setTextColor(0xffff);
    screen.setCursor(54,136);
    screen.print("91.9 MHz   KRVM");
    const char* labels[]={"HD1","HD2","REPLAY","STOP","VOL -","VOL +"};
    for(int i=0;i<6;++i){
        int x=40+200*i;
        screen.fillRoundRect(x,480,186,130,12,i<2?0x0325:0x10c3);
        screen.drawRoundRect(x,480,186,130,12,0x07ff);
        screen.setTextSize(3);
        screen.setCursor(x+93-9*int(strlen(labels[i])),535);
        screen.print(labels[i]);
    }
    screen.setTextSize(2);
    screen.setCursor(54,654);
    screen.print("Tap HD1 or HD2 for a new capture. Replay uses the last decoded clip.");
    auto conf=M5.Speaker.config();
    conf.sample_rate=44100;
    conf.stereo=true;
    conf.task_pinned_core=1;
    conf.task_priority=6;
    M5.Speaker.config(conf);
    M5.Speaker.setVolume(volume);
    if(!M5.Speaker.begin()){status_line("Speaker unavailable");return false;}
    status_line("Ready");
    return true;
}
static void stop_clip(){
    M5.Speaker.stop();
    for(int i=0;i<50 && M5.Speaker.isPlaying();++i) vTaskDelay(2);
    playing=M5.Speaker.isPlaying();
}
static void play_clip(){
    if(!pcm_size){status_line("No clip yet");return;}
    stop_clip();
    if(playing){printf("HD_FAIL speaker_busy\n");return;}
    M5.Speaker.setVolume(volume);
    playing=M5.Speaker.playRaw(pcm,pcm_size,44100,true,1,0,true);
    printf("HD_SPEAKER queued=%d samples=%u volume=%u\n",int(playing),unsigned(pcm_size),volume);
    status_line(playing?"Playing recording":"Speaker queue failed");
}
#endif
static void decode_clip(){
    using namespace hd_transport;
    pcm_size=0;
    if(!capture.count || capture.broken){printf("HD_FAIL no_complete_capture\n");return;}
    NeAACDecHandle h=NeAACDecOpen();
    if(!h || NeAACDecInitHDC(&h)){
        if(h) NeAACDecClose(h);
        printf("HD_FAIL hdc_init\n");return;
    }
    AudioUnits stream;
    stream.reset(1,selected);
    uint8_t packet[AudioUnits::capacity+64]{};
    unsigned units=0,errors=0,completed=0;
    int peak=0;
    int64_t codec_us=0;
    auto audio=[&](uint8_t,const uint8_t* src,size_t size){
        std::memcpy(packet,src,size);
        std::memset(packet+size,0,64);
        NeAACDecFrameInfo info{};
        auto start=esp_timer_get_time();
        auto* decoded=static_cast<int16_t*>(NeAACDecDecode(h,&info,packet,size));
        codec_us+=esp_timer_get_time()-start;
        ++units;
        if(info.error){++errors;printf("HD_CODEC error=%d\n",int(info.error));return false;}
        if(!info.samples) return true;
        if(!decoded || info.channels!=2 || info.samplerate!=44100 ||
           info.samples!=4096 || pcm_size+info.samples>pcm_limit){++errors;return false;}
        for(unsigned i=0;i<info.samples;++i) peak=std::max(peak,std::abs(int(decoded[i])));
        std::memcpy(pcm+pcm_size,decoded,info.samples*2);
        pcm_size+=info.samples;
        return true;
    };
    for(int i=0;i<capture.count;++i){
        Job job;
        auto& bank=i<2?target_workspace->bank[i]:extra_banks[i-2];
        while(job.running()){
            job.step(bank);
            if(!(job.done%12)) vTaskDelay(1);
        }
        if(!job.ready()){printf("HD_REJECT closure=%d\n",i);break;}
        auto result=stream.push(1,capture.ends[i],target_workspace->bytes,n/8,audio);
        printf("HD_UNIT frame=%d result=%d units=%u samples=%u\n",i,int(result),units,unsigned(pcm_size));
        if(result!=AudioUnits::Result::ok) break;
        ++completed;
        vTaskDelay(1);
    }
    NeAACDecClose(h);
    printf("HD_PCM hd=%u frames=%u units=%u errors=%u samples=%u peak=%d codec_us=%lld stack=%u\n",
           selected,completed,units,errors,unsigned(pcm_size),peak,(long long)codec_us,
           unsigned(uxTaskGetStackHighWaterMark(nullptr)));
    if(!completed || errors || !peak) pcm_size=0;
}
static void decoder_loop(void*){
    for(;;){
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        decode_clip();
        xTaskNotifyGive(controller);
    }
}
static bool prepare_audio(){
    constexpr size_t bytes=128*1024;
    const unsigned caps=MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT;
    auto* space=heap_caps_malloc(sizeof(Bank)*2,caps);
    auto* stack=static_cast<StackType_t*>(heap_caps_malloc(bytes,caps));
    pcm=static_cast<int16_t*>(heap_caps_malloc(2*(pcm_limit*160/147+2),caps));
    if(!space || !stack || !pcm) return false;
    extra_banks=new(space) Bank[2];
    controller=xTaskGetCurrentTaskHandle();
    decoder_task=xTaskCreateStaticPinnedToCore(decoder_loop,"hdc",bytes,nullptr,3,stack,&decoder_control,1);
    return decoder_task!=nullptr;
}
static void decode_capture(){
    status_line("Decoding on Tab5");
    xTaskNotifyGive(decoder_task);
    ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
#ifdef ORC_HD_DASH
    if(pcm_size) status_line("Buffered");
#else
    if(pcm_size) play_clip();
#endif
    else status_line("No playable frames");
}
