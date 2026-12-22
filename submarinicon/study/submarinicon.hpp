// SPDX-License-Identifier: GPL-3.0-or-later
// Native Rack development starter. Standalone control-rate kernel only.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
namespace submarinicon {
enum class Logic { Any, One, All };
inline bool accept(int mask,int routes,Logic l) {
    const unsigned r=unsigned(routes)&15u;
    const unsigned m=unsigned(mask)&r;
    if(!m)return false;
    return l==Logic::Any || (l==Logic::One ? !(m&(m-1u)) : m==r);
}
struct Rhythm {
    int div=1, phase=0;
    bool fires(uint64_t t) const {
        const int d=std::clamp(div,1,16);
        return int(t%d)==((phase%d)+d)%d;
    }
};
struct Pattern {
    // Dub study defaults. Bass on the offbeat. R4 is accent only.
    std::array<Rhythm,4> r{{{4,2},{3,0},{5,0},{8,0}}};
    int routes[2]={1,6}, len[2]={4,4};
    Logic logic[2]={Logic::Any,Logic::Any};
};
struct Event {
    uint64_t t=0;
    int mask=0;
    bool due[2]={},clock[2]={};
    int pos[2]={};
};
struct Clock {
    uint64_t t=0;
    int pos[2]={};
    bool first[2]={true,true};
    void reset(){*this=Clock{};}
    void next(const Pattern& p) {
        for(int i=0;i<2;++i){
            pos[i]=(pos[i]+1)%std::clamp(p.len[i],1,16);
            first[i]=false;
        }
    }
    Event edge(const Pattern& p,bool play=true,bool hold=false){
        Event e; e.t=t;
        if(play){
            for(int j=0;j<4;j++) if(p.r[j].fires(t))e.mask|=1<<j;
            ++t;
        }
        for(int i=0;i<2;i++){
            const int count=std::clamp(p.len[i],1,16);
            pos[i]%=count;
            e.due[i]=accept(e.mask,p.routes[i],p.logic[i]);
            e.clock[i]=e.due[i]&&!hold;
            if(e.clock[i]&&!first[i])pos[i]=(pos[i]+1)%count;
            if(e.due[i])first[i]=false;
            e.pos[i]=pos[i];
        }
        return e;
    }
};
enum class Chord { Single, Min9, Min11, Maj9, Sus9, Min69, Dom9, Fifth, JustMin9 };
struct Tones { int count=0; double hz[8]={}; };
inline Tones voice(double anchor,Chord c,int lift,double offset=0){
    constexpr int steps[8][5]={{0},{3,10,14,19},{3,10,14,17,19},{4,11,14,19},
                                {5,10,14,19},{3,9,14,19},{4,10,14,19},{0,7,12}};
    constexpr int lengths[9]={1,4,5,4,4,4,4,3,4};
    constexpr double just[4]={1.2,1.8,2.25,3};
    Tones v;
    if(!std::isfinite(anchor)||anchor<=0||anchor>1e6||!std::isfinite(offset))return v;
    int k=std::clamp(int(c),0,8);
    double root=anchor*std::exp2(std::clamp(offset,-120.,120.)/12.);
    v.count=lengths[k];
    for(int i=0;i<v.count;i++)
        v.hz[i]=root*(k==8?just[i]:std::exp2(steps[k][i]/12.));
    if(v.count>1)for(int j=0;j<std::clamp(lift,0,7);++j){
        double x=v.hz[0];
        do{x*=2;}while(x<=v.hz[v.count-1]*(1.+1e-10));
        for(int i=1;i<v.count;++i)v.hz[i-1]=v.hz[i];
        v.hz[v.count-1]=x;
    }
    return v;
}
inline Tones study(int pass,int semis){
    if(pass==1) {
        Tones v{3,{110.,132.,165.}};
        for(int i=0;i<3;i++)v.hz[i]*=std::exp2(semis/12.);
        return v;
    }
    return voice(660./6.,Chord::Min9,0,semis);
}
// Continuous source phase. Evaluate waveform at the returned phase, then advance.
// Both parent and divided phases integrate the same instantaneous input increment.
struct DividedPhase {
    double phase=0;
    double step(double parentCycles,int divisor) {
        const double prev=phase;
        if(std::isfinite(parentCycles)){
            phase+=parentCycles/std::clamp(divisor,1,16);
            phase-=std::floor(phase);
        }
        return prev;
    }
};
struct Envelope {
    enum Stage{Idle,Attack,Hold,Decay};
    Stage stage=Idle;
    double env=0,start=0; int age=0,span=1;
    // a,d in samples. Trigger requests during attack are consumed.
    double process(bool trig,bool gate,int a,int d) {
        if(trig&&stage!=Attack){stage=Attack;age=0;start=env;span=std::max(a,1);}
        if(stage==Hold&&!gate){stage=Decay;age=0;span=std::max(d,1);}
        if(stage==Attack){
            env=start+(1.-start)*(double(++age)/span);
            if(age>=span){env=1;stage=gate?Hold:Decay;age=0;span=std::max(d,1);}
        } else if(stage==Decay){
            env=std::exp(-6.907755278982137*(double(++age)/span));
            if(age>=span){stage=Idle;env=0;}
        }
        return env;
    }
};
} // namespace submarinicon
