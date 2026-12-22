// SPDX-License-Identifier: GPL-3.0-or-later
// MAMA64 timing and voice study. C++17, offline only.
// From d0pe1/d0pelabs (tested at eee0e4fc):
// g++ -O2 -std=c++17 -Ifdam/dsp/include mama64_study.cpp -o mama64_study
// Running overwrites MAMA64_145.wav and MAMA64_events.csv in the working directory.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <vector>
#include <fdam/parts.hpp>
#include <fdam/osc.hpp>
#include <fdam/oversample.hpp>
namespace m64 {
constexpr int SR = 48000, OS = 2, N = 64;
constexpr double bpm = 145, quarter = SR * 60.0 / bpm;
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
// Score time x, half-pair I in quarters, share of the pair given to the onbeat.
double warp(double x, double I, double share) {
    double start = std::floor(x / (2*I)) * (2*I);
    double r = x-start;
    return start + 2*share*std::min(r,I) + 2*(1-share)*std::max(0.,r-I);
}
int address(double v, int length) {
    return std::min(length-1, int(std::floor(std::clamp((v+5.)/10.,0.,1.)*length)));
}
struct Step {
    int note, eighths, pulses;
    bool rest, glide, accent;
    float cutoff, mix;
};
using Pattern = std::array<Step,N>;
struct Event {
    int begin,end,note;
    bool join,glide,accent;
    float cutoff,mix;
    bool operator==(const Event& e) const {
        return begin==e.begin && end==e.end && note==e.note && join==e.join &&
            glide==e.glide && accent==e.accent && cutoff==e.cutoff && mix==e.mix;
    }
};
Step perform(int k,int pass) {
    // All four passes keep this pitch row. C and D advance the other rows independently.
    constexpr int notes[16]={33,33,45,36,33,43,33,40,33,33,36,43,33,45,40,36};
    constexpr int widths[16]={3,2,8,4,2,3,2,4,3,3,8,4,2,2,3,4};
    constexpr int art[7]={3,8,5,2,4,8,3};
    constexpr float colour[8]={0,.6f,-.2f,.25f,-.1f,1.05f,.28f,.8f};
    const int p=k%16;
    Step s{notes[p],widths[p],p==14?2:1,p==1||p==6||p==9||p==12,
           p==3||p==11,p==0||p==5||p==10,0.f,0.f};
    if(pass>=2) {
        s.eighths=art[k%7];
        s.glide=k%7==2||k%7==6;
        s.pulses=k%7==3?2:1;
        s.accent=k%5==0||k%5==3;
    }
    if(pass==3) {
        // Sample a bipolar gesture at each onset.
        int j=address(4.95*std::sin(k*.39),8);
        s.cutoff=colour[j];
        s.mix=.10f+.8f*j/7;
    }
    return s;
}
template<class Read> std::vector<Event> schedule(Read read,double share) {
    std::vector<Event> ev;
    auto frame=[=](double x){return int(std::llround(quarter*warp(x,1./3.,share)));};
    bool tied=false;
    for(int k=0;k<N;k++) {
        const auto s=read(k);
        if(s.rest){tied=false;continue;}
        for(int j=0;j<s.pulses;j++) {
            double u=(k+double(j)/s.pulses)*.25;
            double v=(k+double(j+1)/s.pulses)*.25;
            int a=frame(u), b=frame(v);
            bool more=j+1<s.pulses;
            int z=frame(u+(v-u)*s.eighths/8.);
            z=std::clamp(z,a+1,b-(more?1:0));
            bool join=tied&&j==0;
            ev.push_back({a,z,s.note,join,j==0&&s.glide,j==0&&s.accent,s.cutoff,s.mix});
        }
        tied=s.eighths==8;
    }
    return ev;
}
std::vector<float> render(const std::vector<Event>& ev) {
    fdam::Osc saw, pulse;
    saw.shape=2; pulse.shape=3.63f;
    fdam::Decimator dec;
    dec.factor=OS;
    fdam::Ladder ladder;
    double pitch=33, target=33, env=0, accent=0, tone=0, colour=0;
    double wantedTone=0,wantedColour=0;
    // Approximate AC coupling at the filter input, then remove residual DC for audition.
    double dcIn=0,dcOut=0;
    const double hpIn=-std::expm1(-2*3.14159265358979*8/(OS*SR));
    const double hpOut=-std::expm1(-2*3.14159265358979*12/SR);
    bool gate=false;
    int off=-1;
    size_t i=0;
    std::vector<float> output(int(std::llround(16*quarter)));
    auto coeff=[](double ms){return -std::expm1(-1000/(ms*SR*OS));};
    const double slide=coeff(24),bright=coeff(3), attack=coeff(1.0), decay=coeff(35), fade=coeff(42);
    for(int n=0;n<int(output.size());n++) {
        if(i<ev.size()&&ev[i].begin==n) {
            const Event& e=ev[i++];
            require(!e.join || (gate&&off==n),"broken tie");
            // Sustain stays on. Separated events reattack from the current level.
            target=e.note;
            if(!e.glide) pitch=target;
            if(e.accent) accent=1;
            wantedTone=e.cutoff; wantedColour=e.mix;
            off=e.end;
            gate=true;
        } else if(n>=off) gate=false;
        float sub[4]{}; // Decimator accepts up to four oversamples.
        for(int j=0;j<OS;j++) {
            pitch+=slide*(target-pitch);
            env+=(gate?attack:decay)*((gate?1.:0.)-env);
            accent*=1-fade;
            tone+=bright*(wantedTone-tone);
            colour+=bright*(wantedColour-colour);
            const float inc=float(440*std::exp2((pitch-69)/12)/(SR*OS));
            const float a=saw.process(inc), b=pulse.process(inc);
            const float x=a+float(colour)*(b-a);
            const float fc=float(125*std::exp2(2.2*env+1.62*accent+tone));
            dcIn+=hpIn*(x-dcIn);
            ladder.process(.56f*float(x-dcIn),fc,3.16f,SR*OS,.14f);
            sub[j]=float(std::tanh(2.15*ladder.lp*env*(.76+.34*accent)));
        }
        double z=dec.process(sub);
        dcOut+=hpOut*(z-dcOut);
        output[n]=float(z-dcOut);
        require(std::isfinite(output[n]),"nonfinite output");
    }
    require(i==ev.size(),"dropped event");
    return output;
}
void tests() {
    for(int n=1;n<=64;n++) {
        require(address(-5,n)==0 && address(5,n)==n-1,"address rail");
        for(int j=0;j<n;j++) require(address((j+.5)*10/n-5,n)==j,"address bin");
    }
    for(int i=0;i<8;i++) for(double group:{1.,1.5,2./3.}) {
        double I=std::ldexp(8.,-i)*group;
        for(double s:{.1,.39,.5,.61,.9}) {
            for(int j=0;j<=32;j++) {
                double x=2*I*j;
                require(std::abs(warp(x,I,s)-x)<1e-10,"swing pair drift");
                require(std::abs(warp(x+I,I,s)-x-2*s*I)<1e-10,"swing split");
            }
        }
    }
    require(std::abs(warp(.5,1./3,.61)-.5366666666666666)<1e-12,"straddled step");
    Pattern p{};
    p.fill({48,4,1,true,false,false,0,0});
    p[0]={33,8,1,false,false,true,0,0};
    p[1]={40,8,1,false,true,false,0,0};
    p[3]={45,4,4,false,false,false,0,0};
    auto e=schedule([&](int k){return p[k];},.5);
    require(e.size()==6 && e[1].join && e[1].glide && e[1].begin==e[0].end,"legato");
    require(!e[2].join && e[2].begin==int(std::llround(.75*quarter)),"rest");
    for(size_t j=2;j+1<e.size();j++) require(e[j].end<e[j+1].begin,"ratchet gap");
    std::cout<<"Address, swing, tie, rest and ratchet checks passed.\n";
}
void wav(const std::vector<float>& audio) {
    std::ofstream out("MAMA64_145.wav",std::ios::binary);
    auto put=[&](uint32_t x,int len){for(int i=0;i<len;i++) out.put(char((x>>(8*i))&255));};
    out<<"RIFF";put(uint32_t(36+audio.size()*2),4);out<<"WAVEfmt ";put(16,4);
    put(1,2);put(1,2);put(SR,4);put(SR*2,4);put(2,2);put(16,2);out<<"data";put(uint32_t(audio.size()*2),4);
    float peak=0;
    for(float x:audio) peak=std::max(peak,std::abs(x));
    require(peak>.001,"silence");
    for(float x:audio) put(uint16_t(std::lround(23300*x/peak)),2);
    out.close();
    require(bool(out),"wav write");
}
int run(){
    tests();
    std::vector<float> audio;
    std::ofstream csv("MAMA64_events.csv");
    csv<<"pass,start_sample,end_sample,midi,tied_in,glide,accent,cutoff_oct,mix\n";
    for(int pass=0;pass<4;pass++) {
        double share=pass==0?.50:.61;
        Pattern printed;
        auto events=schedule([&](int k){return printed[k]=perform(k,pass);},share);
        auto replay=schedule([&](int k){return printed[k];},share);
        require(events==replay,"different event trace");
        auto take=render(events);
        require(take==render(replay),"different cold-start waveform");
        std::cout<<char('A'+pass)<<"  "<<std::fixed<<std::setprecision(3)<<double(audio.size())/SR
                 <<" s  "<<events.size()<<" events, replay identical\n";
        for(auto& e:events) csv<<char('A'+pass)<<','<<audio.size()+e.begin<<','<<audio.size()+e.end
          <<','<<e.note<<','<<e.join<<','<<e.glide<<','<<e.accent<<','<<e.cutoff<<','<<e.mix<<'\n';
        for(size_t i=0;i<take.size();i++) {
            double gain=std::min(1.,std::min(double(i)/96,double(take.size()-1-i)/480));
            audio.push_back(float(gain*take[i]));
        }
    }
    csv.close();require(bool(csv),"csv write");wav(audio);return 0;
}
} // namespace m64
int main(){return m64::run();}
