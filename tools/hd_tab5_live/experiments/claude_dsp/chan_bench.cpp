// Channel-estimate test bed for the live HD Radio receiver.
// A synthetic MP1-like transmitter (the inverse of the receiver's own mapping,
// as in hold_bench.cpp) feeds a channel model: multipath taps with Rayleigh
// fading (sum of sinusoids, Clarke spectrum), white noise at a set per-carrier
// Es/N0, and an optional carrier offset. The real consumer(), observe(), SIS,
// P1 capture and P1 FEC run unmodified; only FreeRTOS is stubbed.
// It proves nothing about over-the-air compatibility; it compares estimators.
//
// Reported per run:
//   ber   coded-bit errors before FEC, over all cells of published frames
//   era   cells with soft value 0 (erasures), per mille
//   pub   frames published by the capture, good = decoded and matching
// Usage: chan_bench [profile] [esn0_lo esn0_hi step] [seeds]
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

static int64_t esp_timer_get_time(){
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
#define EXT_RAM_BSS_ATTR
#define HD_HOST
#define HD_LIVE
#define HD_SPEAKER
#define HD_STORE_PATH
#define ORC_HD_DASH
#define HD_SOFT_STATS
using QueueHandle_t=void*;
#define pdTRUE 1
#define portMAX_DELAY 0
#define configTICK_RATE_HZ 1000
static int xQueueReceive(QueueHandle_t,void* out,int);
static int xQueueSend(QueueHandle_t,const void* in,int);
static int xPortGetCoreID(){return 1;}
static unsigned uxTaskGetStackHighWaterMark(void*){return 0;}
static void vTaskDelay(int){}
namespace { static void publish_live(int,int); }
#include "../../../hd_tab5_ram/main/bench.cpp"
namespace {
#include "../../../hd_tab5_ram/main/pipeline.inc"
}

#ifndef CB_FRAMES
#define CB_FRAMES 10
#endif
constexpr int kFrames=CB_FRAMES, kSymbols=kFrames*512, kCells=16*32*720, kLead=713;
constexpr double kAmplitude=80;
constexpr int kOccupied=382;   // reference and data bins, both sidebands

static std::vector<std::vector<uint8_t>> payloads;
static std::vector<std::vector<uint8_t>> cells;

static void encode_frame(unsigned seed){
    std::mt19937 rng(seed);
    std::vector<uint8_t> bytes(n/8), u(n), out(kCells,0);
    for(auto& b:bytes)b=uint8_t(rng());
    unsigned scramble=1023;
    for(unsigned i=0;i<n;i++){
        const unsigned bit=(scramble^(scramble>>9))&1;
        u[i]=((bytes[i/8]>>(i%8))&1)^bit;
        scramble=(scramble>>1)|(bit<<10);
    }
    unsigned state=0,k=0;
    for(unsigned i=n-6;i<n;i++)state=(state>>1)|(u[i]<<5);
    for(unsigned i=0;i<n;i++){
        const unsigned w=(unsigned(u[i])<<6)|state;
        out[cell(k++)]=sis::Decoder::parity(w&0133);
        out[cell(k++)]=sis::Decoder::parity(w&0171);
        if(!(i&1))out[cell(k++)]=sis::Decoder::parity(w&0165);
        state=w>>1;
    }
    for(int block=0;block<16;block++){
        sis::Word word;
        auto set=[&](int at,unsigned v){if(v)word.bytes[at/8]|=1<<(7-at%8);};
        for(int i=1;i<68;i++)set(i,rng()&1);
        unsigned reg=0;
        for(int i=67;i>=-16;--i){
            reg=reg*2+(i>=0?word.field(i,1):0);
            if(reg&65536)reg^=0x1080b;
        }
        unsigned crc=0;
        for(int i=0;i<16;++i)crc=crc*2+((reg>>i)&1);
        const unsigned check=(crc^0x955)&4095;
        for(int i=0;i<12;i++)set(68+i,(check>>(11-i))&1);
        if(!word.valid())std::exit(3);
        uint8_t v[80],q[200];
        unsigned seed2=1023;
        for(int i=0;i<80;i++){
            const unsigned bit=(seed2^(seed2>>9))&1;
            v[i]=((word.bytes[i/8]>>(i%8))&1)^bit;
            seed2=(seed2>>1)|(bit<<10);
        }
        unsigned s=0,at=0;
        for(int i=74;i<80;i++)s=(s>>1)|(v[i]<<5);
        for(int i=0;i<80;i++){
            const unsigned w=(unsigned(v[i])<<6)|s;
            q[at++]=sis::Decoder::parity(w&0133);
            q[at++]=sis::Decoder::parity(w&0171);
            if(!(i&1))q[at++]=sis::Decoder::parity(w&0165);
            s=w>>1;
        }
        constexpr int positions[]={18,29,8,19,30,9,20,31,10,21};
        constexpr int cols[]={1,12,23,34,9,20,31,6,17,28};
        constexpr int order[]={5,1,9,3,7,4,8,0,6,2};
        for(int i=0;i<10;i++)for(int j=0;j<20;j++){
            const int p=2*order[j%10]+j/10;
            out[((block*32+positions[i])*20+p)*36+cols[i]]=q[20*i+j];
        }
    }
    payloads.push_back(bytes);cells.push_back(out);
}

// One multipath tap: delay in samples at 744187.5 Hz, power in dB.
struct Tap { int delay; double db; };
struct Profile {
    const char* name;
    std::vector<Tap> taps;
    double doppler_hz;   // 0 = static taps
    double cfo_hz=0;
    double cut=0;        // >0: the station goes off air at this fraction
};
static size_t cut_sample;   // first sample with no station, 0 = never

static const std::vector<Profile> profiles={
    {"awgn",{{0,0}},0},
    {"flat5",{{0,0}},5},             // whole-band Rayleigh fade, walking/slow car
    {"flat10",{{0,0}},10},           // about 115 km/h at 92 MHz
    {"flat20",{{0,0}},20},
    {"static3",{{0,0},{4,-4},{11,-9}},0},   // frequency-selective, no motion
    {"urban5",{{0,0},{2,-3},{5,-6},{9,-10},{14,-15}},5},
    {"urban10",{{0,0},{2,-3},{5,-6},{9,-10},{14,-15}},10},
    {"urban20",{{0,0},{2,-3},{5,-6},{9,-10},{14,-15}},20},
    {"urban60",{{0,0},{2,-3},{5,-6},{9,-10},{14,-15}},60},
    {"echo30",{{0,0},{30,-3}},10},   // strong late echo, deep notches
    {"cut",{{0,0}},0,0,.5},          // off air halfway: no lock may survive
    {"cutf10",{{0,0}},10,0,.5},
};

struct Fading {
    static constexpr int N=16;
    double w[N],phase[N],scale;
    void init(std::mt19937& rng,double fd,double power){
        std::uniform_real_distribution<double> u(0,2*pi);
        const double theta=u(rng);
        for(int i=0;i<N;i++){
            w[i]=2*pi*fd*std::cos((2*pi*i+theta)/N);
            phase[i]=u(rng);
        }
        scale=std::sqrt(power/N);
    }
    std::complex<double> at(double t)const{
        std::complex<double> g{};
        for(int i=0;i<N;i++)g+=std::polar(1.0,w[i]*t+phase[i]);
        return g*scale;
    }
};

static std::vector<C> clean;   // noiseless transmitter output
static double clean_power=0;

static void build_clean(){
    primary_fft::Plan ifft;ifft.init();
    clean.assign(size_t(kLead)+size_t(kSymbols)*S,C{});
    static C in[primary_fft::length];
    double acc=0;size_t at=kLead;
    for(int s=0;s<kSymbols;s++){
        const int frame=s/512,row=s%32,count=(s/32)%16;
        const auto& c=cells[frame];
        const int base=(s%512)*720;
        std::fill_n(in,primary_fft::length,C{});
        auto put=[&](int bin,C v){in[ifft.reverse[(bin+2048)%2048]]=std::conj(v*float(kAmplitude));};
        for(int group=0;group<20;group++){
            const int lo=group<10?-546+19*group:356+19*(group-10);
            for(int e=0;e<2;e++){
                const int ref=lo+19*e;
                const float sign=float(sis::Decoder::sign(ref,row,count));
                put(ref,C(sign,sign));
            }
            for(int d=1;d<=18;d++)
                put(lo+d,C(c[base+group*36+(d-1)*2]?1:-1,c[base+group*36+(d-1)*2+1]?1:-1));
        }
        ifft.transform(in);
        for(int i=0;i<S;i++){
            const C v=std::conj(in[i%2048]);
            clean[at++]=v;acc+=std::norm(v);
        }
    }
    clean_power=acc/(double(kSymbols)*S);
}

static std::vector<int16_t> transmit(const Profile& p,double esn0_db,unsigned seed){
    std::mt19937 rng(seed*7919u+17);
    std::vector<Fading> fade(p.taps.size());
    double total=0;
    for(const auto& t:p.taps)total+=std::pow(10,t.db/10);
    for(size_t k=0;k<p.taps.size();k++)fade[k].init(rng,p.doppler_hz,std::pow(10,p.taps[k].db/10)/total);
    // Per-carrier Es/N0: signal power per occupied bin over noise power per bin.
    const double snr=std::pow(10,esn0_db/10);
    const double sigma=std::sqrt(clean_power*2048/(kOccupied*2*snr));
    std::normal_distribution<double> noise(0,sigma);
    std::vector<int16_t> out(clean.size()*2);
    cut_sample=p.cut>0?size_t(p.cut*double(clean.size())):0;
    std::vector<std::complex<double>> g(p.taps.size());
    double phase=0;
    const double step=2*pi*p.cfo_hz/double(rate);
    for(size_t i=0;i<clean.size();i++){
        if(i%64==0){
            for(size_t k=0;k<p.taps.size();k++)
                g[k]=p.doppler_hz>0?fade[k].at(double(i)/double(rate)):std::sqrt(std::pow(10,p.taps[k].db/10)/total);
        }
        std::complex<double> y{};
        for(size_t k=0;k<p.taps.size();k++){
            const size_t d=p.taps[k].delay;
            if(i>=d)y+=g[k]*std::complex<double>(clean[i-d].real(),clean[i-d].imag());
        }
        if(step!=0){y*=std::polar(1.0,phase);phase+=step;}
        if(cut_sample && i>=cut_sample)y=0;
        out[2*i]=int16_t(std::clamp(y.real()+noise(rng),-32767.0,32767.0));
        out[2*i+1]=int16_t(std::clamp(y.imag()+noise(rng),-32767.0,32767.0));
    }
    return out;
}

struct Tally {
    int published=0,verified=0,locks=0,windows=0,late=0;
    long long bits=0,errors=0,erased=0;
    double m1=0,m2=0;long long mn=0;
    double snr_db()const{
        if(!mn)return 0;
        const double a=m1/mn,b=m2/mn;
        return 10*std::log10(a*a/std::max(1e-9,b-a*a));
    }
};
static Tally tally;
static const std::vector<int16_t>* stream_data;
static int next_symbol,sequence;
struct End {};

static int xQueueReceive(QueueHandle_t,void* out,int){
    const size_t at=size_t(next_symbol)*S;
    if((at+S)*2>stream_data->size())throw End{};
    auto* data=iq[sequence%(H/S)];
    std::memcpy(data,stream_data->data()+at*2,sizeof(int16_t)*2*S);
    *static_cast<Input*>(out)={sequence,0,false};
    ++sequence;++next_symbol;
    return pdTRUE;
}
static int xQueueSend(QueueHandle_t,const void* in,int){
    const auto& r=*static_cast<const Report*>(in);
    ++tally.windows;
    if(r.lock)++tally.locks;
    // A lock judged on a window that began after the station went off air.
    if(r.lock && cut_sample && size_t(next_symbol-37)*S>cut_sample)++tally.late;
    static const bool verbose=std::getenv("CB_VERBOSE")!=nullptr;
    if(verbose)
        std::printf("w %4d lock=%d held=%d number=%2d stage=%d best=%.3f hz=%+.1f next=%3d broken=%u pub=%d\n",
            r.sequence/32,int(r.lock),int(r.held),r.result.number,int(r.result.stage),r.result.best,
            r.result.hz,capture.next,capture.broken,tally.published);
    return pdTRUE;
}
namespace {
static void publish_live(int number,int){
    const int slot=number%capture_limit;
    const Bank& bank=slot<2?target_workspace->bank[slot]:extra_banks[slot-2];
    // Which transmitted frame is this? Pick the one with the fewest hard errors.
    long long best=-1;int frame=-1;
    long long erased=0;
    for(int i=0;i<metrics;i++){
        const int v=bank[layout::physical(i)];
        erased+=!v;
        if(v){tally.m1+=std::abs(v);tally.m2+=double(v)*v;++tally.mn;}
    }
    for(int f=0;f<kFrames;f++){
        long long errors=0;
        const auto& c=cells[f];
        for(int i=0;i<metrics;i++){
            const int v=bank[layout::physical(i)];
            if(v && (v>0)!=(c[i]!=0))++errors;
        }
        if(best<0||errors<best){best=errors;frame=f;}
    }
    (void)frame;
    tally.bits+=metrics;tally.errors+=best;tally.erased+=erased;
    Job job;
    while(job.running())job.step(bank);
    ++tally.published;
    if(job.ready())
        for(const auto& p:payloads)
            if(!std::memcmp(target_workspace->bytes,p.data(),n/8)){++tally.verified;break;}
    consumed.fetch_add(1);
}
}

static void run(const std::vector<int16_t>& data){
    tally={};stream_data=&data;next_symbol=sequence=0;
    capture=Capture{};consumed=0;station.clear();predicted_hz=0;writable=H/S;
    try{consumer(nullptr);}catch(const End&){}
}

static int replay_file(const char* path){
    std::FILE* f=std::fopen(path,"rb");
    if(!f){std::perror(path);return 2;}
    std::vector<int16_t> data;
    int16_t buf[8192];size_t got;
    while((got=std::fread(buf,sizeof(int16_t),8192,f))>0)data.insert(data.end(),buf,buf+got);
    std::fclose(f);
    soft_start_anywhere=true;
    run(data);
    // Every symbol the capture took, including a frame it later discarded.
    const double n=double(capture.soft_n);
    const double a=n?capture.soft_abs/n:0,b=n?capture.soft_sq/n:0;
    std::printf("file %s samples %zu locks %d symbols %lld snr_db %.2f\n",path,data.size()/2,
        tally.locks,capture.soft_n/720,n?10*std::log10(a*a/std::max(1e-9,b-a*a)):0.0);
    return 0;
}

int main(int argc,char** argv){
    static Workspace workspace;static Bank banks[2];static std::vector<int16_t> ring(2*H);
    target_workspace=&workspace;extra_banks=banks;
    for(int i=0;i<H/S;i++)iq[i]=reinterpret_cast<Pair*>(ring.data())+i*S;
    plan.init();station.init();
    if(argc>2 && !std::strcmp(argv[1],"file"))return replay_file(argv[2]);
    for(int f=0;f<kFrames;f++)encode_frame(100+f);
    build_clean();

    const char* only=argc>1?argv[1]:"all";
    const double lo=argc>2?std::atof(argv[2]):4, hi=argc>3?std::atof(argv[3]):10,
                 step=argc>4?std::atof(argv[4]):1;
    const int seeds=argc>5?std::atoi(argv[5]):2;
    std::printf("%-9s %6s %4s %5s %5s %8s %7s %5s\n","profile","esn0","seed","locks","pub","ber%","era/k","good");
    for(const auto& p:profiles){
        if(std::strcmp(only,"all") && std::strcmp(only,p.name))continue;
        for(double e=lo;e<=hi+1e-9;e+=step){
            int pub=0,good=0;long long bits=0,errors=0,erased=0;
            for(int s=1;s<=seeds;s++){
                const auto data=transmit(p,e,unsigned(s));
                run(data);
                std::printf("%-9s %6.1f %4d %5d %5d %8.3f %7.2f %5d  proxy %.2f late %d confirmed %u\n",p.name,e,s,tally.locks,
                    tally.published,tally.bits?100.0*tally.errors/tally.bits:0,
                    tally.bits?1000.0*tally.erased/tally.bits:0,tally.verified,tally.snr_db(),tally.late,confirmed);
                confirmed=0;
                std::fflush(stdout);
                pub+=tally.published;good+=tally.verified;
                bits+=tally.bits;errors+=tally.errors;erased+=tally.erased;
            }
            std::printf("%-9s %6.1f  sum       %5d %8.3f %7.2f %5d\n",p.name,e,pub,
                bits?100.0*errors/bits:0,bits?1000.0*erased/bits:0,good);
        }
    }
    return 0;
}
