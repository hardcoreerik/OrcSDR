namespace hd_clip {
static std::atomic<unsigned> command{};
static std::atomic<bool> auto_hd{true};
bool automatic(){return auto_hd.load();}
void set_auto(bool enabled){auto_hd=enabled;}
static std::atomic<uint32_t> hz{};
static TaskHandle_t worker;
static SemaphoreHandle_t done;
const char* status(){
    if(!pending())return automatic()?"FM / HD AUTO":"ANALOG FM";
    if(audible && !playing())return "HD BUFFERING";
    if(playing() && output_service!=wanted)return wanted==1?"HD2 > HD1":"HD1 > HD2";
    return phase.load();
}
uint32_t frequency(){return hz.load();}
unsigned program(){return audible?output_service.load():wanted.load();}
unsigned frames(){return frames_ok.load();}
unsigned underruns(){return gaps.load();}
bool playing(){return audible.load() && M5.Speaker.isPlaying(2);}
Info info(){
    portENTER_CRITICAL(&meta_lock);
    const auto copy=metadata;
    portEXIT_CRITICAL(&meta_lock);
    return copy;
}
bool pending(){return command.load()!=0;}
void cancel(){if(pending())cancelled=true;}
bool request(unsigned action,uint32_t frequency){
    if(action==4){cancel();return false;}
    if(action<1 || action>2)return false;
    if(pending()){
        if(wanted!=action && !cancelled)wanted=action;
        return false;
    }
    unsigned idle=0;
    if(!command.compare_exchange_strong(idle,5))return false;
    cancelled=false;
    hz=frequency;wanted=action;selected=action;output_service=0;
    portENTER_CRITICAL(&meta_lock);
    metadata={};
    portEXIT_CRITICAL(&meta_lock);
    written=played=consumed=frames_ok=gaps=read_payload=0;
    phase=action==1?"FM / HD SEEKING":"HD2 SEEKING";
    command=action;
    return true;
}
bool feed(const esp_rtl_sdr_iq_block_t* block){
    if(!receiving)return false;
    event(ESP_RTL_SDR_EVT_IQ_BLOCK,block,nullptr);
    return true;
}
static void receiver(void*){
    for(;;){
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        static const bool ready=init_receiver();
        if(!ready)printf("HD_FAIL memory\n");
        else if(!cancelled){
            receiving=true;
            run(hz);
            receiving=false;
            cancelled=true;
            Frame end{-1,0};
            xQueueSend(fec_queue,&end,portMAX_DELAY);
            xSemaphoreTake(drained,portMAX_DELAY);
        }
        xSemaphoreGive(done);
    }
}
void service(esp_rtl_sdr_handle_t device){
    const unsigned action=command.load();
    if(!action || action==5)return;
    radio=device;
    if(!done)done=xSemaphoreCreateBinary();
    if(done && !worker)xTaskCreatePinnedToCoreWithCaps(receiver,"hd_radio",12288,nullptr,4,&worker,0,
        MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(worker){
        unsigned queued=0;
        const auto start=esp_timer_get_time();
        xTaskNotifyGive(worker);
        while(xSemaphoreTake(done,pdMS_TO_TICKS(10))!=pdTRUE){
            if(cancelled){if(audible.exchange(false))M5.Speaker.stop(2);continue;}
            if(!queued && esp_timer_get_time()-start>16000000)cancelled=true;
            const auto slots=M5.Speaker.isPlaying(2);
            played=queued-std::min(queued,unsigned(slots));
            if(audible && !slots){
                ++gaps;audible=false;
                if(gaps>2)cancelled=true;
                printf("HD_FAIL underrun queued=%u\n",queued);
                phase="HD BUFFERING";
                continue;
            }
            if(!audible && written-queued<(queued?5u:8u)){
                if(consumed || written)phase=selected==1?"FM / HD BUFFERING":"HD2 BUFFERING";
                continue;
            }
            if(slots<2 && queued<written){
                if(M5.Speaker.playRaw(audio_ring[queued%buffers],block_frames*2,48000,true,1,2,false)){
                    ++queued;
                    if(!audible.exchange(true))M5.Speaker.stop(1);
                    output_service=service_tag[played.load()%buffers];
                    phase=output_service==1?"HD1 LIVE":"HD2 LIVE";
                    if(queued==1 || !(queued%10))printf("HD_LIVE hd=%u blocks=%u ms=%u gaps=%u\n",output_service.load(),queued,
                        unsigned((esp_timer_get_time()-start)/1000),gaps.load());
                }
            }
        }
    }
    M5.Speaker.stop(1);
    if(audible.exchange(false))M5.Speaker.stop(2);
    for(int i=0;i<100 && M5.Speaker.isPlaying(2);++i)vTaskDelay(1);
    phase="FM";
    command=0;
}
}
