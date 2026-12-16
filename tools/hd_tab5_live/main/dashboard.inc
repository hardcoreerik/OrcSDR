namespace hd_clip {
static std::atomic<unsigned> command{};
static std::atomic<bool> muted_stop{};
static constexpr unsigned claiming=9;
static const char* live_name(unsigned service){
    static const char* const labels[]={"HD BUFFERING","HD1 LIVE","HD2 LIVE","HD3 LIVE",
        "HD4 LIVE","HD5 LIVE","HD6 LIVE","HD7 LIVE","HD8 LIVE"};
    return labels[service<=8?service:0];
}
static const char* seeking_name(unsigned service){
    static const char* const labels[]={"HD SEEKING","FM / HD SEEKING","HD2 SEEKING","HD3 SEEKING",
        "HD4 SEEKING","HD5 SEEKING","HD6 SEEKING","HD7 SEEKING","HD8 SEEKING"};
    return labels[service<=8?service:0];
}
static std::atomic<bool> auto_hd{true},user_stop{},waiting_secondary{};
static hd_recovery::Retry retry;
bool can_probe(uint32_t freq){return retry.allowed(freq,uint32_t(esp_timer_get_time()/1000));}
unsigned missing_units(){return erasures.load();}
unsigned invalid_frames(){return rejected.load();}
bool automatic(){return auto_hd.load();}
void set_auto(bool enabled){auto_hd=enabled;}
static std::atomic<uint32_t> hz{};
static TaskHandle_t worker;
static SemaphoreHandle_t done;
const char* status(){
    if(!pending())return automatic()?"FM / HD AUTO":"ANALOG FM";
    if(waiting_secondary && !user_stop)return "HD SIGNAL LOST";
    if(cancelled)return "HD STOPPING";
    if(audible && !playing())return "HD BUFFERING";
    if(playing())return live_name(output_service.load());
    return phase.load();
}
uint32_t frequency(){return hz.load();}
unsigned requested_program(){return pending()?wanted.load():0;}
unsigned program(){return audible?output_service.load():wanted.load();}
unsigned frames(){return frames_ok.load();}
unsigned buffered_blocks(){
    const unsigned head=played.load();
    const unsigned length=written.load()-head;
    return length<=buffers?length:0;
}
unsigned underruns(){return gaps.load();}
bool playing(){return !cancelled && audible.load() && M5.Speaker.isPlaying(2);}
Artwork acquire_art(unsigned revision){
    Artwork result{};
    portENTER_CRITICAL(&meta_lock);
    if(revision && revision==metadata.art_revision && !reading_art &&
       metadata.art_service==program() && !cancelled){
        result=published_art;
        reading_art=result.bytes;
    }
    portEXIT_CRITICAL(&meta_lock);
    return result;
}
void release_art(Artwork& art){
    if(!art.bytes)return;
    portENTER_CRITICAL(&meta_lock);
    const bool retired=art.bytes==reading_art && art.bytes!=published_art.bytes;
    if(art.bytes==reading_art)reading_art=nullptr;
    portEXIT_CRITICAL(&meta_lock);
    if(retired)heap_caps_free(const_cast<uint8_t*>(art.bytes));
    art={};
}
Info info(){
    portENTER_CRITICAL(&meta_lock);
    auto copy=metadata;
    portEXIT_CRITICAL(&meta_lock);
    if(!pending() || cancelled)return {};
    if(!copy.text_service || copy.text_service!=program()){
        copy.title[0]=copy.artist[0]=copy.album[0]=copy.genre[0]=0;
        copy.art_id=-1;
        copy.art_port=0;
        copy.art_bytes=0;
    }
    if(copy.art_service!=program() || (!copy.station_logo && !copy.text_service)){
        copy.art_revision=0;
        copy.station_logo=false;
    }
    return copy;
}
bool pending(){return command.load()!=0;}
void cancel(bool muted){
    if(!pending())return;
    if(muted)muted_stop=true;
    // The caller address names the UI path (addr2line on the ELF).
    if(!user_stop)hd_log("HD_CANCEL muted=%d caller=%p\n",int(muted),__builtin_return_address(0));
    user_stop=true;
    cancelled=true;
    phase="HD STOPPING";
    M5.Speaker.stop(1);
    M5.Speaker.stop(2);
}
bool request(unsigned action,uint32_t frequency){
    if(action<1 || action>8)return false;
    if(action>2 && (frequency!=hz.load() || !(info().packet_services&(1u<<(action-1)))))return false;
    if(pending()){
        if(wanted!=action && !user_stop)wanted=action;
        return false;
    }
    unsigned idle=0;
    if(!command.compare_exchange_strong(idle,claiming))return false;
    muted_stop=false;user_stop=false;cancelled=false;
    erasures=rejected=0;
    hz=frequency;wanted=action;selected=action;output_service=0;
    portENTER_CRITICAL(&meta_lock);
    metadata={};
    portEXIT_CRITICAL(&meta_lock);
    written=played=consumed=frames_ok=gaps=read_payload=0;
    phase=seeking_name(action);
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
        if(!ready)hd_log("HD_FAIL memory\n");
        else if(!cancelled){
            hd_tasks[0]=xTaskGetCurrentTaskHandle();
            start_samples();
            receiving=true;
            run(hz);
            receiving=false;
            cancelled=true;
            Frame end{-1,0};
            xQueueSend(fec_queue,&end,portMAX_DELAY);
            xSemaphoreTake(drained,portMAX_DELAY);
            stop_samples();
        }
        xSemaphoreGive(done);
    }
}
void service(esp_rtl_sdr_handle_t device,bool automatic_gain){
    const unsigned action=command.load();
    if(!action || action==claiming)return;
    radio=device;
    int manual=0;
    manual_gain_db10=(!automatic_gain && esp_rtl_sdr_get_tuner_gain(device,&manual)==ESP_OK)?manual:-1;
    if(!done)done=xSemaphoreCreateBinary();
    if(done && !worker)xTaskCreatePinnedToCoreWithCaps(receiver,"hd_radio",12288,nullptr,4,&worker,0,
        MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    while(worker && !user_stop){
        hd_recovery::BufferWatch watch;
        unsigned queued=0;
        const auto start=esp_timer_get_time();
        auto next_sample=start+5000000;
        xTaskNotifyGive(worker);
        while(xSemaphoreTake(done,pdMS_TO_TICKS(10))!=pdTRUE){
            if(cancelled){if(audible.exchange(false))M5.Speaker.stop(2);continue;}
            if(esp_timer_get_time()>=next_sample){
                report_samples();
                next_sample+=5000000;
            }
            if(watch.expired(uint32_t((esp_timer_get_time()-start)/1000),
                             playing())){
                hd_log("HD_FAIL no_audio queued=%u gaps=%u\n",queued,gaps.load());
                cancelled=true;
                continue;
            }
            const auto slots=M5.Speaker.isPlaying(2);
            played=queued-std::min(queued,unsigned(slots));
            // Follow the oldest slot still owned by M5.Speaker, even if
            // no new block is ready to submit during this poll.
            if(const auto front=hd_recovery::front_service(audio_blocks,queued,slots)){
                if(front!=output_service){
                    output_service=front;
                    phase=live_name(front);
                }
            }
            if(audible && !slots){
                ++gaps;audible=false;
                hd_log("HD_FAIL underrun queued=%u\n",queued);
                phase="HD BUFFERING";
                continue;
            }
            if(!audible && (!ready_to_play || written-queued<(queued?5u:8u))){
                if(consumed || written)phase=selected==1?"FM / HD BUFFERING":"HD BUFFERING";
                continue;
            }
            if(slots<2 && queued<written){
                const auto block=audio_blocks[queued%buffers];
                if(M5.Speaker.playRaw(audio_ring[queued%buffers],block.samples,48000,true,1,2,false)){
                    ++queued;
                    if(!slots){
                        output_service=block.service;
                        phase=live_name(block.service);
                    }
                    if(!audible.exchange(true))M5.Speaker.stop(1);
                    if(queued==1 || !(queued%10))hd_log("HD_LIVE hd=%u blocks=%u ms=%u gaps=%u\n",output_service.load(),queued,
                        unsigned((esp_timer_get_time()-start)/1000),gaps.load());
                }
            }
        }
        if(!hd_recovery::retrySecondary(wanted.load(),user_stop.load()))break;
        // Stay on the requested service. Never substitute the main program
        // during a secondary service outage. One owner drains both workers.
        waiting_secondary=true;
        M5.Speaker.stop(1);
        if(audible.exchange(false))M5.Speaker.stop(2);
        const unsigned retry_program=wanted.load();
        for(int tick=0;tick<100 && !user_stop && wanted==retry_program && retry_program!=1;++tick)vTaskDelay(pdMS_TO_TICKS(50));
        waiting_secondary=false;
        if(user_stop)break;
        portENTER_CRITICAL(&meta_lock);
        metadata={};
        portEXIT_CRITICAL(&meta_lock);
        written=played=consumed=read_payload=0;
        output_service=0;selected=wanted.load();
        phase=seeking_name(wanted.load());
        cancelled=false;
        if(user_stop){cancelled=true;break;}
    }
    retry.finished(hz.load(),uint32_t(esp_timer_get_time()/1000),frames_ok.load()>0,muted_stop.load());
    M5.Speaker.stop(1);
    if(audible.exchange(false))M5.Speaker.stop(2);
    for(int i=0;i<100 && M5.Speaker.isPlaying(2);++i)vTaskDelay(1);
    phase="FM";
    command=0;
}
}
