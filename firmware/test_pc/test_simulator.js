// Checks the browser simulator against the results of the firmware tests (lancer_tests.py).
// Usage: node firmware/test_pc/test_simulator.js
const {singleChamber,dualChamber}=require('../demo/simulator.js');
let failed=0;
function check(name,ok,detail){if(!ok)failed++;console.log((ok?'OK    ':'FAIL  ')+name+': '+detail);}
function run(pm,sets,ms,from=3000){for(const [k,v] of sets)pm.set(k,v);const ev=[];let seen=0;
 for(let t=2;t<=ms;t+=2){pm.step();for(const e of pm.ecg&&t%1000==0?pm.ecg().evt:[])if(e[0]>seen){seen=e[0];if(e[0]>=from)ev.push(e);}}
 const rr=[...new Set(ev.slice(1).map((e,i)=>e[0]-ev[i][0]))].sort((a,b)=>a-b);
 return {S:ev.filter(e=>e[1]=='S').length,P:ev.filter(e=>e[1]=='P').length,rr,state:pm.state()};}
const show=r=>`${r.S} S, ${r.P} P, RR ${r.rr.join(' ')} ms`;
let r=run(singleChamber(),[],15000);check('75 bpm heart, no pulse',r.P==0&&r.S>=14&&r.rr.every(x=>x>800&&x<810),show(r));
r=run(singleChamber(),[['coeur','40']],15000);check('40 bpm heart, paced at 60',r.P>=9&&Math.max(...r.rr)<=1002,show(r));
r=run(singleChamber(),[['mode_coeur','bloc']],15000);check('missed beats, only the gaps are paced',r.S>0&&r.P>0&&Math.max(...r.rr)<=1002,show(r));
r=run(singleChamber(),[['mode_coeur','asystolie']],15000);check('silent heart, paced at 60 with a pause alarm',r.S==0&&r.P>=11&&!!(r.state.anomalies&2),show(r));
r=run(singleChamber(),[['coeur','150']],15000);check('150 bpm heart, tachycardia alarm',r.P==0&&!!(r.state.anomalies&1),show(r));
r=run(singleChamber(),[['mode','OOO'],['mode_coeur','asystolie']],15000);check('OOO, no pulse',r.P==0,show(r));
let pm=singleChamber();
const bad=[['freq','300'],['freq','30x'],['seuil','100'],['refr','900'],['mode','XYZ'],['nothing','1']];
check('out-of-range settings refused',bad.every(([k,v])=>pm.set(k,v)),bad.map(([k,v])=>pm.set(k,v)).join(' | '));
pm.set('batterie','3200');pm.step();check('battery at end of life, settings locked',pm.state().niveau_batt==2&&!!pm.set('freq','70'),pm.set('freq','70'));
for(const m of ['AAI','VVI','DDD']){r=run(dualChamber(),[['mode',m],['eam','600'],['evm','600']],15000);check(m+' with both chambers silent, every beat paced',r.S==0&&r.P>=10&&r.rr.every(x=>x>=998&&x<=1002),show(r));}
process.exit(failed?1:0);
