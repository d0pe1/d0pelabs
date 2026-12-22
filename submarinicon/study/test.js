// SPDX-License-Identifier: GPL-3.0-or-later
const A=require('assert').strict;
const {Study,voicing,preset,bank,clocks}=require('./engine.js');
const tables=bank(),st=(p={},sr=48000)=>new Study(sr,{...preset(),...p},tables);
function block(e,n){let l=new Float32Array(n),r=new Float32Array(n);e.block(l,r);return [l,r]}
const rms=a=>Math.sqrt(a.reduce((s,v)=>s+v*v,0)/a.length);
const gap=(a,b)=>a.reduce((s,x,i)=>Math.max(s,Math.abs(x-b[i])),0);
const checks=[];
function test(name,fn){fn();checks.push(name);console.log('PASS',name)}
test('reference frequency set, JI and ET remain distinct',()=>{
 A.deepEqual(voicing(preset(0)),[110,132,165]);
 const et=voicing(preset(1)),ji=voicing({...preset(),chord:8});
 A.ok(Math.abs(et[0]-130.81278265)<1e-6);
 A.ok(gap(ji,[132,198,247.5,330])<1e-9);
});
test('one lift moves through the top without dropping a tone',()=>{
 let a=voicing({...preset(),turn:1});A.ok(gap(a,[195.997718,246.94165,329.627557,523.251131])<1e-4);
});
test('collision on 0 and 15 is counted once, suppressed, or isolated',()=>{
 for(let j=0;j<3;j++)A.deepEqual(Array.from({length:16},(_,t)=>t).filter(t=>clocks(t,{...preset(),logic:j}).stab),
 [[0,3,5,6,9,10,12,15],[3,5,6,9,10,12],[0,15]][j]);
});
for(const sr of [44100,48000,96000])test('absolute time and irregular blocks at '+sr,()=>{
 let e=st({unison:1},sr),m=0;
 e.onTick=(t,r,v)=>{A.equal(v.n,Math.round(t*sr*15/145));m++};
 for(let i=0;i<1000;i++)block(e,1+(i*79)%383);
 A.equal(m,Math.floor((e.n-.5)*145/(sr*15))+1);
});
test('audio is independent of buffer length',()=>{
 const a=block(st(),32000),b=st();let out=[];
 for(let i=0;i<250;i++)out.push(...block(b,128)[0]);
 A.equal(gap(a[0],out),0);
});
test('R3 selects an answer even at a coincidence and does not advance twice',()=>{
 let e=st({answer:2}),seen=[];e.onTick=(t,r,v)=>{if(r.stab)seen.push([t,v.pos,v.voices])};
 block(e,30000);A.deepEqual(seen,[[0,0,25],[3,1,20],[5,2,25],[6,3,20]]);
});
test('pitch detune is symmetric in cents and the middle oscillator is exact',()=>{
 const e=st({unison:7,cents:16});A.ok(Math.abs(e.inc[3]*48000-e.notes[0])<1e-10);
 A.ok(Math.abs(e.inc[0]*e.inc[6]-e.inc[3]**2)<1e-15);
});
test('bass is centred and never appears in the echo buffers',()=>{
 const a=st({bass:0}),b=st({bass:100});
 block(a,64000);block(b,64000);A.equal(gap(a.dl,b.dl)+gap(a.dr,b.dr),0);
 const [l,r]=block(st({wet:0,dry:0}),64000);A.ok(rms(l)>.03);A.equal(gap(l,r),0);
});
test('pre-fader throw returns at 3/16 and the next hit does not reopen the send',()=>{
 let e=st({auto:0,dry:0,bass:0,bpm:120,delay:3});e.armed=true;
 let [l]=block(e,21000);
 A.equal(rms(l.slice(0,18000)),0);A.ok(rms(l.slice(18000))>.01);A.ok(!e.armed&&!e.fired);
});
test('echo continues after stop and ignores changed chord, engine and pitch',()=>{
 let a=st({dry:0,bass:0}),b=st({dry:0,bass:0});
 for(let e of [a,b]){block(e,12000);e.stop();block(e,8000)}
 b.set({...b.p,chord:6,transpose:7,engine:0});
 let l=block(a,28000)[0],r=block(b,28000)[0];
 A.ok(rms(l)>.001);A.equal(gap(l,r),0);
});
test('maximum stack and feedback remain finite on hot controls',()=>{
 let e=st({cut:4800,res:95,feedback:88,delay:1,unison:7,width:100,chord:2,cents:22,level:100,dry:100,wet:100,decay:1050,bpm:200,r2:1,r3:1});
 A.equal(e.voices,35);
 for(let a of block(e,240000))A.ok(a.every(x=>Number.isFinite(x)&&Math.abs(x)<=1));
});
console.log(checks.length+' groups passed');
