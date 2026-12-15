// Offline CU8 or native CS16 replay. Same primary reference votes as hd_reference_sync.py.
#define HD_TIMING_LIBRARY
#include "../../hd_timing_probe.cpp"
#include <algorithm>
#include "primary_fft.hpp"
#include "cu8_rate.hpp"
#include <cstring>
#include <new>
#include <atomic>
#ifdef HD_LIVE
#include "../../hd_tab5_live/main/sis.hpp"
#include "../../hd_tab5_live/main/primary.hpp"
#include "../../hd_tab5_live/main/holdover.hpp"
#endif
#ifndef HD_HOST
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "driver/usb_serial_jtag.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_rom_crc.h"
#include "esp_system.h"
#endif

namespace {
constexpr int N=2048, S=2160, H=38*S, B=32*S, F=16*B;
using Pair = int16_t[2];
static Pair* iq[H/S];
static_assert(N==primary_fft::length);
#ifdef ORC_HD_DASH
// Leave internal memory available for the dashboard's DMA pool.
#define HD_SCRATCH EXT_RAM_BSS_ATTR
#else
#define HD_SCRATCH
#endif
static HD_SCRATCH primary_fft::Plan plan;
static HD_SCRATCH C x[N], previous[17][22];
static HD_SCRATCH float votes[17][36];
#ifdef ORC_HD_DASH
static HD_SCRATCH float lower_votes[17][36];
#endif
static HD_SCRATCH Timing timing;
static std::atomic<int> writable{H/S};
enum class SyncStage { timing, score, margin, weak_bit, parity, valid };
struct Result {
    int number=-1, epoch=0;
    float hz=0, best=0;
    SyncStage stage=SyncStage::timing;
#ifdef ORC_HD_DASH
    float lower=0,upper=0;
    int bin=0,phase=0;
#endif
};

#ifdef HD_LIVE
static HD_SCRATCH sis::Decoder station;
static float predicted_hz;
#endif
#ifdef ORC_HD_DASH
// While locked: the block number and frame start the next window should show.
// -1 when there is no lock to extend. HD_SYNC_PLAIN turns the check off.
static int expected_number=-1, expected_epoch=0;
static unsigned confirmed;   // windows renewed by the expected-block check
#endif

#ifdef ORC_HD_DASH
// Written only on the primary DSP task. One report per 32 symbols.
static unsigned fft_us, channel_us;
#endif
// Reference-sync acceptance. The live receiver uses lower limits: over 3000
// noise-only windows the best score never passed 0.25. The RAM bench keeps the
// limits its recorded references were produced with.
#ifdef ORC_HD_DASH
constexpr float sync_score=.40f, sync_margin=.08f, sync_bit=.05f;
// Missing decodes tolerated after a confirmed lock (32 symbols, 93 ms each).
constexpr int hold_windows=2;
#else
constexpr float sync_score=.72f, sync_margin=.08f, sync_bit=.35f;
constexpr int hold_windows=0;
#endif
Result observe(int end, const Timing::Estimate& e) {
#ifdef ORC_HD_DASH
    fft_us=channel_us=0;
#endif
#ifdef ORC_HD_DASH
    // No timing-quality gate here: it rejects windows that sync still decodes.
    if (end < H) return {};
#else
    if (end < H || e.strength < .12f || e.prominence < 3) return {};
#endif
    const int start=end-N-((end-N-int(e.offset)-56)%S)-36*S;
    const C step=std::polar(1.f,float(-2*pi*e.residual/rate));
    C rotation[17];
    int low=0, high=17;
#ifdef ORC_HD_DASH
    if(station.epoch>=0){
        const int center=8+int(std::lround((predicted_hz-e.residual)*N/rate));
        if(center>=0 && center<17){ low=center; high=center+1; }
    }
#endif
    for(int k=low;k<high;k++)
        rotation[k]=std::polar(1.f,float(-2*pi*S*(e.residual/rate+double(k-8)/N)));
    for(int j=0;j<37;j++){
        C osc(1,0);
        const int pos=(start+j*S)%H;
        const int first=std::min(N,S-pos%S);
        const auto* a=iq[pos/S]+pos%S;
        const auto* b=iq[(pos/S+1)%(H/S)];
        for(int i=0;i<N;++i){
            const auto& pair=i<first?a[i]:b[i-first];
            x[plan.reverse[i]]=plan.mul(C(pair[0],pair[1]),osc);
            osc=plan.mul(osc,step);
        }
        // The next transform starts S pairs later. After the copy the
        // oldest complete slot cannot be read again, even at maximum lag.
        #ifdef ORC_HD_DASH
        if(j<32) writable.fetch_add(1,std::memory_order_release);
#else
        if(j<32) writable.store(end/S+j+1,std::memory_order_release);
#endif
#ifdef ORC_HD_DASH
        const auto fft_start=esp_timer_get_time();
#endif
        plan.transform(x);
#ifdef ORC_HD_DASH
        const auto channel_start=esp_timer_get_time();
        fft_us+=unsigned(channel_start-fft_start);
#endif
#ifdef HD_LIVE
        station.collect(start+j*S-56,x,e.residual,predicted_hz);
        capture.collect(start+j*S-56,x,e.residual,predicted_hz,station);
#ifdef ORC_HD_DASH
        channel_us+=unsigned(esp_timer_get_time()-channel_start);
#endif
#endif
        for(int k=low;k<high;k++){
            float sum=0;
            for(int p=0;p<22;p++){
                const int bin=(p<11?-1:1)*(356+19*(p%11))+k-8;
                const C cur=x[(bin+N)%N];
                if(j){
                    const C d=cur*std::conj(previous[k][p])*rotation[k];
                    sum+=d.real()/std::max(1e-12f,std::sqrt(std::norm(d)));
                }
#ifdef ORC_HD_DASH
                if(j && p==10)lower_votes[k][j-1]=sum/11;
#endif
                previous[k][p]=cur;
            }
            if(j) votes[k][j-1]=sum/22;
        }
    }
    constexpr int sync[]={-1,-2,3,4,-5,6,-9,14,-21,-22};
    float best=-2,second=-2;
#ifdef ORC_HD_DASH
    float best_lower=0,best_upper=0;
    int selected_side=0;
#endif
    int shift=0,key=0;
    for(int k=low;k<high;k++) for(int i=0;i<32;i++){
        float score=0;
        for(int v:sync) score+=(v<0?-1:1)*votes[k][(i+std::abs(v))%32];
        score/=10;
#ifdef ORC_HD_DASH
        // Use a single side only when it clears a higher bar and the
        // combined references support the same bin and symbol phase.
        float lower=0;
        for(int v:sync)lower+=(v<0?-1:1)*lower_votes[k][(i+std::abs(v))%32];
        lower/=10;
        const float upper=2*score-lower;
        int side=0;
        if(score>=.22f && std::abs(upper-lower)>.20f && std::max(upper,lower)>=.46f){
            side=upper>lower?1:-1;
            score=std::max(upper,lower)-.06f;
        }
        if(score>best){best_lower=lower;best_upper=upper;selected_side=side;}
#endif
        if(score>best){second=best;best=score;key=k;shift=i;}
        else second=std::max(second,score);
    }
    Result candidate{-1,0,0,best,SyncStage::score};
#ifdef ORC_HD_DASH
    candidate.lower=best_lower;
    candidate.upper=best_upper;
    candidate.bin=key-8;
    candidate.phase=((start+S-56+shift*S+B)%B+S/2)/S%32;
#endif
#if defined(ORC_HD_DASH) && !defined(HD_SYNC_PLAIN)
    // A blind decode failed, but a lock predicts one block number at one
    // symbol phase. Test only that candidate: the sync pattern must clear a
    // level noise never reached even as the best of all 544 candidates, and
    // the five block bits together must agree with the expected number.
    // This only extends a lock that blind decodes established.
    auto confirm=[&](Result failed){
        if(expected_number<0 || high-low!=1) return failed;
        const int d=((expected_epoch-(start+S-56))%F+F)%F;
        const int k=(d+S/2)/S;
        if(std::abs(d-k*S)>24) return failed;
        const int at=(k+16+32*expected_number)%512;
        if(at>31) return failed;
        float score=0;
        for(int v:sync) score+=(v<0?-1:1)*votes[low][(at+16+std::abs(v))%32];
        score/=10;
        float agree=0;
        int parity=0;
        for(int i=0;i<5;i++){
            const int bit=i<4?(expected_number>>(3-i))&1:parity;
            if(i<4) parity^=bit;
            agree+=bit?-votes[low][at+i]:votes[low][at+i];
        }
        if(score<.25f || agree<5*sync_bit) return failed;
        Result r=failed;
        r.number=expected_number;
        r.epoch=(start+S-56+(at-16-expected_number*32)*S+F)%F;
        r.hz=float(e.residual+(low-8)*rate/N);
        r.best=score;
        r.stage=SyncStage::valid;
        ++confirmed;
        return r;
    };
#else
    auto confirm=[](Result failed){return failed;};
#endif
    if(best<sync_score) return confirm(candidate);
    if(best-second<sync_margin) {candidate.stage=SyncStage::margin;return confirm(candidate);}
    const int pos=(shift+16)%32;
    int number=0, parity=0;
    for(int i=0;i<5;i++){
        float v=votes[key][pos+i];
#ifdef ORC_HD_DASH
        if(selected_side<0)v=lower_votes[key][pos+i];
        if(selected_side>0)v=2*v-lower_votes[key][pos+i];
#endif
        if(std::abs(v)<sync_bit) {candidate.stage=SyncStage::weak_bit;return confirm(candidate);}
        parity^=v<0;
        if(i<4) number=number*2+(v<0);
    }
    if(parity) {candidate.stage=SyncStage::parity;return confirm(candidate);}
    const int epoch=(start+S-56+(pos-16-number*32)*S+F)%F;
    candidate.number=number;
    candidate.epoch=epoch;
    candidate.hz=float(e.residual+(key-8)*rate/N);
    candidate.stage=SyncStage::valid;
    return candidate;
}

#ifndef HD_LIVE
void reply(const char* text){
    usb_serial_jtag_write_bytes(text,strlen(text),pdMS_TO_TICKS(500));
}
bool read_bytes(void* buf,int n){
    auto ptr=static_cast<uint8_t*>(buf);
    while(n){
        int got=usb_serial_jtag_read_bytes(ptr,n,pdMS_TO_TICKS(3000));
        if(got<=0) return false;
        n-=got;ptr+=got;
    }
    return true;
}
#endif
#ifndef HD_HOST
#include "pipeline.inc"
#endif
}

#ifndef HD_LIVE
extern "C" void app_main(){
    usb_serial_jtag_driver_config_t config={1024,12288};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&config));
    // High-performance SRAM only. MALLOC_CAP_INTERNAL alone permits LP RAM.
    auto* mem=heap_caps_malloc(sizeof(Cu8Rate),MALLOC_CAP_INTERNAL|MALLOC_CAP_SIMD);
    if(!mem){reply("HD_NOMEM\n");vTaskDelay(pdMS_TO_TICKS(2000));esp_restart();}
    auto* converter=new(mem) Cu8Rate;
    unsigned slow_slots=0;
    for(auto& slot:iq){
        slot=new(std::nothrow) Pair[S];
        if(reinterpret_cast<uintptr_t>(slot)>=0x50108000u) ++slow_slots;
        if(!slot){reply("HD_NOMEM\n");vTaskDelay(pdMS_TO_TICKS(2000));esp_restart();}
    }
    plan.init();
    work=xQueueCreate(32,sizeof(Input));
    reports=xQueueCreate(3,sizeof(Report));
    if(!work || !reports || xTaskCreatePinnedToCore(consumer,"primary",4608,nullptr,4,nullptr,1)!=pdPASS){
        reply("HD_NO_WORKER\n");esp_restart();
    }
    static_assert(S==Cu8Rate::symbol);
    bool raw=false;
    int convert_us=0,peak_us=0;
    int end=0;
    char line[200];
    for(int idle=0;idle<30;){
        char cmd;
        if(!read_bytes(&cmd,1)){++idle;continue;}
        idle=0;
        if(cmd=='X') break;
        if(cmd=='T' && (end==0 || end==10*B)){
            stress(*converter);
            end=10*B;
            continue;
        }
        if(cmd=='R' || cmd=='U' || cmd=='V'){
            raw=cmd!='R';
            if(raw) converter->reset(cmd=='U'?2560000:2400000);
            convert_us=peak_us=0;
            if(end%B) break;
            writable.store(H/S);
            end=0;
            snprintf(line,sizeof(line),"HD_READY %d %u %u producer=%d lp_slots=%u\n",CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
                     unsigned(sizeof(Cu8Rate)+sizeof(iq)+4*H+sizeof(x)+sizeof(plan)+sizeof(previous)+sizeof(votes)+sizeof(timing)),
                     unsigned(esp_get_free_heap_size()),xPortGetCoreID(),slow_slots);
            reply(line);continue;
        }
        if(cmd!='S' || end>=10*B) continue;
        if(!reserve(end/S)) break;
        auto data=iq[(end%H)/S];
        const int bytes=raw?2*converter->request():4*S;
        auto* input=raw?converter->input[converter->held]:reinterpret_cast<uint8_t*>(data);
        if(!read_bytes(input,bytes)) break;
        const unsigned crc=esp_rom_crc32_le(0,input,bytes);
        if(raw){
            auto start=esp_timer_get_time();
            converter->convert(data);
            const int elapsed=esp_timer_get_time()-start;
            convert_us+=elapsed;
            peak_us=std::max(peak_us,elapsed);
        }
        const unsigned converted=raw?checksum(data):crc;
        Input in{end/S,converted,false};
        if(xQueueSend(work,&in,0)!=pdTRUE) break;
        end+=S;
        if(end%B){
            snprintf(line,sizeof(line),"HD_ACK %08x\n",crc);
        }else{
            Report r;
            if(xQueueReceive(reports,&r,pdMS_TO_TICKS(500))!=pdTRUE ||
               r.errors || r.sequence!=end/S-1 || r.core!=1) break;
            auto e=r.estimate;
            auto cur=r.result;
            snprintf(line,sizeof(line),"HD_ROW %08x %d %u %.5f %.5f %d %d %.3f %.4f %d %d %d\n",
                     crc,end,e.offset,e.strength,e.prominence,cur.number,cur.epoch,cur.hz,cur.best,
                     int(r.lock),r.timing_us,r.reference_us);
        }
        if(raw){
            const auto pos=strlen(line)-1;
            snprintf(line+pos,sizeof(line)-pos," %08x %d %d %d\n",converted,convert_us,peak_us,converter->clips);
            if(end%B==0) convert_us=peak_us=0;
        }
        reply(line);
    }
    esp_restart();
}
#endif
