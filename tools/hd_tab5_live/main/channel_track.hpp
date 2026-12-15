#pragma once
// Reference-carrier channel tracking across symbols, per sideband.
//
// Each symbol brings 11 raw reference estimates per sideband. Averaging them
// over time removes noise, but lags a channel that is changing. The tracker
// runs a small bank of exponential averages, from none (alpha 1) to strong,
// and for every symbol uses the one that has recently predicted the incoming
// references best. Prediction error = noise + that average's own noise + its
// lag, so a steady channel picks strong averaging and a fast one picks little.
//
// Before comparing or updating, each history is fitted to the new symbol's
// common gain and phase: a change shared by all carriers (carrier drift, a
// flat fade) is not lag, and the caller normalizes common gain anyway.
#include <complex>
#include <cmath>

namespace hd_channel {
using Z=std::complex<float>;

class Tracker {
public:
    static constexpr int refs=11, choices=4;
    static constexpr float alpha[choices]={1.f,.5f,.25f,.125f};
    // Prediction error memory, in symbols: long enough to rank the choices
    // reliably at low SNR, short against a fade.
    static constexpr float forget=1.f/16;

    void reset(){ready[0]=ready[1]=false;}

    // Replace raw with the tracked estimate. side: 0 lower, 1 upper.
    void track(int side,Z (&raw)[refs]){
        auto& s=sides[side];
        if(!ready[side]){
            for(int a=0;a<choices;++a){
                for(int j=0;j<refs;++j)s.h[a][j]=raw[j];
                s.error[a]=0;
            }
            ready[side]=true;
            return;
        }
        int best=0;
        for(int a=0;a<choices;++a){
            // Least-squares common gain and phase from history to this symbol.
            Z c{};
            float q=0;
            for(int j=0;j<refs;++j){c+=raw[j]*std::conj(s.h[a][j]);q+=std::norm(s.h[a][j]);}
            const Z rot=q>0?c/q:Z(1,0);
            float e=0,p=0;
            for(int j=0;j<refs;++j){
                const Z old=s.h[a][j]*rot;
                e+=std::norm(raw[j]-old);
                p+=std::norm(raw[j]);
                s.h[a][j]=old+alpha[a]*(raw[j]-old);
            }
            // Relative error, so a gain change does not favour one choice.
            const float r=p>0?e/p:0;
            s.error[a]+=forget*(r-s.error[a]);
            if(s.error[a]<s.error[best])best=a;
        }
#ifdef HD_CE_FORCE
        best=HD_CE_FORCE;   // test bed only: pin one choice
#endif
        for(int j=0;j<refs;++j)raw[j]=s.h[best][j];
        last_choice[side]=best;
    }
    int choice(int side)const{return last_choice[side];}

private:
    struct Side { Z h[choices][refs]; float error[choices]; };
    Side sides[2]{};
    bool ready[2]{};
    int last_choice[2]{};
};
}
