// The first page runs the same simulated pacemaker as the monitor (simulator.js).
const $=id=>document.getElementById(id);
const still=matchMedia('(prefers-reduced-motion:reduce)').matches;
const TRACE='#4ae68c',YELLOW='#ffd43b';

// Draws the last seconds of a pacemaker's signal, with a yellow line for each pulse.
function drawEcg(canvas,pm,{span,grid=false}){
 const c=canvas.getContext('2d'),r=devicePixelRatio||1,W=canvas.clientWidth,H=canvas.clientHeight,S=pm.signal();
 if(!W)return;
 if(canvas.width!=Math.round(W*r)||canvas.height!=Math.round(H*r)){canvas.width=Math.round(W*r);canvas.height=Math.round(H*r);}
 c.setTransform(r,0,0,r,0,0);c.clearRect(0,0,W,H);
 const start=S.t-span,X=t=>(t-start)/span*W,top=grid?64:34,Y=v=>H-H*.1-v/4095*(H*.9-top);
 if(grid){c.lineWidth=1;for(let i=0,s=W/(span/200);i*s<W||i*s<H;i++){c.strokeStyle=i%5?'#0f2418':'#1c4a30';c.beginPath();c.moveTo(i*s,0);c.lineTo(i*s,H);c.moveTo(0,i*s);c.lineTo(W,i*s);c.stroke();}}
 c.lineJoin='round';c.lineWidth=W<700?3:4;c.strokeStyle=TRACE;c.beginPath();
 let on=false;for(const [t,v] of S.trace){if(t<start)continue;on?c.lineTo(X(t),Y(v)):c.moveTo(X(t),Y(v));on=true;}c.stroke();
 c.fillStyle=c.strokeStyle=YELLOW;c.font=`700 ${W<700?15:20}px "Source Sans 3",sans-serif`;
 for(const [t,type] of S.events)if(type=='P'&&t>=start){c.beginPath();c.moveTo(X(t),12);c.lineTo(X(t),H-10);c.stroke();if(X(t)<W-60)c.fillText('Pulse',X(t)+9,27);}
}
const ahead=(pm,ms)=>{for(let i=0;i<ms/2;i++)pm.step();};
function press(group,button){for(const b of group.querySelectorAll('button'))b.setAttribute('aria-pressed',b==button);}

// ---- First window: four hearts ----
const HEARTS={healthy:['normal',75,'75 beats per minute. The pacemaker sends no pulse.'],
 missed:['bloc',75,'One beat in three is missing. The pacemaker sends a pulse for each one.'],
 slow:['normal',40,'The heart is at 40 beats per minute. The pacemaker keeps it at 60.'],
 silent:['asystolie',75,'The heart does not beat on its own. Every beat here comes from a pulse.']};
const pm=singleChamber();
function pick(name,button){const [mode,rate,text]=HEARTS[name];
 pm.set('mode_coeur',mode);pm.set('coeur',String(rate));ahead(pm,5000);pm.resetCounts();ahead(pm,9000);
 $('say').textContent=text;press($('picks'),button);read();}
function read(){const s=pm.state();$('bpm').textContent=Math.round(s.bpm);$('paced').textContent=Math.round(s.pct_stim)+'%';}
$('picks').onclick=e=>{const b=e.target.closest('button');if(b)pick(b.dataset.heart,b);};
pick('missed',$('picks').querySelector('[data-heart=missed]'));

// ---- The timer: two rates to compare ----
const timed=singleChamber();
function rates(){
 const own=+$('own').value,set=+$('set').value;
 timed.set('coeur',String(own));timed.set('freq',String(set));
 $('own-value').textContent=own+' bpm';$('set-value').textContent=set+' bpm';
 for(const i of [$('own'),$('set')])i.style.setProperty('--at',(i.value-i.min)/(i.max-i.min)*100+'%');
 const beat=(60/own).toFixed(2),limit=(60/set).toFixed(2);
 $('outcome').textContent=own==set?`Both are at ${own} beats per minute, so the pulse and the beat come at almost the same time.`
  :own>set
  ?`The heart beats every ${beat} s, before the limit of ${limit} s. The pacemaker sends no pulse.`
  :`The next beat would come after ${beat} s. The pacemaker sends a pulse after ${limit} s.`;}
$('own').oninput=$('set').oninput=rates;
rates();ahead(timed,8000);
function ring(){const s=timed.state(),limit=60000/s.freq,pulse=s.dernier=='P'&&s.depuis_evt<350;
 $('ring').style.strokeDasharray=Math.min(100,s.depuis_evt/limit*100)+' 200';
 $('since').textContent=(s.depuis_evt/1000).toFixed(1);
 $('state').textContent=pulse?'Pulse':s.depuis_evt<250?'Beat':'Listening';
 $('ring').closest('.ring').classList.toggle('pulse',pulse);}

// ---- Dual-chamber board ----
const dual=dualChamber();
$('rig').innerHTML=(()=>{
 const wire=d=>`<path d="${d}" fill="none" stroke="#fff" stroke-width="9" stroke-linecap="round" stroke-linejoin="round"/>`;
 const lamp=(id,y,color,name,what)=>`<g id="${id}" class="lamp"><circle cx="960" cy="${y}" r="58" fill="${color}" opacity=".45"/><circle cx="960" cy="${y}" r="34" fill="${color}"/></g><circle cx="960" cy="${y}" r="34" fill="none" stroke="#fff" stroke-width="6"/><text x="1036" y="${y-6}">${name}<tspan x="1036" dy="38">${what}</tspan></text>`;
 const knob=(id,y,name)=>`<image href="assets/img/potentiometer.svg" x="150" y="${y}" width="180" height="180"/><g id="${id}"><circle cx="240" cy="${y+77}" r="50" fill="#d8d8dc"/><path d="M240 ${y+77}V${y+36}" stroke="#121216" stroke-width="9" stroke-linecap="round"/></g><text x="150" y="${y+222}">${name}</text>`;
 return `<image href="assets/img/esp32-devkit-v1.svg" x="465" y="20" width="350" height="657"/>`
  // wired like firmware/wokwi_dual_chamber/diagram.json: D34, D35, D21, D19, D18
  +wire('M330 188H481')+wire('M330 480H400V219H481')+wire('M798 219H850V120H926')+wire('M798 251H870V345H926')+wire('M798 282H835V570H926')
  +[[481,188],[481,219],[798,219],[798,251],[798,282]].map(([x,y])=>`<circle cx="${x}" cy="${y}" r="12" fill="#fff"/>`).join('')
  +knob('knob-a',100,'Atrium')+knob('knob-v',390,'Ventricle')
  +lamp('lamp-a',120,'#ff2742','Atrium','pulse')+lamp('lamp-v',345,'#ff2742','Ventricle','pulse')+lamp('lamp-own',570,'#30e07a','Heart','own beat');})();
let mode='DDD';
function chambers(){
 const a=$('atrium').checked,v=$('ventricle').checked;
 dual.set('mode',mode);dual.set('eam',a?'3000':'600');dual.set('evm',v?'3000':'600');
 for(const [id,on,y] of [['knob-a',a,177],['knob-v',v,467]])$(id).setAttribute('transform',`rotate(${on?70:-110} 240 ${y})`);
 press($('modes'),$('modes').querySelector(`[data-mode=${mode}]`));
 const paced=[mode!='VVI'&&!a&&'atrium',mode!='AAI'&&!v&&'ventricle'].filter(Boolean);
 $('mode-text').textContent={AAI:'AAI listens to the atrium. ',VVI:'VVI listens to the ventricle. ',DDD:'DDD listens to both, one after the other. '}[mode]
  +(paced.length?`The ${paced.join(' and the ')} ${paced.length>1?'are':'is'} silent, so the pacemaker paces ${paced.length>1?'both':'it'}.`:'It hears a beat each time and sends no pulse.');}
$('modes').onclick=e=>{const b=e.target.closest('button');if(b){mode=b.dataset.mode;chambers();}};
$('atrium').onchange=$('ventricle').onchange=chambers;
chambers();
let seen=dual.state();const until={};
function lamps(now){const s=dual.state(),lit=(id,on)=>{if(on)until[id]=now+170;$(id).classList.toggle('on',now<(until[id]||0));};
 lit('lamp-a',s.stimA>seen.stimA);lit('lamp-v',s.stimV>seen.stimV);lit('lamp-own',s.natA>seen.natA||s.natV>seen.natV);seen=s;}

// ---- Everything runs in real time, and is drawn only when it is on screen ----
const shown=new Set();
const watch=new IntersectionObserver(es=>{for(const e of es)e.isIntersecting?shown.add(e.target.id):shown.delete(e.target.id);});
for(const id of ['ecg','beats','rig'])watch.observe($(id));
realTime(()=>({step(){pm.step();timed.step();dual.step();}}));
function draw(now){
 if(shown.has('ecg'))drawEcg($('ecg'),pm,{span:$('ecg').clientWidth<560?3000:4400,grid:true});
 if(shown.has('beats')){drawEcg($('beats'),timed,{span:$('beats').clientWidth<560?3500:6000});ring();}
 if(shown.has('rig'))lamps(now);}
setInterval(read,500);
if(still)setInterval(()=>draw(performance.now()),1000);
else (function loop(now){draw(now||0);requestAnimationFrame(loop);})();
