// Four interleaver banks, three FEC outputs and a bounded PCM ring.
// Only queue indices cross tasks. A bank cannot be reused until traceback ends.
static std::atomic<bool> cancelled{}, receiving{}, audible{};
static std::atomic<bool> ready_to_play{};
static std::atomic<unsigned> erasures{}, rejected{};
static std::atomic<unsigned> frames_ok{}, written{}, played{}, gaps{}, selected{1};
static std::atomic<const char*> phase{"FM"};
static hd_clip::Info metadata;
static portMUX_TYPE meta_lock=portMUX_INITIALIZER_UNLOCKED;
// One display reader may retain the immutable image across a service switch.
// Only pointer exchanges happen under meta_lock. Free displaced storage outside.
static hd_clip::Artwork published_art{};
static const uint8_t* reading_art=nullptr;
static unsigned art_serial=0;
static void publish_art(hd_clip::Artwork next){
    portENTER_CRITICAL(&meta_lock);
    auto* old=published_art.bytes;
    if(old==reading_art)old=nullptr;
    published_art=next;
    if(!++art_serial)++art_serial;
    metadata.art_revision=next.bytes?art_serial:0;
    portEXIT_CRITICAL(&meta_lock);
    if(old)heap_caps_free(const_cast<uint8_t*>(old));
}
static QueueHandle_t fec_queue,aac_queue;
static SemaphoreHandle_t drained;
struct Frame {int sequence,guard;};
struct Payload {int64_t guard;uint8_t bytes[n/8];};
static Payload* payloads;
static constexpr unsigned buffers=14, block_frames=16384;
using Sound=int16_t[block_frames*2];
static Sound* audio_ring;
static hd_recovery::Block audio_blocks[buffers];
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
                if(!cancelled && !audible && M5.Speaker.isPlaying(1)<2 &&
                   M5.Speaker.playRaw(audio[slot],1536,48000,false,1,1,false))slot=(slot+1)%3;
                pos=0;
            }
        }
    }
};
static EXT_RAM_BSS_ATTR Monitor bridge;
static std::atomic<unsigned> wanted{1},output_service{};
static void publish_live(int seq,int guard){
    // Share of soft values below 16 of 127, in tenths of a percent.
    hd_log("HD_SOFT seq=%d weak=%u symbols=%u shift=%u\n",seq,
           capture.symbols?unsigned(uint64_t(capture.weak)*1000/(720ull*capture.symbols)):0u,
           capture.symbols,capture.shift_peak);
    capture.weak=capture.symbols=capture.shift_peak=0;
    Frame msg{seq,guard};
    if(!cancelled && xQueueSend(fec_queue,&msg,0)!=pdTRUE) capture.stalled=true;
}
static void live_report(const Report& r){
    static unsigned timing,fft,channel,total;
    if(r.sequence%512==31)timing=fft=channel=total=0;
    timing+=r.timing_us;
    fft+=r.fft;
    channel+=r.channel;
    total+=r.timing_us+r.reference_us;
    // One line per 16 windows (one P1 frame): sync quality and drift.
    static float best_lo,best_hi,hz_lo,hz_hi,resid_lo,resid_hi;
    static unsigned first_offset,held,unlocked;
    if(r.sequence%512==31){
        best_lo=best_hi=r.result.best;hz_lo=hz_hi=r.result.hz;
        resid_lo=resid_hi=r.estimate.residual;
        first_offset=r.estimate.offset;held=unlocked=0;
    }
    best_lo=std::min(best_lo,r.result.best);best_hi=std::max(best_hi,r.result.best);
    hz_lo=std::min(hz_lo,r.result.hz);hz_hi=std::max(hz_hi,r.result.hz);
    resid_lo=std::min(resid_lo,r.estimate.residual);resid_hi=std::max(resid_hi,r.estimate.residual);
    held+=r.held;unlocked+=!r.lock;
    if(r.sequence%512==511)
        hd_log("HD_WIN seq=%d best=%.3f..%.3f hz=%.1f..%.1f offset=%u..%u resid=%.1f..%.1f held=%u unlocked=%u\n",
               r.sequence,best_lo,best_hi,hz_lo,hz_hi,first_offset,r.estimate.offset,
               resid_lo,resid_hi,held,unlocked);
    if(r.sequence%512==511)
        hd_log("HD_PRIMARY seq=%d sync_us=%u fft_us=%u channel_us=%u work_us=%u stack=%d\n",
               r.sequence,timing,fft,channel,total,r.watermark);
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
        int64_t split=start;
        while(job.running() && !cancelled){
            job.step(bank);
            if(job.done==segments)split=esp_timer_get_time();
            if(!(job.done%12))vTaskDelay(1);
        }
        consumed=msg.sequence+1;
        if(cancelled)continue;
        const auto finish=esp_timer_get_time();
        hd_log("HD_FEC seq=%d valid=%d ms=%u forward_us=%u trace_us=%u stack=%u\n",
               msg.sequence,int(job.ready()),unsigned((finish-start)/1000),unsigned(split-start),
               unsigned(finish-split),unsigned(uxTaskGetStackHighWaterMark(nullptr)));
        if(!job.ready()){hd_log("HD_SKIP fec\n");continue;}
        if(put-read_payload.load()>=3){hd_log("HD_FAIL codec_late\n");cancelled=true;continue;}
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
    Guide guide{};
    AasStream aas{};
    ProgramImage image{};
    ProgramLogo logo{};
    uint8_t* logo_data=nullptr;
    bool showing_logo=false,logo_checked=false,logo_attempted=false;
    auto clear_logo=[&](){
        logo={};
        if(logo_data)heap_caps_free(logo_data);
        logo_data=nullptr;
        showing_logo=logo_checked=logo_attempted=false;
    };
    uint8_t* image_data=nullptr;
    bool allocation_attempted=false,art_checked=false;
    hd_recovery::Admission admission;
    unsigned guide_age=0,text_age=0;
    hd_codec::Decoder h;
    unsigned profile_frame=0,internal_before=0,external_before=0;
    uint8_t packet[AudioUnits::capacity+64]{};
    unsigned pos=0,service=0,fade_in=0,dead_frames=0;
    // Output level matches the old straight-line path, which halved it.
    hd_audio::Resampler resampler{.5f};
    int16_t last[2]{};
    int16_t prev[2]{};
    for(;;){
        int index;
        xQueueReceive(aac_queue,&index,portMAX_DELAY);
        if(index<0){
            h.close();pos=fade_in=dead_frames=0;resampler.reset();prev[0]=prev[1]=last[0]=last[1]=0;text={};
            admission={};ready_to_play=false;
            guide={};guide_age=text_age=0;
            aas.reset();image={};art_checked=false;publish_art({});
            clear_logo();
            if(image_data)heap_caps_free(image_data);
            image_data=nullptr;allocation_attempted=false;
            xSemaphoreGive(drained);
            continue;
        }
        if(cancelled)continue;
        if(h && service!=wanted){
            // A partial ring slot already belongs to the outgoing program.
            // Publish its exact length before resetting interpolation state.
            if(pos){
                const unsigned w=written.load();
                audio_blocks[w%buffers]=hd_recovery::finish_service(audio_ring[w%buffers],pos,service);
                pos=0;
                written=w+1;
            }
            resampler.reset();fade_in=96;
            prev[0]=prev[1]=last[0]=last[1]=0;
            h.close();text={};aas.reset();image={};art_checked=false;publish_art({});
            allocation_attempted=image_data!=nullptr;
            clear_logo();
        }
        if(!h){
            service=wanted;
            selected=service;
            profile_frame=0;
            internal_before=heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
            external_before=heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
            if(!h.open()){hd_log("HD_FAIL codec_open\n");cancelled=true;continue;}
            units.reset(1,selected.load());
            text.reset(1,service);
            text_age=0;
        }
        auto start=esp_timer_get_time();
        unsigned valid_units=0,codec_us=0,pcm_us=0,peak_us=0;
        unsigned codec_ticks=0,pcm_location=0;
        const bool profile=profile_frame<3 && sampling.load();
        auto sink=[&](uint8_t,const uint8_t* data,size_t size){
            if(cancelled)return false;
            // Leave two scheduler ticks for core 0 control and display work.
            vTaskDelay(2);
            int16_t* raw=nullptr;
            if(data){
                memcpy(packet,data,size);
                memset(packet+size,0,64);
                const auto tick_start=audio_ticks.load(std::memory_order_relaxed);
                const auto codec_start=esp_timer_get_time();
                const auto f=h.decode(packet,size);
                raw=const_cast<int16_t*>(f.pcm);
                const auto cost=unsigned(esp_timer_get_time()-codec_start);
                codec_ticks+=audio_ticks.load(std::memory_order_relaxed)-tick_start;
                if(profile && raw && f.samples && !pcm_location)
                    pcm_location=esp_ptr_external_ram(raw)?2:1;
                codec_us+=cost;
                peak_us=std::max(peak_us,cost);
                if(f.error)return false;
                ++valid_units;
                if(!f.samples)return true;
                if(!raw || f.channels!=2 || f.rate!=44100 || f.samples!=4096)return false;
            }else{
                ++erasures;
                last[0]=prev[0];last[1]=prev[1];
                fade_in=96;
            }
            // Keep interpolation state across packets. Never fade between frames.
            const auto pcm_start=esp_timer_get_time();
            unsigned w=written.load();
            for(unsigned i=0;i<4096;i+=2){
                int current[2];
                for(int c=0;c<2;++c){
                    if(!raw)current[c]=last[c]*std::max(0,95-int(i/2))/96;
                    else current[c]=fade_in?raw[i+c]*(96-int(fade_in))/96:raw[i+c];
                }
                if(raw && fade_in)--fade_in;
                auto emit=[&](int16_t l,int16_t r){
                    if(!pos && w-played.load()>=buffers)return false;
                    auto* dst=audio_ring[w%buffers]+pos;
                    dst[0]=l;dst[1]=r;
                    pos+=2;
                    if(pos==block_frames*2){audio_blocks[w%buffers]={service,pos};pos=0;written=++w;}
                    return true;
                };
                if(!resampler.push(int16_t(current[0]),int16_t(current[1]),emit))return false;
                prev[0]=current[0];prev[1]=current[1];
            }
            pcm_us+=unsigned(esp_timer_get_time()-pcm_start);
            return true;
        };
        auto& p=payloads[index];
        Index accepted{};
        const auto result=units.push(1,p.guard,p.bytes,sizeof(p.bytes),sink,&accepted,true);
        const auto frame_us=esp_timer_get_time()-start;
        if(profile){
            // Placement codes: 0 unknown, 1 internal, 2 external. Heap
            // snapshots include concurrent tasks. Never log addresses.
            hd_log("HD_DECODE service=%u frame=%u wall_us=%u codec_us=%u sampled_us=%u units=%u handle=%u pcm=%u internal_before=%u internal_after=%u external_before=%u external_after=%u\n",
                   service,++profile_frame,unsigned(frame_us),codec_us,
                   unsigned(uint64_t(codec_ticks)*1000000/configTICK_RATE_HZ),valid_units,
                   esp_ptr_external_ram(h.handle())?2u:1u,pcm_location,internal_before,
                   unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)),
                   external_before,unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
        }
        if(result==AudioUnits::Result::ok){
            // Silence inserted for CRC failures cannot establish live service.
            // Once playing, a dead frame is heard as silence; give up only
            // after about 30 s of them in a row.
            if(!valid_units){
                ++rejected;
                if(!ready_to_play || ++dead_frames>=20){
                    hd_log("HD_FAIL no_valid_units frames=%u\n",dead_frames);
                    cancelled=true;
                    continue;
                }
                hd_log("HD_SKIP units\n");
                ++read_payload;
                continue;
            }
            dead_frames=0;
            if(!ready_to_play){
                const auto decision=admission.observe(frame_us);
                if(decision==hd_recovery::Decision::decline){
                    hd_log("HD_FAIL insufficient_decode_rate\n");
                    cancelled=true;
                    continue;
                }
                if(decision==hd_recovery::Decision::start)ready_to_play=true;
            }
            ++frames_ok;
            const auto& first=accepted.service[0];
            const auto& second=accepted.service[1];
            if(first.count && second.count && (!first.leading_fragment || !first.trailing_fragment || !second.leading_fragment || !second.trailing_fragment))
                hd_log("HD_ALIGNED %d%d %d%d\n",first.leading_fragment,first.trailing_fragment,second.leading_fragment,second.trailing_fragment);
            const auto& svc=accepted.service[service-1];
            if(svc.damaged)hd_log("HD_ERASURE service=%u total=%u\n",service,erasures.load());
            const auto& final_service=accepted.service[accepted.last];
            const auto stop=end(p.bytes,final_service,final_service.count-1);
            if(stop!=accepted.tail)hd_log("HD_PADDING bytes=%u\n",unsigned(accepted.tail-stop));
            ++text_age;
            text.push(1,p.guard,p.bytes,svc,[&](const Text&){text_age=0;});
            const auto now=uint32_t(esp_timer_get_time()/1000);
            const int expected=text_age<12?text.art_id:-1;
            auto associate=[&](){
                image.select(guide,service,expected,now);
                logo.select(guide,service,now);
                if(logo_checked && !logo.complete_bytes()){
                    if(showing_logo)publish_art({});
                    showing_logo=logo_checked=false;
                }
                if(art_checked && !image.complete_bytes()){
                    if(!showing_logo)publish_art({});
                    art_checked=false;
                    allocation_attempted=image_data!=nullptr;
                }
            };
            const bool refreshed=aas.push(guide,p.guard,p.bytes+accepted.tail,
                payload_size-accepted.tail,[&](uint16_t port,const uint8_t* data,size_t n){
                    associate();
                    if(logo.accepts(port) && !logo_checked){
                        if(!logo_attempted){
                            logo_attempted=true;
                            logo_data=static_cast<uint8_t*>(heap_caps_malloc(
                                ImageObject::limit,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
                        }
                        if(logo_data)logo.receive(logo_data,ImageObject::limit,now,port,data,n);
                    }
                    if(art_checked)return;
                    if(!image.accepts(port))return;
                    if(!allocation_attempted){
                        allocation_attempted=true;
                        image_data=static_cast<uint8_t*>(heap_caps_malloc(
                            ImageObject::limit,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
                    }
                    if(image_data)image.receive(image_data,ImageObject::limit,now,port,data,n);
                });
            if(refreshed)guide_age=0;
            else if(++guide_age>=8)guide={};
            associate();
            hd_clip::Artwork pending_art{};
            if(!art_checked && image.complete_bytes()){
                art_checked=true;
                const auto& obj=image.object;
                const auto shape=inspect_image(image_data,obj.size,obj.mime);
                if(shape.allowed()){
                    pending_art={image_data,obj.size,shape.width,shape.height,obj.mime==ImageObject::png};
                    image_data=nullptr;
                    showing_logo=false;
                    logo_checked=false;
                }
            }
            // Never share a mutable collector with the display reader.
            if(!pending_art.bytes && !logo_checked && logo.complete_bytes() &&
               (!art_checked || image_data)){
                logo_checked=true;
                const auto& obj=logo.object;
                const auto shape=inspect_image(logo_data,obj.size,obj.mime);
                if(shape.allowed()){
                    auto* copy=static_cast<uint8_t*>(heap_caps_malloc(
                        obj.size,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
                    if(copy){
                        memcpy(copy,logo_data,obj.size);
                        pending_art={copy,obj.size,shape.width,shape.height,obj.mime==ImageObject::png};
                        showing_logo=true;
                    }
                }
            }
            portENTER_CRITICAL(&meta_lock);
            metadata.art_service=service;
            metadata.station_logo=showing_logo;
            metadata.decode_ms=unsigned((frame_us+500)/1000);
            metadata.decode_seq=frames_ok.load();
            metadata.guide_services=guide.services;
            metadata.packet_services=accepted.mask;
            metadata.images=guide.images;
            metadata.logos=guide.logos;
            metadata.art_port=guide.art_port[service-1];
            metadata.art_bytes=image.complete_bytes();
            memcpy(metadata.labels,guide.names,sizeof(metadata.labels));
            memcpy(metadata.types,guide.type,sizeof(metadata.types));
            if(!text_age){
                metadata.text_service=service;
                metadata.art_id=text.art_id;
                strcpy(metadata.title,text.title);strcpy(metadata.artist,text.artist);
                strcpy(metadata.album,text.album);strcpy(metadata.genre,text.genre);
            }else if(text_age>=12 || metadata.text_service!=service){
                metadata.text_service=0;
            }
            portEXIT_CRITICAL(&meta_lock);
            if(pending_art.bytes)publish_art(pending_art);
        }else if(!cancelled){
            ++rejected;
            hd_log("HD_INVALID code=%d\n",int(result));
            if(result==AudioUnits::Result::busy)cancelled=true;
        }
        ++read_payload;
        hd_log("HD_AUDIO frames=%u ms=%u queue=%u codec_us=%u pcm_us=%u peak_us=%u stack=%u\n",
               frames_ok.load(),unsigned((esp_timer_get_time()-start)/1000),written.load()-played.load(),
               codec_us,pcm_us,peak_us,unsigned(uxTaskGetStackHighWaterMark(nullptr)));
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
    return xTaskCreatePinnedToCoreWithCaps(correct_frames,"hd_fec",8192,nullptr,2,&hd_tasks[2],1,caps)==pdPASS &&
           xTaskCreatePinnedToCoreWithCaps(decode_audio,"hd_audio",131072,nullptr,2,&hd_tasks[3],0,caps)==pdPASS;
}
