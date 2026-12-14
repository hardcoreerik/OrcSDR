// Isolated receive-only bench. Reuse the RAM experiment's exact signal path.
#ifdef ORC_HD_DASH
#include "../../../apps/orcsdr-tab5/ui/hd_clip.hpp"
#endif
#ifdef ORC_HD_DASH
#undef HD_PIE_RATE
#define HD_TILE4
#endif
#define HD_LIVE
#include "../../hd_tab5_ram/main/bench.cpp"
#include "esp_rtl_sdr.h"
#ifdef ORC_HD_DASH
#include "driver/usb_serial_jtag.h"
#include <cstdarg>
#include <cstdio>
// Use the same queued USB driver as OrcConsole. Direct stdout writes can
// splice diagnostics into a command response. Never wait on the RF path.
static void hd_log(const char* format,...) __attribute__((format(printf,1,2)));
static void hd_log(const char* format,...){
    char line[384];
    va_list args;
    va_start(args,format);
    const int n=vsnprintf(line,sizeof line,format,args);
    va_end(args);
    if(n>0 && size_t(n)<sizeof line)usb_serial_jtag_write_bytes(line,n,0);
}
#else
#define hd_log printf
#endif
#ifdef HD_SPEAKER
#include <M5Unified.h>
#include "audio_units.hpp"
#include "program_text.hpp"
#include "service_guide.hpp"
#ifdef ORC_HD_DASH
#include "esp_freertos_hooks.h"
#include "esp_memory_utils.h"
#include "aas_stream.hpp"
#include "program_image.hpp"
#include "image_format.hpp"
#endif
#include "hd_codec.hpp"
#include "resampler.hpp"
#endif
#ifdef HD_CONCURRENT
#include "transport.hpp"
#endif

namespace {
#ifdef ORC_HD_DASH
constexpr unsigned rate_hz=1488375;
#else
constexpr unsigned rate_hz=2560000;
#endif
constexpr unsigned block_bytes=32768, slots=8, reports_per_run=128;
struct Slot {
    uint8_t bytes[block_bytes];
    int64_t stamp;
    uint32_t seq;
};
static Slot* pool;
static QueueHandle_t vacant, filled;
static esp_rtl_sdr_handle_t radio;
static std::atomic<unsigned> lost{}, bad{}, tune{};
static std::atomic<bool> accepting{};
#ifdef ORC_HD_DASH
// The tuner delivers exactly two IQ pairs per native sample. A symmetric
// half-band filter keeps fourteen pairs of history across USB blocks.
struct HalfRate {
    uint8_t input[4*S+14][2];
    int held=14,clips=0;
    void reset(unsigned){memset(input,128,28);}
    int request()const{return 2*S;}
    void convert(Pair* out){
        for(int i=0;i<S;++i){
            const auto* q=input+2*i;
            for(int c=0;c<2;++c){
                const int v=64*(q[7][c]-256)+39*(q[6][c]+q[8][c])
                    -10*(q[4][c]+q[10][c])+4*(q[2][c]+q[12][c])-q[0][c]-q[14][c];
                out[i][c]=std::clamp(v*2,-32768,32767);
            }
        }
        memcpy(input,input+2*S,28);
    }
};
static HalfRate* converter;
#else
static Cu8Rate* converter;
#endif

void event(esp_rtl_sdr_event_t type,const void* payload,void*) {
    if(type!=ESP_RTL_SDR_EVT_IQ_BLOCK || !accepting.load()) return;
    const auto* b=static_cast<const esp_rtl_sdr_iq_block_t*>(payload);
    if(!b || !b->data || b->bytes!=block_bytes || b->sample_rate_sps!=rate_hz ||
       b->frequency_hz!=tune.load() || b->flags){
        ++bad;
        return;
    }
    unsigned i;
    if(xQueueReceive(vacant,&i,0)!=pdTRUE){++lost;return;}
    auto& dst=pool[i];
    dst.stamp=esp_timer_get_time();
    dst.seq=b->sequence;
    std::memcpy(dst.bytes,b->data,block_bytes);
    if(xQueueSend(filled,&i,0)!=pdTRUE){++lost;xQueueSend(vacant,&i,0);}
}

struct Reader {
    unsigned offset=block_bytes, slot=0, count=0, peak=0;
    uint32_t next=0;
    int age=0;unsigned receive_us=0;
    bool take(uint8_t* dst,unsigned n){
        while(n){
            if(offset==block_bytes){
                const auto wait=esp_timer_get_time();
                if(xQueueReceive(filled,&slot,pdMS_TO_TICKS(2000))!=pdTRUE) return false;
                receive_us+=int(esp_timer_get_time()-wait);
                auto& src=pool[slot];
                peak=std::max(peak,1u+unsigned(uxQueueMessagesWaiting(filled)));
                age=std::max(age,int(esp_timer_get_time()-src.stamp));
                if(count && src.seq!=next) return false;
                next=src.seq+1;
                ++count;offset=0;
            }
            unsigned amount=std::min(n,block_bytes-offset);
            std::memcpy(dst,pool[slot].bytes+offset,amount);
            offset+=amount;dst+=amount;n-=amount;
            if(offset==block_bytes) xQueueSend(vacant,&slot,0);
        }
        return !lost.load() && !bad.load();
    }
};

void report(unsigned checks,const Report& r){
#ifdef HD_SPEAKER
    return;
#endif
    const auto& info=r.info;
    char hex[21];
    for(unsigned i=0;i<10;++i) snprintf(hex+2*i,3,"%02x",unsigned(info.word.bytes[i]));
    hd_log("HD_SIS %u %d %s %s %s %u\n",checks,info.side,hex,
           info.name[0]?info.name:"-",info.country[0]?info.country:"-",info.facility);
    hd_log("HD_DIR %u %u %u",checks,info.services,info.restricted);
    for(unsigned i=0;i<8;++i)
        if(info.services&(1u<<i)) printf(" %u/%u/%u",i+1,info.type[i],info.sound[i]);
    printf("\n");
    hd_log("HD_OBS %u %u %.4f %.3f %d %d %.2f %.4f %d %d %d %d\n",
        checks,r.estimate.offset,r.estimate.strength,r.estimate.prominence,r.result.number,
        r.result.epoch,r.result.hz,r.result.best,int(r.lock),r.timing_us,r.reference_us,r.watermark);
}

static constexpr int length=sizeof(Workspace::bytes);
#ifdef HD_CONCURRENT
struct Decoded {
    int64_t published,finished;
    int wall,stack,dispatch_us,score_us,trace_us;
    int transport_us,transport_status,packets;
    bool valid;
    unsigned steps;
    uint8_t data[length];
};
static Decoded* decoded;
static QueueHandle_t jobs;
static void publish_frame(int index){
    decoded[index].published=esp_timer_get_time();
    if(xQueueSend(jobs,&index,0)!=pdTRUE) capture.stalled=true;
}
static void fec_worker(void*){
    for(;;){
        int i;
        if(xQueueReceive(jobs,&i,portMAX_DELAY)!=pdTRUE) continue;
        auto& out=decoded[i];
        Job job;
        // Elapsed wall times include preemption. Do not add them to IQ work.
        const auto start=esp_timer_get_time();
        out.dispatch_us=int(start-out.published);
        while(job.running() && job.done<segments) job.step(target_workspace->bank[i%2]);
        const auto split=esp_timer_get_time();
        while(job.running()) job.step(target_workspace->bank[i%2]);
        out.score_us=int(split-start);
        out.trace_us=int(esp_timer_get_time()-split);
        out.valid=job.ready();
        out.steps=job.done;
        out.transport_us=out.packets=0;
        out.transport_status=-1;
        if(out.valid){
            // Preserve the raw FEC bank for independent host verification.
            // The worker owns the job output until the next Job starts.
            std::memcpy(out.data,target_workspace->bytes,length);
            hd_transport::Index index;
            const auto begin=esp_timer_get_time();
            out.transport_status=int(hd_transport::parse(target_workspace->bytes,length,index));
            out.transport_us=int(esp_timer_get_time()-begin);
            out.packets=0;
            for(const auto& svc:index.service)out.packets+=svc.count;
        }
        out.stack=uxTaskGetStackHighWaterMark(nullptr);
        out.finished=esp_timer_get_time();
        out.wall=int(out.finished-out.published);
        released.store(i+1);
    }
}
static int64_t stopped;
#endif

#ifdef ORC_HD_DASH
#include "recovery.hpp"
#include "profile.inc"
#include "stream.inc"
#elif defined(HD_SPEAKER)
#include "speaker.inc"
#else
// The receiver is stopped and the consumer has reported its final block.
// Export decoded words only to the local serial test client. Tail closure
// is a necessary check, not a transport-integrity decision.
void decode_capture(){
    hd_log("HD_BANKS count=%d broken=%u workspace=%u\n",capture.count,capture.broken,unsigned(sizeof(Workspace)));
    for(int index=0;index<capture.count;++index){
#ifdef HD_CONCURRENT
        const auto& result=decoded[index];
        const auto* bytes=result.data;
        const unsigned crc=result.valid?esp_rom_crc32_le(0,bytes,length):0;
        hd_log("HD_FEC bank=%d guard=%d closed=%d steps=%u wall=%d before_stop=%d stack=%d "
               "dispatch_us=%d score_us=%d trace_us=%d transport=%d transport_us=%d packets=%d crc=%08x\n",
               index,capture.ends[index],int(result.valid),result.steps,result.wall,
               int(stopped-result.finished),result.stack,result.dispatch_us,result.score_us,
               result.trace_us,result.transport_status,
               result.transport_us,result.packets,crc);
        if(!result.valid) continue;
#else
        Job job;
        int peak=0,total=0,forward=0;
        const auto start=esp_timer_get_time();
        while(job.running()){
            const auto t=esp_timer_get_time();
            job.step(target_workspace->bank[index]);
            const int cost=esp_timer_get_time()-t;
            peak=std::max(peak,cost);
            total+=cost;
            if(job.done==segments) forward=total;
            if(job.done%12==0) vTaskDelay(1);
        }
        const int wall=esp_timer_get_time()-start;
        const auto* bytes=target_workspace->bytes;
        const unsigned crc=job.ready()?esp_rom_crc32_le(0,bytes,length):0;
        hd_log("HD_FEC bank=%d guard=%d closed=%d steps=%u us=%d peak=%d wall=%d forward=%d reverse=%d crc=%08x\n",
               index,capture.ends[index],int(job.ready()),job.done,total,peak,wall,forward,total-forward,crc);
        if(!job.ready()) continue;
#endif
        static constexpr char hex[]="0123456789abcdef";
        for(int off=0;off<length;off+=128){
            char text[257];
            const int size=std::min(128,length-off);
            for(int i=0;i<size;++i){
                text[2*i]=hex[bytes[off+i]>>4];
                text[2*i+1]=hex[bytes[off+i]&15];
            }
            text[2*size]=0;
            hd_log("HD_DATA %d %d %s\n",index,off,text);
        }
    }
}

#endif
#ifdef ORC_HD_DASH
// Stream lifetime flags are shared by the producer and output task.
#endif
#ifdef ORC_HD_DASH
// Radio task writes before notifying the receiver. Only the receiver
// updates the last frequency's automatic gain for the next acquisition.
static int manual_gain_db10=-1;
#endif
void run(unsigned hz){
#ifdef ORC_HD_DASH
    [[maybe_unused]] bool failed=false;
#else
    static bool failed=false;
#endif
    if(failed){hd_log("HD_FAIL reset_required\n");return;}
    esp_rtl_sdr_device_info_t device{};
    if(esp_rtl_sdr_get_device_info(radio,&device)!=ESP_OK || !device.present ||
        !device.high_speed || esp_rtl_sdr_get_profile(radio)!=ESP_RTL_SDR_PROFILE_BLOG_V4L){
        hd_log("HD_FAIL device_not_ready\n");return;
    }
    xQueueReset(vacant);xQueueReset(filled);
    for(unsigned i=0;i<slots;++i) xQueueSend(vacant,&i,0);
    lost=0;bad=0;tune=hz;
    capture=Capture{};
#ifdef HD_CONCURRENT
    released.store(0);
#endif
    writable.store(H/S);
    converter->reset(rate_hz);
#ifdef HD_PIE_RATE
    if(!converter->accelerated){
        hd_log("HD_FAIL vector_check phase=%d offset=%d di=%d dq=%d staged=%d\n",
               converter->failed_phase,converter->failed_offset,converter->error_i,
               converter->error_q,int(converter->stage_input));
        return;
    }
#endif
    esp_rtl_sdr_stream_config_t cfg;
    esp_rtl_sdr_stream_config_default(&cfg);
    cfg.preset=ESP_RTL_SDR_PRESET_CUSTOM_HZ;
    cfg.frequency_hz=hz;cfg.sample_rate_sps=rate_hz;
#ifdef ORC_HD_DASH
    cfg.timeout_ms=0;
#else
    cfg.timeout_ms=25000;
#endif
    auto rc=esp_rtl_sdr_start(radio,&cfg);
    if(rc!=ESP_OK){hd_log("HD_FAIL start=%d\n",int(rc));return;}
#ifdef ORC_HD_DASH
    vTaskDelay(pdMS_TO_TICKS(70));
#else
    vTaskDelay(pdMS_TO_TICKS(600));
#endif
#ifdef ORC_HD_DASH
    static unsigned gain_hz=0;
    static int next_gain=125;
    if(gain_hz!=hz){gain_hz=hz;next_gain=125;}
    const int gain_db10=manual_gain_db10>=0?manual_gain_db10:next_gain;
#else
    constexpr int gain_db10=27;
#endif
    auto gain=esp_rtl_sdr_set_tuner_gain(radio,gain_db10);
#ifdef ORC_HD_DASH
    vTaskDelay(pdMS_TO_TICKS(80));
#else
    vTaskDelay(pdMS_TO_TICKS(500));
#endif
    hd_log("HD_START hz=%u gain_rc=%d free=%u dma=%u psram=%u"
#ifdef HD_PIE_RATE
           " pie_checks=520 staged=%d first_offset=%d"
#endif
           "\n",hz,int(gain),
        unsigned(esp_get_free_heap_size()),unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA)),
          unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM))
#ifdef HD_PIE_RATE
          ,int(converter->stage_input),converter->failed_offset
#endif
          );
#ifdef ORC_HD_DASH
    bridge.reset();
#endif
    Reader source;
    unsigned emitted=0,locks=0,queued=0,checks=0,waits=0;
    unsigned busy=0,reserve_us=0;int peak=0;
    const auto start=esp_timer_get_time();
    accepting=true;
#ifdef ORC_HD_DASH
    unsigned filter_us=0,monitor_us=0;
    unsigned stages[6]={},held_windows=0;
    float max_score=0;
    unsigned long long power=0;
    unsigned clipped=0,sampled=0;
    for(int i=0;i<INT_MAX-128;++i){
        if(!i || !(i%512)) hd_log("HD_RX seq=%d jobs=%d dec=%u pcm=%u gaps=%u\n",i,consumed.load(),frames_ok.load(),written.load(),gaps.load());
#else
    for(int i=0;i<int(reports_per_run*32);++i){
#endif
#ifdef ORC_HD_DASH
        if(cancelled && !(i%32)) break;
#endif
        const int n=converter->request();
        if(!source.take(converter->input[converter->held],2*n)) break;
#ifdef ORC_HD_DASH
        if(i<1024 && !(i%8)){
            const auto* raw=converter->input[converter->held];
            for(int j=0;j+1<2*n;j+=62){
                for(int c=0;c<2;++c){
                    int value=int(raw[j+c])-128;
                    power+=value*value;
                    clipped+=value==-128 || value==127;
                    ++sampled;
                }
            }
            if(i==1016 && sampled){
                const double rms=std::sqrt(double(power)/sampled);
                // Use supported V4L steps. Never change gain under a live decoder.
                if(manual_gain_db10<0 && gain==ESP_OK){
                    if(clipped || rms>32)next_gain=gain_db10>125?125:gain_db10>27?27:0;
                    else if(rms<4)next_gain=gain_db10<125?125:197;
                }
                hd_log("HD_LEVEL gain_db10=%d rms=%.2f clipped=%u samples=%u next=%d\n",
                    gain_db10,rms,clipped,sampled,manual_gain_db10<0?next_gain:gain_db10);
            }
        }
#endif
        if(i>=writable.load()) ++waits;
        const auto wait_start=esp_timer_get_time();
        if(!reserve(i)) break;
        reserve_us+=int(esp_timer_get_time()-wait_start);
        auto* data=iq[i%(H/S)];
        const auto t=esp_timer_get_time();
        converter->convert(data);
#ifdef ORC_HD_DASH
        const auto filtered=esp_timer_get_time();
        filter_us+=unsigned(filtered-t);
        if(!audible && wanted==1)bridge.push(data);
        monitor_us+=unsigned(esp_timer_get_time()-filtered);
        if(i%512==511){
            hd_log("HD_INPUT seq=%d filter_us=%u monitor_us=%u peak_age_us=%d queue_max=%u lost=%u bad=%u stack=%u\n",
                   i,filter_us,monitor_us,source.age,source.peak,lost.load(),bad.load(),
                   unsigned(uxTaskGetStackHighWaterMark(nullptr)));
            filter_us=monitor_us=0;
        }
#endif
        const int dt=esp_timer_get_time()-t;
        busy+=dt;peak=std::max(peak,dt);
        Input in{i,checksum(data),false};
        if(xQueueSend(work,&in,0)!=pdTRUE) break;
        queued=std::max(queued,unsigned(uxQueueMessagesWaiting(work)));
        ++emitted;
        Report r;
        while(xQueueReceive(reports,&r,0)==pdTRUE){
            if(r.sequence!=int(checks*32+31) || r.errors || r.core!=1) ++bad;
            ++checks;locks+=r.lock;
#ifdef ORC_HD_DASH
            held_windows+=r.held;
            if(checks<=37){
                ++stages[unsigned(r.result.stage)];
                if(!locks && r.result.stage!=SyncStage::timing)
                    hd_log("HD_REF w=%u bin=%d phase=%d low=%.3f high=%.3f block=%d offset=%u residual=%.1f\n",
                        checks,r.result.bin,r.result.phase,r.result.lower,r.result.upper,r.result.number,
                        r.estimate.offset,r.estimate.residual);
                max_score=std::max(max_score,r.result.best);
                if(checks==37)hd_log("HD_SYNC timing=%u score=%u margin=%u weak=%u parity=%u valid=%u peak=%.4f locks=%u\n",
                    stages[0],stages[1],stages[2],stages[3],stages[4],stages[5],max_score,locks);
            }
            live_report(r);
            if(capture.stalled){hd_log("HD_FAIL fec_late\n");cancelled=true;}
            if(checks>36 && !locks){
                if(checks==37)hd_log("HD_NO_LOCK strength=%.4f prominence=%.3f hz=%.2f score=%.4f\n",
                    r.estimate.strength,r.estimate.prominence,r.result.hz,r.result.best);
                cancelled=true;
            }
#endif
            report(checks,r);
        }
    }
    accepting=false;
#ifdef HD_CONCURRENT
    stopped=esp_timer_get_time();
#endif
    const unsigned elapsed=unsigned(esp_timer_get_time()-start);
    esp_rtl_sdr_metrics_t m{};
    auto metrics=esp_rtl_sdr_get_metrics(radio,&m);
    auto stop=esp_rtl_sdr_stop(radio,4000);
    while(checks<emitted/32){
        Report r;
        if(xQueueReceive(reports,&r,pdMS_TO_TICKS(500))!=pdTRUE) break;
        if(r.sequence!=int(checks*32+31) || r.errors || r.core!=1) ++bad;
        ++checks;locks+=r.lock;
        report(checks,r);
    }
#ifdef ORC_HD_DASH
#ifdef ORC_HD_DASH
    hd_log("HD_TRACK held=%u broken=%u banks=%d\n",held_windows,capture.broken,capture.count);
#endif
    hd_log("HD_STOP symbols=%u locks=%u lost=%u bad=%u waits=%u stop=%d elapsed=%u\n",
           emitted,locks,lost.load(),bad.load(),waits,int(stop),elapsed);
    return;
#endif
    failed=checks!=reports_per_run || bad || lost || stop!=ESP_OK || metrics!=ESP_OK;
#ifdef HD_CONCURRENT
    if(!failed){
        const auto limit=esp_timer_get_time()+3000000;
        while(released.load()!=capture.count && esp_timer_get_time()<limit) vTaskDelay(1);
        failed=capture.stalled || released.load()!=capture.count;
        if(failed){
            const int done=released.load();
            const int job=capture.stalled?std::max(0,capture.count-2):done;
            const auto* late=job<done?&decoded[job]:nullptr;
            hd_log("HD_FAIL handoff count=%d released=%d stalled=%d reserve_us=%d receive_us=%d "
                   "convert=%d bank=%d wall=%d dispatch_us=%d score_us=%d trace_us=%d drops=%u overruns=%u\n",
                   capture.count,done,int(capture.stalled),reserve_us,source.receive_us,busy,job,
                   late?late->wall:-1,late?late->dispatch_us:-1,late?late->score_us:-1,late?late->trace_us:-1,
                   unsigned(m.consumer_drops),unsigned(m.overruns));
        }
    }
#endif
#ifndef ORC_HD_DASH
    if(!failed && !m.overruns && !m.consumer_drops && !m.short_transfers) decode_capture();
#endif
    hd_log("HD_END hz=%u elapsed=%u blocks=%u symbols=%u reports=%u locks=%u sps=%u "
           "overruns=%u drops=%u short=%u lost=%u bad=%u iq_peak=%u age_us=%d queue=%u "
           "waits=%u reserve_us=%d receive_us=%d convert=%d peak=%d clips=%d stack=%u metrics=%d stop=%d\n",
           hz,elapsed,source.count,emitted,checks,locks,unsigned(m.effective_sps),unsigned(m.overruns),
           unsigned(m.consumer_drops),unsigned(m.short_transfers),lost.load(),bad.load(),source.peak,
           source.age,queued,waits,reserve_us,source.receive_us,busy,peak,converter->clips,
           unsigned(uxTaskGetStackHighWaterMark(nullptr)),
           int(metrics),int(stop));
}
bool init_receiver(){
    pool=static_cast<Slot*>(heap_caps_calloc(slots,sizeof(Slot),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    vacant=xQueueCreate(slots,sizeof(unsigned));filled=xQueueCreate(slots,sizeof(unsigned));
    work=xQueueCreate(32,sizeof(Input));reports=xQueueCreate(3,sizeof(Report));
#ifdef ORC_HD_DASH
    auto* mem=heap_caps_aligned_alloc(16,sizeof(HalfRate),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
    auto* mem=heap_caps_malloc(sizeof(Cu8Rate),MALLOC_CAP_INTERNAL|MALLOC_CAP_SIMD);
#endif
    if(!mem || !pool || !vacant || !filled || !work || !reports){hd_log("HD_FAIL memory\n");return false;}
    converter=new(mem) std::remove_pointer_t<decltype(converter)>;
    for(auto& slot:iq){
        slot=static_cast<Pair*>(heap_caps_malloc(4*S,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
        if(!slot){hd_log("HD_FAIL history\n");return false;}
    }
    auto* storage=heap_caps_malloc(sizeof(Workspace),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!storage){hd_log("HD_FAIL workspace\n");return false;}
    target_workspace=new(storage) Workspace;
#ifdef HD_SPEAKER
    if(!prepare_audio()){hd_log("HD_FAIL audio_memory\n");return false;}
#endif
#ifdef HD_CONCURRENT
    auto* output=heap_caps_malloc(sizeof(Decoded)*capture_limit,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    jobs=xQueueCreate(capture_limit,sizeof(int));
    if(!output || !jobs){hd_log("HD_FAIL fec_memory\n");return false;}
    decoded=new(output) Decoded[capture_limit];
    if(xTaskCreatePinnedToCore(fec_worker,"fec",4096,nullptr,2,nullptr,0)!=pdPASS) return false;
#endif
    plan.init();
    station.init();
#ifdef ORC_HD_DASH
    if(xTaskCreatePinnedToCoreWithCaps(consumer,"primary",6144,nullptr,4,&hd_tasks[1],1,
        MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)!=pdPASS) return false;
#else
    if(xTaskCreatePinnedToCore(consumer,"primary",6144,nullptr,4,nullptr,1)!=pdPASS) return false;
#endif
    return true;
}
#ifndef ORC_HD_DASH
#ifdef HD_SPEAKER
void speaker_action(unsigned action){
    if(action<2){
        stop_clip();
        if(playing) return;
        selected=action+1;
        pcm_size=0;
        status_line("Capturing 91.9 MHz");
        run(91900000);
        if(!pcm_size) status_line("No playable frames");
    }else if(action==2) play_clip();
    else if(action==3){stop_clip();status_line("Stopped");}
    else if(action<6){
        volume=action==4?(volume>12?volume-12:0):std::min(255u,volume+12);
        M5.Speaker.setVolume(volume);
        status_line(playing?"Playing clip":"Ready");
    }
    hd_log("HD_AUDIO hd=%u playing=%d samples=%u volume=%u\n",selected,playing,unsigned(pcm_size),volume);
}
#endif
}

extern "C" void app_main(){
    usb_serial_jtag_driver_config_t console={4096,512};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&console));
#ifdef HD_SPEAKER
    if(!speaker_init()) return;
#endif
    esp_rtl_sdr_config_t cfg;
    esp_rtl_sdr_config_default(&cfg);
    cfg.event_cb=event;
    cfg.transfer_bytes=block_bytes;cfg.transfer_count=3;cfg.usb_task_core_id=0;
    cfg.delivery_mode=ESP_RTL_SDR_DELIVERY_CALLBACK;
    ESP_ERROR_CHECK(esp_rtl_sdr_install(&cfg,&radio));
    if(!init_receiver()) return;
    vTaskPrioritySet(nullptr,4);
    char cmd[40];
    unsigned used=0;
    for(;;){
        char c;
#ifdef HD_SPEAKER
        M5.update();
        auto t=M5.Touch.getDetail();
        if(t.wasPressed() && t.y>=480 && t.y<610 && t.x>=40 && t.x<1240 && (t.x-40)%200<186)
            speaker_action((t.x-40)/200);
        if(playing && !M5.Speaker.isPlaying()){
            playing=false;
            status_line("Ready to replay");
            hd_log("HD_FINISHED\n");
        }
#endif
        if(usb_serial_jtag_read_bytes(&c,1,pdMS_TO_TICKS(20))!=1) continue;
        if(c=='\r') continue;
        if(c!='\n'){if(used+1<sizeof(cmd)) cmd[used++]=c;continue;}
        cmd[used]=0;used=0;
        if(!strcmp(cmd,"HD STATUS")) hd_log("HD_STATUS profile=%d core=%d free=%u\n",
            int(esp_rtl_sdr_get_profile(radio)),xPortGetCoreID(),unsigned(esp_get_free_heap_size()));
#ifdef HD_SPEAKER
        else {
            const char* names[]={"HD PLAY 1","HD PLAY 2","HD REPLAY","HD STOP","HD VOL -","HD VOL +","HD AUDIO"};
            for(unsigned i=0;i<7;++i) if(!strcmp(cmd,names[i])) speaker_action(i);
        }
#else
        else if(!strcmp(cmd,"HD TEST 91900000")) run(91900000);
        else if(!strcmp(cmd,"HD TEST 96100000")) run(96100000);
#endif
        fflush(stdout);
    }
}

#else

}
#include "dashboard.inc"
#endif
