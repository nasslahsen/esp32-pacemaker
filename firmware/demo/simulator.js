// The pacemaker firmware, simulated in the browser.
// single: same rule as firmware/pacemaker (VVI, VOO, OOO) with its simulated heart.
// dual:   same rule as firmware/wokwi_dual_chamber (AAI, VVI, DDD) with two leads.
// Both answer in the JSON format of the real board, so the dashboard can't tell the difference.
const ECG_WAVE=[48,48,48,48,48,48,48,48,48,48,50,50,50,50,50,50,51,51,51,51,51,53,53,53,55,55,55,55,57,57,59,61,61,61,63,63,65,65,65,67,67,67,69,69,69,69,69,69,67,67,67,65,65,65,63,61,61,61,59,57,55,55,55,55,53,53,53,53,53,53,53,53,53,53,53,53,51,51,51,51,51,51,51,51,51,51,51,48,48,48,48,44,44,42,42,40,38,36,34,30,28,26,24,22,22,22,24,26,30,36,42,51,61,71,83,99,114,130,148,165,185,201,216,230,240,248,250,255,252,246,238,226,210,195,177,157,138,120,102,85,69,53,40,30,20,14,8,4,2,2,2,4,6,10,12,14,18,22,24,28,32,34,38,40,42,42,44,44,44,46,46,46,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,50,50,50,50,50,50,51,51,51,51,52,52,54,54,55,56,57,58,59,61,63,63,64,66,66,68,69,69,71,71,73,73,75,75,77,77,78,78,79,79,80,80,80,80,80,80,79,79,78,78,77,76,75,75,74,73,72,71,70,67,67,66,65,63,62,60,59,57,56,55,54,52,52,52,51,51,51,50,50,50,49,49,49,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48];
const isInt=s=>/^-?\d+$/.test(String(s));

function singleChamber(){
 const N=350,QRS=92,REST=48,FAST=23;            // samples per beat, QRS start, baseline, ticks per sample of a paced beat
 const P={mode:'VVI',freq:60,seuil:2500,refr:250,fmax:120,coeur:75,mode_coeur:'normal',capture:1,batterie:3900};
 const S={t:0,sample:0,tick:0,beats:0,play:true,paced:false,wait:0,capture:false,dac:REST,prev:0,last:0,lastType:'-',
  lastQrs:0,lastRR:0,rr:0,rrs:[],sensed:0,delivered:0,level:0,min:4095,max:0,win:0,flat:false,anom:0,trace:[],events:[]};
 function tick(){                               // 100 µs interrupt: the DAC plays the heart
  if(S.capture){S.capture=false;S.sample=QRS;S.tick=0;S.play=S.paced=true;S.wait=0;}
  const slow=Math.max(1,Math.floor(60/(N*P.coeur)/1e-4+.5)),n=S.paced&&slow>FAST?FAST:slow;
  if(S.wait>0){S.wait--;return;}
  if(++S.tick<n)return;
  S.tick=0;S.dac=P.mode_coeur=='debranche'?0:S.play?ECG_WAVE[S.sample]:REST;
  if(++S.sample<N)return;
  S.sample=0;S.beats++;
  if(S.paced){S.paced=false;if(slow>FAST)S.wait=(N-QRS)*(slow-FAST);S.dac=REST;}
  S.play=P.mode_coeur=='normal'||P.mode_coeur=='bloc'&&S.beats%3!=0;
 }
 function sense(){                              // 500 Hz task: detection and pacing
  const t=S.t,x=Math.max(0,Math.min(4095,Math.round(S.dac*16+(S.dac?(Math.random()-.5)*14:0)))),since=t-S.last;let ev=0;
  if(P.mode!='VOO'&&since>=P.refr&&S.prev<P.seuil&&x>=P.seuil){ev='S';S.lastQrs=t;S.sensed++;}
  if(!ev&&P.mode!='OOO'&&since>=60000/P.freq){ev='P';S.delivered++;if(P.capture)S.capture=true;}
  if(ev){S.last=t;S.lastType=ev;S.events.push([t,ev]);if(S.events.length>40)S.events.shift();
   if(S.lastRR){S.rr=t-S.lastRR;S.rrs.push(S.rr);if(S.rrs.length>4)S.rrs.shift();}S.lastRR=t;}
  S.min=Math.min(S.min,x);S.max=Math.max(S.max,x);
  if(t-S.win>=2000){S.flat=S.max-S.min<100;S.min=4095;S.max=0;S.win=t;}
  const b=P.batterie;S.level=b<3300?2:b<3500?1:0;
  if(S.level==2){P.mode='VVI';P.freq=60;P.refr=250;}
  S.anom=(rate()>P.fmax&&t-S.lastQrs<3000?1:0)|(P.mode!='VOO'&&t>5000&&t-S.lastQrs>3000?2:0)|(S.flat?4:0)|(S.level==1?16:0)|(S.level==2?32:0);
  if(t%4==0){S.trace.push([t,x]);if(S.trace.length>2000)S.trace.shift();}
  S.prev=x;
 }
 const rate=()=>S.rrs.length?60000*S.rrs.length/S.rrs.reduce((a,b)=>a+b,0):0;
 return {
  step(){S.t+=2;for(let k=0;k<20;k++)tick();sense();},
  set(name,val){
   if(S.level==2&&!['batterie','coeur','mode_coeur'].includes(name))return 'battery at end of life: settings locked';
   if(name=='mode'){if(!['VVI','VOO','OOO'].includes(val))return 'mode: VVI, VOO or OOO';P.mode=val;return null;}
   if(name=='mode_coeur'){if(!['normal','bloc','asystolie','debranche'].includes(val))return 'unknown heart';P.mode_coeur=val;return null;}
   if(!isInt(val))return 'whole number expected';
   const v=+val,out=(a,b,u)=>v<a||v>b?`must be ${a} to ${b}${u}`:null;let e=null;
   if(name=='freq')e=out(30,120,' bpm')&&'pacing rate '+out(30,120,' bpm');
   else if(name=='seuil')e=out(1500,4000,'')&&'sensing threshold '+out(1500,4000,'');
   else if(name=='refr')e=out(250,500,' ms')?'refractory period '+out(250,500,' ms'):v>=60000/P.freq?'refractory period must be shorter than the escape interval':v>=60000/P.fmax?'refractory period must be shorter than the RR of the tachycardia alarm':null;
   else if(name=='fmax')e=out(100,200,' bpm')&&'tachycardia alarm '+out(100,200,' bpm');
   else if(name=='coeur')e=out(20,200,' bpm')&&'heart rate '+out(20,200,' bpm');
   else if(name=='batterie')e=out(2500,4500,' mV')&&'battery '+out(2500,4500,' mV');
   else if(name!='capture')e='unknown setting';
   if(!e)P[name]=v;return e;},
  state(){const n=S.sensed+S.delivered;return {t_ms:S.t,mode:P.mode,freq:P.freq,seuil:P.seuil,refr:P.refr,fmax:P.fmax,coeur:P.coeur,
   mode_coeur:P.mode_coeur,capture:P.capture,bpm:Math.round(rate()*10)/10,rr:S.rr,detectes:S.sensed,stimules:S.delivered,
   pct_stim:n?Math.round(1000*S.delivered/n)/10:0,dernier:S.lastType,depuis_evt:S.t-S.last,batt_mV:P.batterie,niveau_batt:S.level,
   anomalies:S.anom,retards:0,demarrage:'demo',source:'demo'};},
  ecg(){return view(S);},
  signal(){return S;},
  resetCounts(){for(const k of ['sensed','delivered','stimA','natA','stimV','natV'])if(k in S)S[k]=0;}
 };
}

function dualChamber(){
 const MODES=['AAI','VVI','DDD'],DELAY=300;
 const P={mode:'DDD',freq:60,seuil:2000,av:150,eam:3000,evm:600};
 const S={t:0,phase:0,start:0,stimA:0,natA:0,stimV:0,natV:0,last:0,rr:0,rrs:[],lastType:'-',waves:[],trace:[],events:[]};
 const wave=i=>{if(i<0||i>=349)return 48;const k=Math.floor(i),f=i-k;return ECG_WAVE[k]*(1-f)+ECG_WAVE[k+1]*f;};
 const qrs=(x,w)=>{const end=88*w;return x<end?92+x/w:180+(x-end)/2;};
 function value(t){
  let v=1800+25*Math.sin(2*Math.PI*t/4000)+(Math.random()-.5)*12;
  for(const [t0,ty] of S.waves){const x=t-t0;if(x<-100||x>600)continue;
   if(ty=='p'){const i=(x+90)/2;if(i>=0&&i<92)v+=(wave(i)-48)*8;}
   else if(ty=='q'){if(x>=0)v+=(wave(qrs(x,1.3))-48)*8;}
   else if(ty=='l'){if(x>=0){const i=qrs(x,2.2);v+=(i<180?1:-1.1)*(wave(i)-48)*8;}}
   else if(ty=='k'){if(x>=0&&x<6)v+=900;else if(x>=6&&x<12)v-=120;}}
  return Math.max(0,Math.min(4095,Math.round(v)));}
 const add=(t,ty)=>{S.waves.push([t,ty]);if(S.waves.length>16)S.waves.shift();};
 function beat(t,ty){if(S.last){S.rr=t-S.last;S.rrs.push(S.rr);if(S.rrs.length>4)S.rrs.shift();}
  S.last=t;S.lastType=ty;S.events.push([t,ty]);if(S.events.length>40)S.events.shift();}
 const length=()=>{const T=60000/P.freq;return P.mode=='DDD'?(S.phase==0?T-P.av:P.av):T;};
 function cycle(t){S.phase=P.mode=='VVI'?1:0;S.start=t;}
 function endPhase(t){
  if(S.phase==0){
   if(P.eam>P.seuil){S.natA++;add(t,'p');if(P.mode=='AAI')beat(t,'S');}
   else{S.stimA++;add(t,'k');add(t+5,'p');if(P.mode=='AAI')beat(t,'P');}
   if(P.mode=='AAI')add(t+160,'q');
  }else{
   if(P.mode=='VVI'&&P.eam>P.seuil)add(t-160,'p');
   if(P.evm>P.seuil){S.natV++;add(t,'q');beat(t,'S');}
   else{S.stimV++;add(t,'k');add(t+5,'l');beat(t,'P');}
  }
  if(P.mode=='DDD'&&S.phase==0){S.phase=1;S.start=t;}else cycle(t);
 }
 return {
  step(){const t=S.t+=2;if(t-S.start>=length())endPhase(t);
   if(t%4==0){S.trace.push([t-DELAY,value(t-DELAY)]);if(S.trace.length>2000)S.trace.shift();}},
  set(name,val){
   if(name=='mode'){if(!MODES.includes(val))return 'mode: AAI, VVI or DDD';P.mode=val;S.last=0;S.rr=0;S.rrs=[];cycle(S.t);return null;}
   if(name=='refr'||name=='fmax')return null;
   if(!isInt(val))return 'whole number expected';
   const v=+val;
   if(name=='freq'){if(v<30||v>120)return 'pacing rate must be 30 to 120 bpm';if(60000/v<=P.av+100)return 'pacing rate too high for this AV delay';}
   else if(name=='seuil'||name=='eam'||name=='evm'){if(v<0||v>4095)return 'must be 0 to 4095';}
   else if(name=='av'){if(v<50||v>300)return 'AV delay must be 50 to 300 ms';if(v>=60000/P.freq-100)return 'AV delay too long for this rate';}
   else return 'unknown setting';
   P[name]=v;return null;},
  state(){const a=P.mode=='AAI',det=a?S.natA:S.natV,sti=a?S.stimA:S.stimV,n=det+sti;
   const bpm=S.rrs.length?60000*S.rrs.length/S.rrs.reduce((x,y)=>x+y,0):0;
   return {t_ms:S.t,mode:P.mode,freq:P.freq,seuil:P.seuil,refr:250,fmax:120,coeur:0,mode_coeur:'normal',capture:1,
    bpm:Math.round(bpm*10)/10,rr:S.rr,detectes:det,stimules:sti,pct_stim:n?Math.round(1000*sti/n)/10:0,dernier:S.lastType,
    depuis_evt:S.last?S.t-S.last:0,batt_mV:3900,niveau_batt:0,anomalies:0,retards:0,demarrage:'demo',source:'demo',
    av:P.av,eam:P.eam,evm:P.evm,stimA:S.stimA,natA:S.natA,stimV:S.stimV,natV:S.natV};},
  ecg(){return view(S);},
  signal(){return S;},
  resetCounts(){for(const k of ['sensed','delivered','stimA','natA','stimV','natV'])if(k in S)S[k]=0;}
 };
}

// the last 3 seconds, as the board sends them
function view(S){const t0=S.t-3000,g=S.trace.filter(e=>e[0]>t0);
 return {t:g.map(e=>e[0]),adc:g.map(e=>e[1]),evt:S.events.filter(e=>e[0]>t0&&e[0]<=S.t)};}

// run a pacemaker in real time (after a pause in a hidden tab, at most 6 s are caught up)
function realTime(getPm){const t0=performance.now();let done=0;
 setInterval(()=>{const due=Math.floor((performance.now()-t0)/2);done=Math.max(done,due-3000);
  for(const pm=getPm();done<due;done++)pm.step();},20);}
if(typeof module!='undefined')module.exports={singleChamber,dualChamber};
