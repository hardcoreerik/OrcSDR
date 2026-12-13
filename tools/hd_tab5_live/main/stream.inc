// Four interleaver banks, three FEC outputs and a bounded PCM ring.
// Only queue indices cross tasks. A bank cannot be reused until traceback ends.
static std::atomic<bool> cancelled{}, receiving{}, audible{};
static std::atomic<unsigned> frames_ok{}, written{}, played{}, gaps{}, selected{1};
static std::atomic<const char*> phase{"FM"};
static hd_clip::Info metadata;
static portMUX_TYPE meta_lock=portMUX_INITIALIZER_UNLOCKED;
static QueueHandle_t fec_queue,aac_queue;
static SemaphoreHandle_t drained;
struct Frame {int sequence,guard;};
struct Payload {int64_t guard;uint8_t bytes[n/8];};
static Payload* payloads;
static constexpr unsigned buffers=14, block_frames=16384;
using Sound=int16_t[block_frames*2];
static Sound* audio_ring;
static unsigned service_tag[buffers];
static std::atomic<unsigned> read_payload{};
// Mono FM monitor from the same IQ samples while the HD decoder locks.
// 744187.5 / 3 -> 248062.5, then 256/1323 to the speaker rate.
struct Monitor {
    int16_t audio[3][1536];
    unsigned slot,pos,clock;
    float x,y,dc,filtered,average;
    void reset(){slot=pos=clock=0;x=y=dc=filtered=average=0;}
    void push(const Pair* data){
        for(int i=0;i<S;i+=3){
            const float a=data[i][0]+2*data[i+1][0]+data[i+2][0];
            const float b=data[i][1]+2*data[i+1][1]+data[i+2][1];
            const float cross=x*b-y*a,dot=x*a+y*b;
            x=a;y=b;
            const float d=std::abs(cross)+1.f;
            const float angle=dot>=0?1.5707963f*d/(dot+d):1.5707963f*(1.f-dot/(d-dot));
            const float m=cross<0?-angle:angle;
            dc+=.001f*(m-dc);
            filtered+=.052f*(m-dc-filtered);
            average+=.27f*(filtered-average);
            clock+=256;
            if(clock<1323)continue;
            clock-=1323;
            audio[slot][pos++]=int16_t(std::clamp(average*14500.f,-29000.f,29000.f));
            if(pos==1536){
                if(!audible && M5.Speaker.isPlaying(1)<2 &&
                   M5.Speaker.playRaw(audio[slot],1536,48000,false,1,1,false))slot=(slot+1)%3;
                pos=0;
            }
        }
    }
};
static EXT_RAM_BSS_ATTR Monitor bridge;
static std::atomic<unsigned> wanted{1},output_service{};
static void publish_live(int seq,int guard){
    Frame msg{seq,guard};
    if(!cancelled && xQueueSend(fec_queue,&msg,0)!=pdTRUE) capture.stalled=true;
}
static void live_report(const Report& r){
    if(r.lock && r.info.name[0]){
        portENTER_CRITICAL(&meta_lock);
        memcpy(metadata.name,r.info.name,sizeof(metadata.name)-1);
        metadata.services|=r.info.services;
        if(r.info.facility)metadata.facility=r.info.facility;
        portEXIT_CRITICAL(&meta_lock);
    }
}
static void correct_frames(void*){
    unsigned put=0;
    int64_t offset=0,previous=-1;
    for(;;){
        Frame msg;
        xQueueReceive(fec_queue,&msg,portMAX_DELAY);
        if(msg.sequence<0){
            int end=-1;
            xQueueSend(aac_queue,&end,portMAX_DELAY);
            put=0;offset=0;previous=-1;
            continue;
        }
        if(cancelled)continue;
        const int slot=msg.sequence%capture_limit;
        auto& bank=slot<2?target_workspace->bank[slot]:extra_banks[slot-2];
        Job job;
        auto start=esp_timer_get_time();
        while(job.running() && !cancelled){
            job.step(bank);
            if(!(job.done%12))vTaskDelay(1);
        }
        consumed=msg.sequence+1;
        if(cancelled)continue;
        printf("HD_FEC seq=%d valid=%d ms=%u\n",msg.sequence,int(job.ready()),unsigned((esp_timer_get_time()-start)/1000));
        if(!job.ready()){printf("HD_SKIP fec\n");continue;}
        if(put-read_payload.load()>=3){printf("HD_FAIL codec_late\n");cancelled=true;continue;}
        int index=put%3;
        auto& out=payloads[index];
        if(msg.guard<previous)offset+=int64_t(38)*512*32*S;
        previous=msg.guard;
        out.guard=msg.guard+offset;
        memcpy(out.bytes,target_workspace->bytes,sizeof(out.bytes));
        ++put;
        xQueueSend(aac_queue,&index,portMAX_DELAY);
    }
}
static void decode_audio(void*){
    using namespace hd_transport;
    AudioUnits units;
    ProgramText text;
    NeAACDecHandle h=nullptr;
    uint8_t packet[AudioUnits::capacity+64]{};
    unsigned pos=0,frac=0,service=0;
    int16_t prev[2]{};
    for(;;){
        int index;
        xQueueReceive(aac_queue,&index,portMAX_DELAY);
        if(index<0){
            if(h) NeAACDecClose(h);
            h=nullptr;pos=frac=0;prev[0]=prev[1]=0;text={};
            xSemaphoreGive(drained);
            continue;
        }
        if(cancelled)continue;
        if(h && service!=wanted){
            NeAACDecClose(h);h=nullptr;text={};
        }
        if(!h){
            service=wanted;
            selected=service;
            h=NeAACDecOpen();
            if(!h || NeAACDecInitHDC(&h)){cancelled=true;continue;}
            units.reset(1,selected.load());
        }
        auto start=esp_timer_get_time();
        auto sink=[&](uint8_t,const uint8_t* data,size_t size){
            if(cancelled)return false;
            vTaskDelay(1);
            memcpy(packet,data,size);
            memset(packet+size,0,64);
            NeAACDecFrameInfo f{};
            auto* raw=static_cast<int16_t*>(NeAACDecDecode(h,&f,packet,size));
            if(f.error)return false;
            if(!f.samples)return true;
            if(!raw || f.channels!=2 || f.samplerate!=44100 || f.samples!=4096)return false;
            // Keep interpolation state across packets. Never fade between frames.
            unsigned w=written.load();
            for(unsigned i=0;i<f.samples;i+=2){
                while(frac<160){
                    if(!pos && w-played.load()>=buffers)return false;
                    auto* dst=audio_ring[w%buffers]+pos;
                    for(int c=0;c<2;++c)
                        dst[c]=(prev[c]*(160-int(frac))+raw[i+c]*int(frac))/320;
                    pos+=2;
                    if(pos==block_frames*2){service_tag[w%buffers]=service;pos=0;written=++w;}
                    frac+=147;
                }
                frac-=160;prev[0]=raw[i];prev[1]=raw[i+1];
            }
            return true;
        };
        auto& p=payloads[index];
        Index accepted{};
        const auto result=units.push(1,p.guard,p.bytes,sizeof(p.bytes),sink,&accepted);
        if(result==AudioUnits::Result::ok){
            ++frames_ok;
            const auto& first=accepted.service[0];
            const auto& second=accepted.service[1];
            if(!first.leading_fragment || !first.trailing_fragment || !second.leading_fragment || !second.trailing_fragment)
                printf("HD_ALIGNED %d%d %d%d\n",first.leading_fragment,first.trailing_fragment,second.leading_fragment,second.trailing_fragment);
            const auto& svc=accepted.service[selected.load()-1];
            if(text.feed(p.bytes+svc.psd,svc.first-svc.psd)){
                portENTER_CRITICAL(&meta_lock);
                strcpy(metadata.title,text.title);strcpy(metadata.artist,text.artist);strcpy(metadata.album,text.album);
                portEXIT_CRITICAL(&meta_lock);
            }
        }else if(!cancelled){
            printf("HD_INVALID code=%d\n",int(result));
            if(result==AudioUnits::Result::busy)cancelled=true;
        }
        ++read_payload;
        printf("HD_AUDIO frames=%u ms=%u queue=%u\n",frames_ok.load(),
               unsigned((esp_timer_get_time()-start)/1000),written.load()-played.load());
    }
}
static bool prepare_audio(){
    const unsigned caps=MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT;
    auto* space=heap_caps_malloc(2*sizeof(Bank),caps);
    payloads=static_cast<Payload*>(heap_caps_malloc(3*sizeof(Payload),caps));
    audio_ring=static_cast<Sound*>(heap_caps_malloc(buffers*sizeof(Sound),caps));
    fec_queue=xQueueCreate(capture_limit+1,sizeof(Frame));
    aac_queue=xQueueCreate(4,sizeof(int));
    drained=xSemaphoreCreateBinary();
    if(!space||!payloads||!audio_ring||!fec_queue||!aac_queue||!drained)return false;
    extra_banks=new(space) Bank[2];
    return xTaskCreatePinnedToCoreWithCaps(correct_frames,"hd_fec",8192,nullptr,2,nullptr,1,caps)==pdPASS &&
           xTaskCreatePinnedToCoreWithCaps(decode_audio,"hd_audio",131072,nullptr,2,nullptr,0,caps)==pdPASS;
}
