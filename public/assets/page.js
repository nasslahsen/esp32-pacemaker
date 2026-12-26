const YELLOW='#ffd43b';
const css=getComputedStyle(document.documentElement);

// ---- Hero: the pacemaker runs here, in the page ----
const HEARTS={healthy:['normal',75,'75 beats a minute. The pacemaker listens and does nothing.'],
 missed:['bloc',75,'One beat in three is missing. The pacemaker fills only the gaps.'],
 slow:['normal',40,'40 is too slow. After one second of silence, the pacemaker takes over at 60.'],
 silent:['asystolie',75,'No beat at all. Every beat you see comes from the pacemaker.']};
const pm=singleChamber();
function pick(h){const [mode,rate,text]=HEARTS[h];pm.set('mode_coeur',mode);pm.set('coeur',String(rate));
 document.getElementById('say').textContent=text;
 document.querySelectorAll('#pick button').forEach(b=>b.setAttribute('aria-pressed',b.dataset.h==h));}
document.getElementById('pick').onclick=e=>{const b=e.target.closest('button');if(b)pick(b.dataset.h);};
pick('missed');
for(let i=0;i<4700;i++)pm.step();                    // start with a full screen
const cv=document.getElementById('ecg'),c=cv.getContext('2d');
const SPAN=()=>cv.clientWidth<700?3000:6000;
function draw(){
 const r=devicePixelRatio||1,W=cv.clientWidth,H=cv.clientHeight,S=pm.signal();
 if(cv.width!=Math.round(W*r)||cv.height!=Math.round(H*r)){cv.width=Math.round(W*r);cv.height=Math.round(H*r);}
 c.setTransform(r,0,0,r,0,0);c.clearRect(0,0,W,H);
 const span=SPAN(),t0=S.t-span,X=t=>(t-t0)/span*W,Y=v=>H-6-v/4095*(H-44);
 c.lineJoin='round';c.lineWidth=W<700?4:6;c.strokeStyle='#fff';c.beginPath();
 let on=false;for(const [t,v] of S.trace){if(t<t0)continue;on?c.lineTo(X(t),Y(v)):c.moveTo(X(t),Y(v));on=true;}c.stroke();
 c.fillStyle=c.strokeStyle=YELLOW;c.font='800 '+(W<700?15:22)+'px Manrope';c.textAlign='left';
 for(const [t,ty] of S.events)if(ty=='P'&&t>=t0){c.beginPath();c.moveTo(X(t),4);c.lineTo(X(t),H-6);c.stroke();c.fillText('PACED',X(t)+14,24);}
}
realTime(()=>pm);
if(matchMedia('(prefers-reduced-motion:reduce)').matches){draw();setInterval(draw,1000);}
else (function loop(){draw();requestAnimationFrame(loop);})();

// ---- Traces recorded from the firmware ----
document.querySelectorAll('[data-trace]').forEach(svg=>{
 const T=TRACES[svg.dataset.trace],own=svg.dataset.own,span=5000,X=t=>t/span*1280,Y=v=>365-v/4095*265;
 const beats=T.beats.filter(b=>b[0]>60&&b[0]<span-120);
 svg.setAttribute('role','img');
 svg.setAttribute('aria-label',beats.filter(b=>b[1]=='S').length+' beats from the heart, '+beats.filter(b=>b[1]=='P').length+' from the pacemaker, in 5 seconds');
 svg.innerHTML=beats.map(([t,e])=>e=='P'?`<path d="M${X(t)} 70V380" stroke="${YELLOW}" stroke-width="8"/><text class="tag" x="${X(t)+18}" y="82" fill="${YELLOW}">PACED</text>`:'').join('')
  +`<path fill="none" stroke="${own}" stroke-width="9" stroke-linejoin="round" d="M${T.signal.filter(p=>p[0]<=span).map(p=>X(p[0]).toFixed(1)+' '+Y(p[1]).toFixed(1)).join('L')}"/>`;
});

// ---- Dual-chamber build ----
(function(){
 const w=(d,col)=>`<path d="${d}" fill="none" stroke="${col}" stroke-width="9" stroke-linecap="round" stroke-linejoin="round"/>`;
 const txt=(x,y,a,b,anchor)=>`<text x="${x}" y="${y}" fill="#fff" text-anchor="${anchor||'start'}" style="font:800 44px Manrope;letter-spacing:-.04em">${a}<tspan x="${x}" dy="42" style="font:700 30px Manrope;letter-spacing:-.02em">${b}</tspan></text>`;
 const led=(x,y,col)=>`<circle cx="${x}" cy="${y}" r="58" fill="${col}" opacity=".35"/><circle cx="${x}" cy="${y}" r="34" fill="${col}" stroke="#fff" stroke-width="6"/>`;
 document.getElementById('rig').innerHTML=
  `<image href="assets/img/esp32-devkit-v1.svg" x="465" y="20" width="350" height="657"/>`
  +`<image href="assets/img/potentiometer.svg" x="150" y="100" width="180" height="180"/><image href="assets/img/potentiometer.svg" x="150" y="390" width="180" height="180"/>`
  // wired like firmware/wokwi_modes/diagram.json: D34, D35, D21, D19, D18
  +w('M330 188H481','#fff')+w('M330 480H400V219H481','#fff')
  +w('M798 219H850V120H930','#fff')+w('M798 251H870V345H930','#fff')+w('M798 282H835V570H930','#fff')
  +[[481,188],[481,219],[798,219],[798,251],[798,282]].map(([x,y])=>`<circle cx="${x}" cy="${y}" r="12" fill="#fff"/>`).join('')
  +txt(150,318,'Atrium','')+txt(150,608,'Ventricle','')
  +led(960,120,'#ff3b4e')+led(960,345,'#ff3b4e')+led(960,570,'#30e07a')
  +txt(1030,112,'Atrium','paced')+txt(1030,337,'Ventricle','paced')+txt(1030,562,'Own beat','sensed');
})();
