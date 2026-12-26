"""Builds public/monitor/index.html: the real dashboard, on its own, for the website.

The page is copied as it is from pacemaker/page_web.h. A script added before its
own replaces fetch() for /api/etat, /api/ecg and /api/config with the pacemaker
in simulator.js, which answers in the board's JSON format.
Run it again after any change to page_web.h or simulator.js.

Usage: python firmware/demo/construire_demo.py
"""
import re
from pathlib import Path

HERE = Path(__file__).resolve().parent
PUBLIC = HERE.parents[1] / "public"
page = re.search(r'R"HTML\((.*)\)HTML"', (HERE.parent / "pacemaker" / "page_web.h").read_text(encoding="utf-8"), re.S).group(1)
simulator = (HERE / "simulator.js").read_text(encoding="utf-8")

BRIDGE = """
let pm=singleChamber();
realTime(()=>pm);
const answer=(code,obj)=>new Response(JSON.stringify(obj),{status:code,headers:{"Content-Type":"application/json"}});
window.DEMO={use(kind){pm=kind=="dual"?dualChamber():singleChamber();},resetCounts(){pm.resetCounts();}};
const realFetch=window.fetch.bind(window);
window.fetch=async(url,opt)=>{
 if(url=="/api/etat")return answer(200,pm.state());
 if(url=="/api/ecg")return answer(200,pm.ecg());
 if(url=="/api/config"){
  const errors=[...new URLSearchParams(opt&&opt.body)].map(([n,v])=>pm.set(n,v)).filter(Boolean);
  return errors.length?answer(400,{ok:false,erreur:errors.join(". ")}):answer(200,{ok:true});}
 return realFetch(url,opt);
};
"""

assert page.count("<script>") == 1
page = page.replace("<script>", "<script>\n(function(){\n" + simulator + BRIDGE + "})();\n</script>\n<script>", 1)
# on the website, the logo leads back to the project page
page = page.replace('<span class="logo">', '<a class="logo" href="../" style="color:inherit;text-decoration:none">', 1).replace("<b>Pacemaker</b></span></span>", "<b>Pacemaker</b></span></a>", 1)
out = PUBLIC / "monitor" / "index.html"
out.write_text(page, encoding="utf-8")
(PUBLIC / "assets" / "simulator.js").write_text(simulator, encoding="utf-8")
print(f"public/monitor/index.html: {len(page.encode('utf-8')) / 1024:.1f} KB")
