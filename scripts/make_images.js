// Takes the pictures of the website from the real pages.
// Needs Node, Google Chrome, Playwright (npm i playwright) and ffmpeg.
// Usage: node scripts/make_images.js        (set CHROME_PATH if Chrome is elsewhere)
const {chromium}=require(process.env.PLAYWRIGHT||'playwright');
const {execFileSync}=require('child_process');
const fs=require('fs'),os=require('os'),path=require('path'),http=require('http');
const ROOT=path.join(__dirname,'..'),PUBLIC=path.join(ROOT,'public');
const TMP=fs.mkdtempSync(path.join(os.tmpdir(),'pictures-'));
const TYPES={'.html':'text/html','.js':'text/javascript','.css':'text/css','.svg':'image/svg+xml','.webp':'image/webp','.woff2':'font/woff2','.png':'image/png'};
const server=http.createServer((q,r)=>{let f=path.join(PUBLIC,q.url.split('?')[0]);if(f.endsWith('/'))f+='index.html';
 if(!fs.existsSync(f)){r.writeHead(404);return r.end();}r.writeHead(200,{'Content-Type':TYPES[path.extname(f)]||'application/octet-stream'});r.end(fs.readFileSync(f));});
const webp=(from,to,size,q=86)=>execFileSync('ffmpeg',['-v','error','-y','-i',from,'-vf','scale='+size,'-c:v','libwebp','-quality',String(q),'-compression_level','6',to]);

(async()=>{
 await new Promise(r=>server.listen(0,r));
 const url='http://localhost:'+server.address().port;
 const browser=await chromium.launch({executablePath:process.env.CHROME_PATH||'/usr/bin/google-chrome',args:['--no-sandbox']});
 const block=p=>p.route(/openstreetmap|thingspeak/,r=>r.abort());

 // parts of the app, for the cards of the first page
 const open=async(width=1300,height=2400)=>{const p=await browser.newPage({viewport:{width,height},deviceScaleFactor:2});await block(p);
  await p.clock.install();await p.goto(url+'/monitor/');return p;};
 const run=async(p,seconds)=>{for(let i=0;i<seconds*20;i++)await p.clock.runFor(50);};
 const sweep=async p=>{for(let i=0;i<500;i++){await p.clock.runFor(20);if(await p.evaluate(()=>px>W*.94&&px<W*.985))break;}};  // a full line of ECG
 // 4:3 piece of the page, w px wide, placed from the top left corner of an element
 const cut=async(p,selector,name,w,dx,dy)=>{
  const o=await p.locator(selector).first().evaluate(e=>{const r=e.getBoundingClientRect();return {x:r.x,y:r.y};});
  await p.screenshot({path:TMP+'/part.png',clip:{x:o.x+dx,y:o.y+dy,width:w,height:w*.75}});
  webp(TMP+'/part.png',PUBLIC+'/assets/img/'+name+'.webp','800:600');};

 let p=await open();await run(p,58);await sweep(p);
 await cut(p,'.ecran','app-ecg',680,0,0);
 await cut(p,'.reglages .carte','app-settings',412,-6,-4);
 await cut(p,'#rrc','app-history',620,-14,-60);
 await p.setViewportSize({width:1300,height:812});await sweep(p);
 await p.screenshot({path:TMP+'/app.png'});webp(TMP+'/app.png',PUBLIC+'/assets/img/app.webp','1800:-2');
 await p.setViewportSize({width:1300,height:2400});
 await p.locator('#ecgSt button',{hasText:'Paper'}).click();await sweep(p);await cut(p,'.ecran','app-paper',560,0,0);
 await p.locator('#ecgSt button',{hasText:'Screen'}).click();
 await p.locator('#hList button',{hasText:'Racing'}).click();await run(p,12);await sweep(p);await cut(p,'.ecran','app-alarm',500,735,-4);
 p=await open();await p.locator('#chambers button',{hasText:'Dual'}).click();await run(p,10);await cut(p,'#cSondes','app-chambers',412,-6,-4);
 p=await open(560,3600);await run(p,8.5);await cut(p,'#hearts','app-hearts',560,-14,-10);await cut(p,'#n1','app-countdown',520,-34,-90);

 // social card: the title and the first window
 p=await browser.newPage({viewport:{width:1280,height:640}});await p.clock.install();await p.goto(url+'/');
 await p.addStyleTag({content:'.bar,.actions{display:none!important}section.hero{padding-top:36px!important}.field{margin-top:28px!important}'});
 for(let i=0;i<24;i++)await p.clock.runFor(50);
 await p.screenshot({path:PUBLIC+'/assets/social.png'});
 await browser.close();server.close();fs.rmSync(TMP,{recursive:true});
})();
