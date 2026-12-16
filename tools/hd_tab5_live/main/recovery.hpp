#pragma once
#include <cstdint>
#include <cstddef>

namespace hd_recovery {
struct Block {
    unsigned service,samples;
};

// The speaker consumes interleaved stereo samples. Fade only the last
// two milliseconds of an unfinished block when changing programs.
inline Block finish_service(int16_t* pcm,unsigned samples,unsigned service){
    if(!pcm || !samples || samples%2)return {};
    const unsigned count=samples<192?samples/2:96;
    auto* tail=pcm+samples-2*count;
    for(unsigned i=0;i<count;++i){
        const int gain=int(count-i-1);
        for(unsigned c=0;c<2;++c)
            tail[2*i+c]=int(tail[2*i+c])*gain/int(count);
    }
    return {service,samples};
}

template<std::size_t N>
inline unsigned front_service(const Block (&ring)[N],unsigned queued,unsigned occupied){
    if(!queued || !occupied)return 0;
    return ring[(queued>occupied?queued-occupied:0)%N].service;
}

// Two P1 frames carry about 2.97 s of audio. Ignore one cold start
// outlier, but keep the FM bridge if the decoder cannot sustain playback.
enum class Decision { wait, start, decline };
struct Admission {
    uint64_t previous=0;
    unsigned samples=0;
    Decision observe(uint64_t us){
        ++samples;
        if(samples>=2 && us+previous<=2972000)return Decision::start;
        previous=us;
        return samples>=3?Decision::decline:Decision::wait;
    }
};
// Elapsed milliseconds since this stream started. Acquisition needs time
// for the interleaver. Once playing, a drained ring has a shorter deadline.
struct BufferWatch {
    uint32_t last_audio=0;
    bool started=false;
    // Underruns alone never end a session: playback rebuffers. Only a long
    // stretch with no audio at all does.
    bool expired(uint32_t elapsed,bool playing){
        if(playing){started=true;last_audio=elapsed;}
        return elapsed-last_audio >= (started?8000u:16000u);
    }
};

// Owned by the radio task. Avoid repeatedly interrupting analog-only FM.
struct Retry {
    uint32_t frequency=0,at=0,cooldown=0;
    void finished(uint32_t hz,uint32_t now,bool received,bool muted=false){
        frequency=hz;
        at=now;
        // A mute before the first decoded frame says nothing about RF.
        cooldown=muted?0u:(received?15000u:300000u);
    }
    bool allowed(uint32_t hz,uint32_t now)const{
        return hz!=frequency || now-at>=cooldown;
    }
};
constexpr bool retrySecondary(unsigned service,bool userStopped){
    return service>=2 && service<=8 && !userStopped;
}
}
