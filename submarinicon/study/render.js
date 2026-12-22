// SPDX-License-Identifier: GPL-3.0-or-later
// node render.js  (overwrites SUBMARINICON_145.wav and events.csv)
const fs=require('fs'), assert=require('assert').strict;
const {Study,preset,bank,clocks,voicing,scenes}=require('./engine.js');
const tables=bank(),sr=48000,beat=sr*60/145,span=Math.round(16*beat),tail=sr*3;
let csv='pass,name,tick,local_sample,file_sample,mask,bass,stab,step,semitones,send,tones_hz\n';
const tracks=[];
for(let pass=0;pass<5;pass++){
 const p=preset(pass),e=new Study(sr,p,tables),D=pass===4?tail:0;
 const L=new Float32Array(span+D),R=new Float32Array(span+D);
 const marks=[];
 e.onTick=(t,r,v)=>{
  assert.equal(v.n,Math.round(t*beat/4));marks.push([t,r.mask,v.pos]);
  const freq=v.notes.map(f=>(f*2**(v.seq/12)).toFixed(4)).join(' ');
  csv+=[pass+1,scenes[pass],t,v.n,v.n+span*pass,r.mask,+r.bass,+r.stab,v.pos+1,v.seq,+(r.stab&&v.fired),r.stab?freq:''].join(',')+'\n';
 };
 e.block(L.subarray(0,span),R.subarray(0,span));
 // Let final release and delay ring after the last clock.
 e.playing=false;
 if(D)e.block(L.subarray(span),R.subarray(span));
 assert.equal(marks.length,64);
 if(pass)assert.deepEqual(marks,tracks[0].marks);
 let energy=0,pk=0;
 for(let i=0;i<L.length;i++){
    const fade=Math.min(1,i/96,(L.length-1-i)/(D?9600:768));
    L[i]*=fade;R[i]*=fade;
    energy+=L[i]**2+R[i]**2;pk=Math.max(pk,Math.abs(L[i]),Math.abs(R[i]));
 }
 assert.ok(Number.isFinite(pk)&&pk>0);
 const rms=Math.sqrt(energy/(2*span));
 tracks.push({L,R,rms,marks});console.log(scenes[pass],span*pass/sr,rms,pk);
}
// The last pass keeps the same dry gain as the previous pass.
tracks[4].rms=tracks[3].rms;
const len=span*5+tail,buf=Buffer.alloc(44+len*4);
function u32(off,val){buf.writeUInt32LE(val,off)}
function u16(off,val){buf.writeUInt16LE(val,off)}
buf.write('RIFF',0);u32(4,buf.length-8);buf.write('WAVEfmt ',8);
u32(16,16);u16(20,1);u16(22,2);u32(24,sr);u32(28,sr*4);u16(32,4);u16(34,16);buf.write('data',36);u32(40,len*4);
let cursor=44,peak=0;
for(let tr of tracks){
 const gain=.115/tr.rms;
 for(let j=0;j<tr.L.length;j++)for(let v of [tr.L[j],tr.R[j]]){
  const y=Math.round(gain*v*32767);peak=Math.max(peak,Math.abs(y));assert.ok(Math.abs(y)<32768);
  buf.writeInt16LE(y,cursor);cursor+=2;
 }
}
console.log('peak',peak/32767,'duration',len/sr);
fs.writeFileSync('events.csv',csv);fs.writeFileSync('SUBMARINICON_145.wav',buf);
