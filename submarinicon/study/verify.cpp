// SPDX-License-Identifier: GPL-3.0-or-later
// C++17. Verify against the JS renderer's events.csv, including the per-tone pitches.
#include "submarinicon.hpp"
#include <iostream>
#include <sstream>
#include <fstream>
#include <stdexcept>
using namespace submarinicon;
static void check(bool b,const char* s){if(!b)throw std::runtime_error(s);}
int main(int argc,char** argv){
    for(int m=0;m<16;m++)for(int routes=0;routes<16;routes++){
        int n=0,nr=0;
        for(int j=0;j<4;j++)if((routes>>j)&1){nr++;n+=(m>>j)&1;}
        check(accept(m,routes,Logic::Any)==(n>0),"ANY");
        check(accept(m,routes,Logic::One)==(n==1),"ONE");
        check(accept(m,routes,Logic::All)==(nr>0&&n==nr),"ALL");
    }
    Clock q; Pattern p;
    check(q.edge(p).pos[1]==0,"downbeat");
    for(int i=0;i<40;i++)check(q.edge(p,false).mask==0&&q.t==1,"stop");
    q.reset();check(q.edge(p,true,true).due[1],"held reset rhythm");
    q.next(p);check(q.pos[1]==1,"next held");
    q.edge(p);q.edge(p);check(q.edge(p).pos[1]==2,"release");
    DividedPhase ph;
    for(int i=0;i<48000;i++)ph.step(660./48000,6);
    check(std::abs(std::remainder(ph.phase,1.))<1e-9,"phase");
    Envelope a,b;
    for(int i=0;i<5;i++){a.process(i==0||i==3,false,5,8);b.process(i==0||i==3,false,2,8);}
    check(a.env==1&&b.env==1,"independent attacks");
    check(voice(110,Chord::JustMin9,0).hz[1]==198.,"just");
    check(std::abs(voice(110,Chord::Min9,1).hz[3]-523.25113)<1e-4,"lift");
    std::ifstream in(argc>1?argv[1]:"events.csv");std::string line,x;
    check(bool(std::getline(in,line)),"missing events.csv");
    int n=0,voices=0;
    while(std::getline(in,line)){
        int pass=n/64+1,t=n%64;
        if(!t)q.reset();
        auto e=q.edge(p);
        std::istringstream row(line);
        auto val=[&](){check(bool(std::getline(row,x,',')),"missing field");return std::stoi(x);};
        check(val()==pass,"pass");std::getline(row,x,',');
        check(val()==t,"tick");
        int sample=int(std::lround(48000.*15*t/145.));
        check(val()==sample,"local sample");
        check(val()==sample+(pass-1)*int(std::lround(48000.*15*64/145.)),"file sample");
        check(val()==e.mask,"mask");
        check(val()==e.due[0],"bass");
        check(val()==e.due[1],"stab");
        check(val()==1+e.pos[1],"step");
        const int transpose[4]={0,0,5,-2};int offset=transpose[e.pos[1]];
        check(val()==offset,"transpose");
        check(val()==(pass==5&&e.due[1]&&(e.mask&4)),"send");
        if(e.due[1]){
            auto v=study(pass,offset);
            double f;
            for(int j=0;j<v.count;j++){
                check(bool(row>>f)&&std::abs(v.hz[j]-f)<=.0000501,"pitch");
                voices++;
            }
            check(!(row>>f),"extra tone");
        }
        n++;
    }
    check(n==320,"row count");
    std::cout<<"OK: "<<n<<" clocks, "<<voices<<" pitch comparisons, 768 logic cases, transport, phase, envelopes and tuning.\n";
}
