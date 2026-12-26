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
const webp=(from,to,q=88)=>execFileSync('ffmpeg',['-v','error','-y','-i',from,'-c:v','libwebp','-quality',String(q),'-compression_level','6',to]);

(async()=>{
 await new Promise(r=>server.listen(0,r));
 const url='http://localhost:'+server.address().port;
 const browser=await chromium.launch({executablePath:process.env.CHROME_PATH||'/usr/bin/google-chrome',args:['--no-sandbox']});
 const block=p=>p.route(/openstreetmap|thingspeak/,r=>r.abort());

 // the monitor, just before the end of a sweep that holds two own beats and a paced one
 let p=await browser.newPage({viewport:{width:1300,height:1000},deviceScaleFactor:2});await block(p);
 await p.clock.install();await p.goto(url+'/monitor/');
 for(let i=0;i<200;i++)await p.clock.runFor(40);
 for(let i=0;i<400;i++){await p.clock.runFor(20);if(await p.evaluate(()=>px>W*.95&&px<W*.985))break;}
 await p.locator('.ecran').screenshot({path:TMP+'/monitor.png'});
 webp(TMP+'/monitor.png',PUBLIC+'/assets/img/monitor.webp');

 // social card
 p=await browser.newPage({viewport:{width:1280,height:640}});await p.clock.install();await p.goto(url+'/');
 await p.addStyleTag({content:'nav{display:none}.wrap{width:1280px}#hero{margin:0;border-radius:0;height:640px!important}#hero .go{display:none!important}'});
 for(let i=0;i<24;i++)await p.clock.runFor(50);
 await p.screenshot({path:PUBLIC+'/assets/social.png'});
 await browser.close();server.close();fs.rmSync(TMP,{recursive:true});
})();
