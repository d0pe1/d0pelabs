// SPDX-License-Identifier: GPL-3.0-or-later
// SUBMARINICON • one DSP core shared by the AudioWorklet and the offline render.
// Two 660 Hz parents. This study renders their four derived branches.
const tau=2*Math.PI, clip=(x,l,h)=>Math.max(l,Math.min(x,h)), exp2=x=>Math.pow(2,x);
const chords=[
  ['Undertones', [1]], ['Minor 9', [3,10,14,19]], ['Minor 11',[3,10,14,17,19]],
  ['Major 9',[4,11,14,19]], ['Sus 9',[5,10,14,19]], ['Minor 6/9',[3,9,14,19]],
  ['Dominant 9',[4,10,14,19]], ['Bare fifth',[0,7,12]], ['Minor 9 · just',[6/5,9/5,9/4,3].map(x=>12*Math.log2(x))]
];
const scenes=['Dividers','Minor 9','Wavetable','Unison','Dub sends'];
function preset(s=4){
 return {bpm:145,division:6,answer:-1,transpose:0,chord:s?1:0,turn:0,engine:s<2?0:1,unison:s<3?1:5,
  cents:8,width:78,frame:35,scan:46,cut:720,decay:268,res:35,
  r2:3,r3:5,logic:0,steps:[0,0,5,-2],auto:s===4?1:0,delay:3,feedback:64,
  level:78,bass:69,wet:66,dry:88};
}
function voicing(p) {
 const base=660/p.division;
 // Compare the unvoiced B1, A2 and B2 cells against a voicing on B1.
 if(!p.chord)return [base,660/5,660/4];
 const a=chords[p.chord][1].slice();
 for(let i=0;i<p.turn;i++){
   let x=a.shift()+12;
   while(x<=a[a.length-1]+1e-8)x+=12;
   a.push(x);
 }
 return a.map(x=>base*exp2(x/12));
}
function clocks(t,p) {
 const x=t%p.r2===0,y=t%p.r3===0;
 return {bass:t%4===2,stab:p.logic===0?x||y:p.logic===1?x!==y:x&&y,
         accent:t%8===0,mask:(t%4===2?1:0)+(x?2:0)+(y?4:0)+(t%8===0?8:0)};
}
const SIZE=2048, NF=6, NL=8;
// Saw-like, hollow, brass, organ, metallic and glass spectra. Use one octave
// of slack when blending between mip levels. The richest level has 128 partials.
function bank(){
 const b=new Float32Array((SIZE+1)*NF*NL),sin=new Float64Array(SIZE);
 for(let i=0;i<SIZE;i++)sin[i]=Math.sin(tau*i/SIZE);
 for(let f=0;f<NF;f++){
   let norm=0;
   for(let h=1;h<=128;h++){
     let a=[1/h,(h%2?1:.04)/h**.93,(h===1?.7:0)+Math.exp(-((h-4)**2)/7)*.78+.22/h,
       h===1?1:h===2?.75:h===4?.54:h===8?.29:.043/h,
       h===1?.89:[3,7,11,16,19,23].includes(h)?.55:0,
       h===1?.83:[2,5,9,14,21,30].includes(h)?.49:0][f];
     norm+=a*a;
     for(let l=0;(1<<l)<=128/h;l++){
       let j=(l*NF+f)*(SIZE+1);
       for(let i=0;i<=SIZE;i++)b[j+i]+=a*sin[(i*h)&(SIZE-1)];
     }
   }
   for(let l=0;l<NL;l++){
     let j=(l*NF+f)*(SIZE+1);
     for(let i=0;i<=SIZE;i++)b[j+i]*=.78/Math.sqrt(norm);
   }
 }
 return b;
}
function read(b,idx,i,w){const o=idx*(SIZE+1)+i;return b[o]+(b[o+1]-b[o])*w}
function wave(b,ph,level,lw,fr){
 const t=ph*SIZE,i=t|0,w=t-i,f=fr|0,m=fr-f,j=level*NF+f;
 let u=read(b,j,i,w),v=read(b,j+1,i,w),r=read(b,j+NF,i,w),s=read(b,j+NF+1,i,w);
 return (1-lw)*(u+(v-u)*m)+lw*(r+(s-r)*m);
}
function blep(x,d){
 if(x<d){x/=d;return 2*x-x*x-1}
 if(x>1-d){x=(x-1)/d;return x*x+2*x+1}
 return 0;
}
function sat(x){const t=clip(x,-3,3);return t*(27+t*t)/(27+9*t*t)}
// Stereo two-integrator TPT lowpass. This is the study's filter, not the Rack ladder.
class Low {
 constructor(){this.a=this.b=0}
 run(x,g,k){
   const u=(this.a+g*(x-this.b))/(1+g*(g+k)),v=this.b+g*u;
   this.a=2*u-this.a;this.b=2*v-this.b;return v;
 }
}
class Study {
 constructor(sr,p,tables){
   this.sr=sr;this.b=tables||bank();this.p=p;this.n=0;this.tick=0;this.next=0;
   this.answer=false;this.pos=-1;this.bpos=0;this.fired=false;this.armed=false;this.held=false;
   this.onTick=null;this.playing=true;this.seq=0;
   this.lowL=new Low();this.lowR=new Low();
   this.phase=new Float64Array(35);this.inc=new Float64Array(35);
   for(let j=0;j<35;j++) this.phase[j]=(j*.38196601125)%1;
   this.lv=new Int8Array(35);this.lw=new Float32Array(35);
   this.gL=new Float32Array(35);this.gR=new Float32Array(35);
   this.size=sr*3;this.dl=new Float32Array(this.size);this.dr=new Float32Array(this.size);
   this.idx=0;this.lpL=0;this.lpR=0;this.dcL=0;this.dcR=0;
   this.hp=1-Math.exp(-tau*205/sr);this.lp=1-Math.exp(-tau*3900/sr);
   this.vol=p.level/100;this.ba=this.benv=this.ca=this.env=this.fenv=this.send=0;
   this.cut=p.cut;this.fr=p.frame;this.dt=this.delaySamples();this.gainStep=1-Math.exp(-1/(.005*sr));
   this.bt=Math.exp(-1/(.098*sr));this.slew=1-Math.exp(-1/(.0011*sr));
   this.bd=Math.exp(-1/(.041*sr));this.transient=0;this.g=.1;
   this.set(p);
 }
 delaySamples(){return this.sr*15*this.p.delay/this.p.bpm}
 set(p){
   this.p=p;this.ft=Math.exp(-1/(this.sr*p.decay*.00028));
   this.ct=Math.exp(-1/(this.sr*p.decay*.00034));
   this.revoice();
 }
 revoice(){
   const p=this.p;
   this.notes=voicing(this.answer&&p.answer>=0?{...p,chord:p.answer}:p);this.prepare();
 }
 prepare(){
   const p=this.p,u=p.unison,nn=this.notes.length;
   this.voices=nn*u;
   for(let i=0;i<nn;i++)for(let j=0;j<u;j++){
     const n=i*u+j,x=u===1?0:2*j/(u-1)-1;
     const freq=this.notes[i]*exp2((p.transpose+this.seq+p.cents*x/100)/12);
     const d=clip(freq/this.sr,1e-8,.44);
     this.inc[n]=d;
     const a=clip(Math.log2(128*d/.44)+1,0,NL-1.0001);
     this.lv[n]=a|0;this.lw[n]=a-this.lv[n];
     const pan=x*p.width/100;
     const gain=(1-.24*Math.abs(x))/Math.sqrt(nn*u)*(.9+.1*(1-i/nn));
     this.gL[n]=gain*Math.sqrt(1-pan);this.gR[n]=gain*Math.sqrt(1+pan);
   }
   this.bi=55*exp2(p.transpose/12)/this.sr;
 }
 hit(accent,automatic,advance,answer=false){
   if(advance)this.pos=(this.pos+1)%4;
   this.seq=this.p.steps[Math.max(0,this.pos)];this.answer=answer;this.revoice();
   this.ca=accent?1:.8;this.fenv=accent?1:.71;
   this.fired=!!(this.held||this.armed||automatic);this.armed=false;
 }
 event(){
   const t=this.tick++,r=clocks(t,this.p);
   if(r.bass){this.ba=1;this.transient=1}
   if(r.stab)this.hit(r.accent,!!(this.p.auto&&(r.mask&4)),true,!!(r.mask&4));
   if(this.onTick)this.onTick(t,r,this);
 }
 stop(){this.playing=false;this.ba=0;this.ca=0;this.fired=this.armed=this.held=false}
 restart(){this.playing=true;this.tick=0;this.next=this.n;this.pos=-1;this.seq=0;this.answer=false;this.revoice()}
 block(L,R){
   const p=this.p,sr=this.sr,target=this.delaySamples(),k=1.36-p.res*.0106;
   for(let i=0;i<L.length;i++,this.n++){
     if(this.playing && this.n>=Math.round(this.next)){
       this.event();this.next+=sr*15/p.bpm;
     }
     this.cut+=(p.cut-this.cut)*this.gainStep;this.fr+=(p.frame-this.fr)*this.gainStep;
     this.vol+=(p.level*.01-this.vol)*this.gainStep;
     this.ca*=this.ct;this.fenv*=this.ft;this.ba*=this.bt;this.transient*=this.bd;
     this.env+=(this.ca-this.env)*this.slew;this.benv+=(this.ba-this.benv)*this.slew;
     this.send+=((this.fired?1:0)-this.send)*this.slew;
     const z=clip((this.fr+p.scan*this.fenv)*.01,0,.99999)*(NF-1);
     let a=0,b=0;
     for(let j=0;j<this.voices;j++){
       const ph=this.phase[j],d=this.inc[j];
       const v=p.engine?wave(this.b,ph,this.lv[j],this.lw[j],z):2*ph-1-blep(ph,d);
       a+=v*this.gL[j];b+=v*this.gR[j];
       this.phase[j]=ph+d>=1?ph+d-1:ph+d;
     }
     if(!(this.n&7))this.g=Math.tan(Math.PI*Math.min(.41,this.cut*(.53+4.3*this.fenv)/sr));
     const l=.47*this.env*this.lowL.run(sat(a*1.38),this.g,k);
     const r=.47*this.env*this.lowR.run(sat(b*1.38),this.g,k);
     let ph=this.bpos;
     this.bpos+=this.bi;if(this.bpos>=1)this.bpos--;
     const root=.49*(p.bass*.01)*this.benv*sat(1.34*Math.sin(ph*tau)+.45*this.transient*Math.sin(2*tau*ph));
     // Pre-fader send, high-pass then low-pass only in the delay path.
     this.dt+=(target-this.dt)*.00032;
     let ptr=this.idx-this.dt;if(ptr<0)ptr+=this.size;
     const j=ptr|0,m=ptr-j,u=j+1<this.size?j+1:0;
     const x=this.dl[j]*(1-m)+this.dl[u]*m,y=this.dr[j]*(1-m)+this.dr[u]*m;
     this.dcL+=this.hp*(x-this.dcL);this.dcR+=this.hp*(y-this.dcR);
     this.lpL+=this.lp*(x-this.dcL-this.lpL);this.lpR+=this.lp*(y-this.dcR-this.lpR);
     const fb=p.feedback*.01;
     this.dl[this.idx]=sat(this.send*l*1.48+fb*this.lpR);
     this.dr[this.idx]=sat(this.send*r*.45+fb*this.lpL);
     if(++this.idx>=this.size)this.idx=0;
     L[i]=this.vol*sat(root+l*p.dry*.01+this.lpL*p.wet*.01);
     R[i]=this.vol*sat(root+r*p.dry*.01+this.lpR*p.wet*.01);
   }
 }
}
if(typeof module!=='undefined')module.exports={Study,scenes,chords,preset,clocks,voicing,bank};
