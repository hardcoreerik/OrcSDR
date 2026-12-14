// Decision rules in holdover.hpp, with no signal processing.
#include <cassert>
#include <cstdio>
#include <random>
#include "main/holdover.hpp"

struct R { int number=-1, epoch=0; float hz=0; };
using hd_hold::State;
using hd_hold::Verdict;
constexpr int frame=16*32*2160;

static State locked(int limit){
    State s;
    assert(s.judge(R{},R{4,1000,50},frame,limit)==Verdict::drop);
    assert(s.judge(R{4,1000,50},R{5,1000,50},frame,limit)==Verdict::lock);
    return s;
}

int main(){
    const R none{};
    for(int limit:{1,2}){
        // Nothing is held before a confirmed lock.
        State s;
        assert(s.judge(R{4,1000,0},none,frame,limit)==Verdict::drop && !s.locked);
        // Exactly `limit` missing windows, then the lock is gone.
        s=locked(limit);
        for(int i=0;i<limit;i++)assert(s.judge(none,none,frame,limit)==Verdict::hold);
        assert(s.judge(none,none,frame,limit)==Verdict::drop && !s.locked);
        // The block number advances across the gap.
        s=locked(limit);
        assert(s.judge(none,none,frame,limit)==Verdict::hold);
        assert(s.judge(none,R{7,1010,60},frame,limit)==Verdict::lock && s.held==0);
        // Conflicting number, epoch or frequency ends the lock at once.
        for(const R bad:{R{6,1000,50},R{8,1000,50},R{7,1030,50},R{7,1000,81}}){
            s=locked(limit);
            assert(s.judge(none,none,frame,limit)==Verdict::hold);
            assert(s.judge(none,bad,frame,limit)==Verdict::drop && !s.locked);
        }
        // Epoch comparison wraps around the frame.
        s=State{};
        assert(s.judge(R{15,frame-10,0},R{0,8,0},frame,limit)==Verdict::lock);
    }
    // limit 0 is the plain two-window rule, on any input sequence.
    std::mt19937 rng(7);
    State s;R previous;
    for(int i=0;i<200000;i++){
        R current;
        if(rng()%4){
            current.number=int((previous.number+1+(rng()%5==0))&15);
            current.epoch=int(rng()%8==0?rng()%100:0);
            current.hz=float(rng()%8==0?100:0);
        }
        const bool plain=previous.number>=0 && current.number==(previous.number+1)%16 &&
            std::abs(current.epoch-previous.epoch)<=24 && std::abs(current.hz-previous.hz)<=30;
        assert((s.judge(previous,current,frame,0)==Verdict::lock)==plain);
        previous=current;
    }
    std::puts("holdover rules PASS");
}
