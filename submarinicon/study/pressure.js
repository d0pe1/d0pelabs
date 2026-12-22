// SPDX-License-Identifier: GPL-3.0-or-later
// "Pressure Return" – a 24-bar dub study with original synthesized drums.
// node pressure.js writes Pressure_Return_132.wav. No samples or dependencies.
const {Study,preset}=require('./engine.js'),fs=require('fs');
const fsHz=48000,bpm=132,T=15*fsHz/bpm,bars=24,len=Math.round(bars*16*T)+4*fsHz;
const p={...preset(4),bpm,answer:4,steps:[0,0,0,-2],r2:3,r3:5,logic:1,decay:340,
         frame:13,scan:51,feedback:72,bass:0,dry:70,wet:77,level:92};
const e=new Study(fsHz,p),L=new Float32Array(len),R=new Float32Array(len);
const at=t=>Math.round(t*T),pi=Math.PI,tw=2*pi,s=Math.sin,x=Math.exp;
const clamp=t=>Math.max(0,Math.min(1,t));
let seed=121054;
function rand(){seed^=seed<<13;seed^=seed>>>17;seed^=seed<<5;return seed/2147483648}
const kicks=new Float32Array(len),hats=new Float32Array(len),snare=new Float32Array(len),taps=new Float32Array(len);
function drum(arr,t,duration,voice,amp=1){
 const n=at(t);
 for(let i=0;i<duration*fsHz&&n+i<len;i++)arr[n+i]+=amp*voice(i/fsHz);
}
function kick(t){
 const phase=49*t+2.55*(1-x(-t*51))+.22*(1-x(-t*320));
 return Math.tanh(1.7*s(tw*phase)*x(-t*10.4)+.3*rand()*x(-t*1100))*clamp(1700*t);
}
for(let t=0;t<bars*16;t++){
 let bar=t>>4,j=t%16;
 const drop=bar>=12&&bar<16, drums=bar>=4&&bar<23&&!drop;
 p.cut=238+125*s(tw*t/67)+(drums?200:40)+clamp((t-208)/47)*460*(t<256?1:0)+
  (t>=256?430*(1+s(tw*t/46))*.5:0);
 p.res=drop?64:41;p.frame=17+15*s(tw*t/89);p.scan=bar<8?29:51;
 p.steps=bar<8?[0,0,0,-2]:bar<16?[0,5,0,-2]:[0,0,-2,5];
 p.bass=drums?61:0;p.dry=bar===0?0:drop?(bar===15?14:46):bar>=22?0:89;
 p.wet=drop?90:78;p.feedback=drop?84:72;p.decay=drop?640:235+105*(1+s(tw*t/73));
 p.auto=+(bar<22);p.answer=bar>=16?2:4;p.logic=bar>=16&&bar<20?0:1;
 if((j===13&&bar%4===3)||t===351)e.armed=true;
 e.set(p);e.block(L.subarray(at(t),at(t+1)),R.subarray(at(t),at(t+1)));
 if(drums&&j%4===0&&!(bar===11&&j===12))drum(kicks,t,.433,kick,.65);
 if(drums&&j%4===2||bar===15&&j>=12){
   let prev=0,lo=0;
   drum(hats,t+.024,.25,a=>{
    const v=rand()+.17*s(4760*tw*a)*s(3307*tw*a);
    let hp=v-prev;prev=v;lo+=.5*(hp-lo);
    return lo*x(-a*27)*clamp(a*5000);
   },.135+.018*rand());
 }
 if((bar>=8&&bar<12||bar>=16&&bar<22)&&j%4===3){
   let last=0;
   drum(hats,t+.095,.065,a=>{let v=rand(),z=v-last;last=v;return z*x(-a*95)},.036+.013*rand());
 }
 if((drums||bar===15)&&j%8===4){
   let low=0,slow=0;
   drum(snare,t+.028,.24,a=>{
     low+=.35*(rand()-low);slow+=.1*(low-slow);
     return (low-slow)*(.54*x(-20*a)+.25*x(-90*(a%.012))*(a<.047))+.069*s(tw*187*a)*x(-49*a)
   },.47);
 }
 if(bar>6&&bar<22&&(j===3||j===11||j===14&&bar%2)){
   const f=j===11?392:293.66;
   drum(taps,t+.044,.35,a=>(s(tw*f*a)+.62*s(tw*f*2.71*a)*x(-60*a))*x(-25*a)*clamp(a*1600),.043);
 }
}
e.playing=false;e.block(L.subarray(at(384)),R.subarray(at(384)));
let raw=Buffer.alloc(44+len*4),peak=0,energy=0,mono=0,side=0;
raw.write('RIFF',0);raw.writeUInt32LE(36+4*len,4);raw.write('WAVEfmt ',8);
[16,131073,fsHz,4*fsHz,1048580].forEach((v,i)=>raw.writeUInt32LE(v,16+4*i));
raw.write('data',36);raw.writeUInt32LE(len*4,40);
const auxL=new Float32Array(len),auxR=new Float32Array(len);
let lp=0,dc=0,dcl=0,dcr=0;
for(let n=0;n<len;n++){
 const tick=n/T,bar=Math.floor(tick/16),on=bar>=4&&bar<23&&(bar<12||bar>=16);
 const duck=on?1-.56*x(-((tick%4)*T/fsHz)*16):1;
 const fade=clamp(n/2400)*clamp((len-n-1)/(1.65*fsHz));
 const u=rand();lp+=.09*(u-lp);dc+=.045*(lp-dc);
 const air=(lp-dc)*(.02+.007*s(tw*tick/35)),hit=kicks[n]+snare[n]+air;
 const a=auxL[n]=(hats[n]+taps[n])*.13+(auxR[n-at(3)]||0)*.48+snare[n]*.18;
 const b=auxR[n]=(hats[n]-taps[n])*.1+(auxL[n-at(5)]||0)*.39;
 const al=hit+1.53*L[n]*duck+hats[n]*.86+taps[n]+a;
 const ar=hit+1.53*R[n]*duck+hats[n]+taps[n]*.71+b;
 dcl+=.0023*(al-dcl);dcr+=.0023*(ar-dcr);
 const y=.944*fade*Math.tanh(1.44*(al-dcl)),z=.944*fade*Math.tanh(1.44*(ar-dcr));
 if(!Number.isFinite(y+z))throw Error('nonfinite');
 peak=Math.max(peak,Math.abs(y),Math.abs(z));energy+=y*y+z*z;mono+=(y+z)**2;side+=(y-z)**2;
 raw.writeInt16LE(Math.round(y*32767),44+4*n);raw.writeInt16LE(Math.round(z*32767),46+4*n);
}
console.log({seconds:len/fsHz,peak,rms:Math.sqrt(energy/(2*len)),sideToMid:Math.sqrt(side/mono)});
fs.writeFileSync('Pressure_Return_132.wav',raw);
