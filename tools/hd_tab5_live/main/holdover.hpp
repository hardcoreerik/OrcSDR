#pragma once
#include <algorithm>
#include <cmath>
#include <cstdlib>

// Bounded holdover across short fades. It only preserves a lock that real
// reference decodes established, and only a real decode can renew it: a held
// window is never a lock. limit 0 behaves exactly like the plain two-window rule.
namespace hd_hold {
enum class Verdict { drop, lock, hold };

struct State {
    bool locked=false;
    int number=0, epoch=0, held=0;
    float hz=0;

    // previous and current are observe() results; number < 0 means no decode.
    template<class Result>
    Verdict judge(const Result& previous,const Result& current,int frame,int limit){
        auto follows=[&](int from_number,int from_epoch,float from_hz,int steps){
            const int dt=std::abs(current.epoch-from_epoch);
            return current.number>=0 && current.number==(from_number+steps)%16 &&
                std::min(dt,frame-dt)<=24 && std::abs(current.hz-from_hz)<=30;
        };
        if(locked){
            if(follows(number,epoch,hz,held+1)) return take(current);
            // Only a missing decode is held. A conflicting one ends the lock.
            if(current.number<0 && held<limit){ ++held; return Verdict::hold; }
            *this={};
            return Verdict::drop;
        }
        if(previous.number>=0 && follows(previous.number,previous.epoch,previous.hz,1))
            return take(current);
        return Verdict::drop;
    }
    template<class Result>
    Verdict take(const Result& r){
        locked=true;held=0;number=r.number;epoch=r.epoch;hz=r.hz;
        return Verdict::lock;
    }
};
} // namespace hd_hold
