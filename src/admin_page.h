// Admin page served at http://<crowpanel>:8080/. Plain HTML/CSS/JS, no
// external libraries, so it works on a LAN without internet.
#pragma once
#include <pgmspace.h>

const char ADMIN_PAGE_HTML[] PROGMEM = R"rawliteral(<!doctype html>
<html lang="en"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cistern Admin</title>
<style>
:root{color-scheme:light;--bg:#f4f4f2;--surface:#fcfcfb;--border:#e2e1dc;--text:#0b0b0b;--text2:#52514e;--muted:#8a8984;
--grid:#ecebe7;--s1:#2a78d6;--s2:#eb6834;--good:#1f7a3a;--warn:#a15c00;--bad:#c0322f;--btn:#0b0b0b;--btntext:#fff}
@media (prefers-color-scheme:dark){:root{color-scheme:dark;--bg:#111110;--surface:#1a1a19;--border:#2e2e2c;--text:#f0efec;
--text2:#c3c2b7;--muted:#8d8c85;--grid:#262624;--s1:#3987e5;--s2:#d95926;--good:#4cb86a;--warn:#e0a03a;--bad:#e66767;--btn:#f0efec;--btntext:#111}}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--text);font:14px/1.45 -apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif}
.wrap{max-width:1100px;margin:0 auto;padding:20px 16px 48px}
header{display:flex;flex-wrap:wrap;align-items:baseline;justify-content:space-between;gap:8px;margin-bottom:16px}
h1{font-size:22px;margin:0}h2{font-size:15px;margin:0 0 12px}
.sub{color:var(--text2);font-size:13px}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(230px,1fr));gap:12px;margin-bottom:12px}
.card{background:var(--surface);border:1px solid var(--border);border-radius:10px;padding:14px 16px;min-width:0}
.big{font-size:30px;font-weight:650;font-variant-numeric:tabular-nums;line-height:1.1}
.unit{font-size:15px;color:var(--text2);font-weight:500}
dl{display:grid;grid-template-columns:auto 1fr;gap:3px 12px;margin:10px 0 0;font-size:13px}
dt{color:var(--text2)}dd{margin:0;text-align:right;font-variant-numeric:tabular-nums;overflow-wrap:anywhere}
.pill{display:inline-flex;align-items:center;gap:5px;font-size:12px;font-weight:600;padding:2px 8px;border-radius:99px;border:1px solid currentColor}
.ok{color:var(--good)}.warn{color:var(--warn)}.bad{color:var(--bad)}
.bar{display:flex;flex-wrap:wrap;gap:6px;align-items:center;margin:20px 0 10px}
button,.btn{font:inherit;font-size:13px;padding:6px 12px;border-radius:7px;border:1px solid var(--border);background:var(--surface);color:var(--text);cursor:pointer;text-decoration:none}
button.on{background:var(--btn);color:var(--btntext);border-color:var(--btn)}
button.primary{background:var(--btn);color:var(--btntext);border-color:var(--btn)}
.charts{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,480px),1fr));gap:12px}
.chart{position:relative;width:100%;height:220px}
.chart svg{display:block;width:100%;height:100%;overflow:visible}
.empty{display:flex;height:100%;align-items:center;justify-content:center;color:var(--muted)}
.legend{display:flex;gap:14px;font-size:12px;color:var(--text2);margin:-4px 0 8px}
.legend i{display:inline-block;width:10px;height:10px;border-radius:2px;margin-right:5px;vertical-align:-1px}
#tip{position:fixed;pointer-events:none;background:var(--surface);color:var(--text);border:1px solid var(--border);border-radius:7px;
padding:6px 9px;font-size:12px;box-shadow:0 4px 14px rgba(0,0,0,.15);display:none;z-index:9;white-space:nowrap}
.tablewrap{overflow-x:auto}
table{border-collapse:collapse;width:100%;font-size:12.5px;font-variant-numeric:tabular-nums}
th,td{padding:5px 8px;border-bottom:1px solid var(--grid);text-align:right;white-space:nowrap}
th{color:var(--text2);font-weight:600;position:sticky;top:0;background:var(--surface)}th:first-child,td:first-child{text-align:left}
form{display:grid;grid-template-columns:repeat(auto-fit,minmax(200px,1fr));gap:12px;align-items:end}
label{display:flex;flex-direction:column;gap:4px;font-size:12.5px;color:var(--text2)}
input[type=number]{font:inherit;padding:6px 8px;border-radius:7px;border:1px solid var(--border);background:var(--bg);color:var(--text);width:100%}
input[type=file]{font-size:12.5px;max-width:100%}
.msg{font-size:13px;margin-top:8px;min-height:1.2em}
progress{width:100%;height:8px}
.section{margin-top:12px}
</style></head><body><div class="wrap">
<header><div><h1>Cistern Admin</h1><div class="sub" id="updated">Loading…</div></div>
<div style="display:flex;gap:6px"><button id="refresh">Refresh</button><a class="btn" href="/data.csv">Download CSV</a></div></header>

<div class="grid">
 <div class="card"><h2>Tank</h2><div class="big" id="t-pct">–</div><dl id="t-dl"></dl></div>
 <div class="card"><h2>Battery</h2><div class="big" id="b-pct">–</div><dl id="b-dl"></dl></div>
 <div class="card"><h2>Outdoor node</h2><div id="n-state"></div><dl id="n-dl"></dl></div>
 <div class="card"><h2>CrowPanel</h2><div id="p-state"></div><dl id="p-dl"></dl></div>
</div>

<div class="bar"><span class="sub" style="margin-right:4px">Range</span>
 <button data-days="1">24 h</button><button data-days="7" class="on">7 days</button><button data-days="30">30 days</button><button data-days="90">90 days</button><button data-days="0">All</button></div>
<div class="charts">
 <div class="card"><h2>Tank level (%)</h2><div class="chart" id="c-level"></div></div>
 <div class="card"><h2>Water in and out per day (gallons)</h2>
  <div class="legend"><span><i style="background:var(--s1)"></i>In</span><span><i style="background:var(--s2)"></i>Out</span></div>
  <div class="chart" id="c-flow"></div></div>
 <div class="card"><h2>Rain per day (inches)</h2><div class="chart" id="c-rain"></div></div>
 <div class="card"><h2>Battery voltage (V)</h2><div class="chart" id="c-batt"></div></div>
</div>

<div class="card section"><h2>Recent readings</h2><div class="tablewrap" style="max-height:360px"><table id="log"></table></div></div>

<div class="card section"><h2>Settings</h2>
<form id="settings">
 <label>Sensor face to full-water line (cm)<input type="number" name="gap_cm" step="0.5" min="0" max="80"></label>
 <label>Report interval (min)<input type="number" name="interval_min" step="1" min="1" max="240"></label>
 <label>Tank capacity when full (gal)<input type="number" name="capacity_gal" step="1" min="50" max="50000"></label>
 <label>Rain gauge (mm per tip)<input type="number" name="mm_per_tip" step="0.01" min="0.05" max="2"></label>
 <div><button class="primary" type="submit">Save</button></div>
</form>
<div class="msg sub" id="s-msg"></div></div>

<div class="grid section">
 <div class="card"><h2>Outdoor node firmware</h2>
  <div class="sub">Upload <code>.pio/build/esp32dev/firmware.bin</code>. The node downloads it on its next report.</div>
  <div style="margin-top:10px"><input type="file" id="f-node" accept=".bin"></div>
  <div style="display:flex;gap:6px;margin-top:10px"><button class="primary" id="u-node">Queue update</button><button id="x-node">Cancel pending</button></div>
  <progress id="p-node" max="100" value="0" hidden></progress><div class="msg sub" id="m-node"></div></div>
 <div class="card"><h2>CrowPanel firmware</h2>
  <div class="sub">Upload <code>.pio/build/esp32-s3-devkitc-1/firmware.bin</code>. The CrowPanel restarts when it finishes.</div>
  <div style="margin-top:10px"><input type="file" id="f-panel" accept=".bin"></div>
  <div style="margin-top:10px"><button class="primary" id="u-panel">Update CrowPanel</button></div>
  <progress id="p-panel" max="100" value="0" hidden></progress><div class="msg sub" id="m-panel"></div></div>
</div>
</div><div id="tip"></div>
<script>
const $=s=>document.querySelector(s);
let status=null,rows=[],days=7;

function ago(sec){if(sec<90)return sec+' s ago';if(sec<5400)return Math.round(sec/60)+' min ago';if(sec<172800)return Math.round(sec/3600)+' h ago';return Math.round(sec/86400)+' days ago'}
function dur(s){const d=Math.floor(s/86400),h=Math.floor(s%86400/3600),m=Math.floor(s%3600/60);return (d?d+'d ':'')+h+'h '+m+'m'}
function dl(el,pairs){el.innerHTML=pairs.map(([k,v])=>`<dt>${k}</dt><dd>${v}</dd>`).join('')}
function pill(cls,text){return `<span class="pill ${cls}">${cls==='ok'?'●':cls==='warn'?'▲':'■'} ${text}</span>`}
function esc(s){return String(s).replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]))}

async function loadStatus(){
  const r=await fetch('/api/status');status=await r.json();
  const n=status.node,l=n.last||{},s=status.settings,p=status.panel,o=status.node_ota;
  const now=p.now>1e9?p.now:Date.now()/1000;
  // Tank
  if(n.seen&&l.level_pct>=0){$('#t-pct').innerHTML=`${l.level_pct}<span class="unit">%</span>`}else $('#t-pct').textContent='–';
  dl($('#t-dl'),[['Gallons',n.seen&&l.level_pct>=0?Math.round(l.level_pct/100*s.capacity_gal)+' of '+s.capacity_gal:'–'],
    ['Distance',l.distance>=0?l.distance+' cm':(l.level==='full'?'full (blind zone)':'no echo')],
    ['Sensor',l.level==='error'?pill('bad','no echo'):l.level==='full'?pill('ok','full'):pill('ok','measuring')]]);
  // Battery
  $('#b-pct').innerHTML=n.seen?`${l.battery}<span class="unit">%</span>`:'–';
  dl($('#b-dl'),[['Voltage',l.batt_v!=null?l.batt_v.toFixed(2)+' V':'–'],['Solar input',l.solar_v!=null?l.solar_v.toFixed(2)+' V':'–'],
    ['Charging',l.charging?pill('ok','yes'):'no']]);
  // Node
  const age=n.seen?now-n.last_seen:null,late=n.seen&&age>s.interval_min*60*2.5;
  $('#n-state').innerHTML=!n.seen?pill('warn','not heard since restart'):late?pill('bad','overdue'):pill('ok','reporting');
  const cfgOk=n.cv===s.cv;
  let otaTxt=o.pending_md5?`pending (${o.attempts} tries)`:(o.last_result||'none');
  dl($('#n-dl'),[['Last report',n.seen?ago(Math.round(age)):'–'],['Reports / missed',n.seen?n.packets+' / '+n.missed:'–'],
    ['Firmware',n.fw||'–'],['Settings',n.seen?(cfgOk?pill('ok','applied'):pill('warn','sent on next report')):'–'],['Update',esc(otaTxt)],['MAC',n.mac||'–']]);
  // Panel
  $('#p-state').innerHTML=p.sd_ok?pill('ok','microSD OK'):pill('bad','no microSD');
  dl($('#p-dl'),[['IP',p.ip],['Wi-Fi',p.rssi+' dBm, ch '+p.channel],['Uptime',dur(p.uptime_s)],['Free heap',Math.round(p.heap_free/1024)+' KB'],
    ['microSD',p.sd_ok?p.sd_used_mb+' / '+p.sd_total_mb+' MB':'–'],['Firmware',p.fw]]);
  // Settings form (don't overwrite while editing)
  const f=$('#settings');if(!f.contains(document.activeElement)){for(const k of ['gap_cm','interval_min','capacity_gal','mm_per_tip'])f[k].value=s[k]}
  $('#updated').textContent='Updated '+new Date().toLocaleTimeString();
}

async function loadCsv(){
  const r=await fetch('/data.csv');if(!r.ok){rows=[];return}
  let lines=(await r.text()).trim().split('\n');if(lines[0]&&lines[0].startsWith('measured_on'))lines=lines.slice(1);
  rows=lines.map(L=>{const c=L.split(',');return{t:+c[0]*1000,dist:+c[1],gal:+c[2],pct:+c[3],bpct:+c[4],tips:+c[6]||0,
    state:c[7]!==undefined&&c[7]!==''?+c[7]:(+c[1]>=0?0:2),bv:c[8]?+c[8]:NaN,sv:c[9]?+c[9]:NaN,chg:c[10]==='1',seq:c[11],
    dmin:c[13]?+c[13]:NaN,dmax:c[14]?+c[14]:NaN,ngood:c[15]!==undefined&&c[15]!==''?+c[15]:NaN}})
    .filter(r=>r.t>1e12);
}

// ---- Charts (inline SVG) ------------------------------------------------------
const tip=$('#tip');
function showTip(e,html){tip.innerHTML=html;tip.style.display='block';const x=e.clientX+14,y=e.clientY+14;
  tip.style.left=Math.min(x,innerWidth-tip.offsetWidth-8)+'px';tip.style.top=Math.min(y,innerHeight-tip.offsetHeight-8)+'px'}
function hideTip(){tip.style.display='none'}
function fmtT(t,withTime){const d=new Date(t);return withTime?d.toLocaleString([], {month:'short',day:'numeric',hour:'numeric',minute:'2-digit'}):d.toLocaleDateString([], {month:'short',day:'numeric'})}
function niceMax(v){if(v<=0)return 1;const p=Math.pow(10,Math.floor(Math.log10(v))),m=v/p;return (m<=1?1:m<=2?2:m<=5?5:10)*p}
function frame(el){const W=el.clientWidth,H=el.clientHeight,m={l:40,r:10,t:8,b:24};return{W,H,m,iw:W-m.l-m.r,ih:H-m.t-m.b}}
function axes(f,yMax,yMin,fmt,xTicks){let g='';for(let i=0;i<=4;i++){const v=yMin+(yMax-yMin)*i/4,y=f.m.t+f.ih-f.ih*i/4;
  g+=`<line x1="${f.m.l}" x2="${f.W-f.m.r}" y1="${y}" y2="${y}" stroke="var(--grid)"/><text x="${f.m.l-6}" y="${y+4}" text-anchor="end" font-size="11" fill="var(--muted)">${fmt(v)}</text>`}
  for(const[x,label]of xTicks)g+=`<text x="${x}" y="${f.H-6}" text-anchor="middle" font-size="11" fill="var(--muted)">${label}</text>`;return g}

function lineChart(el,pts,o){
  if(pts.length<2){el.innerHTML='<div class="empty">Not enough readings yet</div>';return}
  const f=frame(el),t0=pts[0].t,t1=pts[pts.length-1].t,span=Math.max(t1-t0,1);
  const yMin=o.min!=null?o.min:Math.min(...pts.map(p=>p.v)),yMax=o.max!=null?o.max:Math.max(...pts.map(p=>p.v));
  const lo=o.min!=null?yMin:yMin-(yMax-yMin)*0.1-0.01,hi=o.max!=null?yMax:yMax+(yMax-yMin)*0.1+0.01;
  const X=t=>f.m.l+(t-t0)/span*f.iw,Y=v=>f.m.t+f.ih-(v-lo)/(hi-lo)*f.ih;
  let d='';pts.forEach((p,i)=>{const gap=i>0&&p.t-pts[i-1].t>o.gapMs;d+=(i===0||gap?'M':'L')+X(p.t).toFixed(1)+' '+Y(p.v).toFixed(1)});
  const ticks=[];for(let i=0;i<=4;i++){const t=t0+span*i/4;ticks.push([X(t),fmtT(t,span<2*864e5)])}
  el.innerHTML=`<svg role="img" aria-label="${o.label}">${axes(f,hi,lo,o.fmt,ticks)}<path d="${d}" fill="none" stroke="var(--s1)" stroke-width="2" stroke-linejoin="round"/>
  <line class="xh" y1="${f.m.t}" y2="${f.m.t+f.ih}" stroke="var(--muted)" stroke-dasharray="3 3" visibility="hidden"/>
  <circle class="dot" r="4.5" fill="var(--s1)" stroke="var(--surface)" stroke-width="2" visibility="hidden"/>
  <rect x="${f.m.l}" y="${f.m.t}" width="${f.iw}" height="${f.ih}" fill="transparent"/></svg>`;
  const svg=el.firstChild,xh=svg.querySelector('.xh'),dot=svg.querySelector('.dot');
  svg.onmousemove=e=>{const r=svg.getBoundingClientRect(),t=t0+(e.clientX-r.left-f.m.l)/f.iw*span;
    let best=pts[0];for(const p of pts)if(Math.abs(p.t-t)<Math.abs(best.t-t))best=p;
    const x=X(best.t);xh.setAttribute('x1',x);xh.setAttribute('x2',x);xh.setAttribute('visibility','visible');
    dot.setAttribute('cx',x);dot.setAttribute('cy',Y(best.v));dot.setAttribute('visibility','visible');
    showTip(e,`<b>${o.tip(best.v)}</b><br><span style="color:var(--text2)">${fmtT(best.t,true)}</span>`)};
  svg.onmouseleave=()=>{xh.setAttribute('visibility','hidden');dot.setAttribute('visibility','hidden');hideTip()};
}

function barChart(el,data,series,o){
  if(!data.length||data.every(d=>series.every(s=>!d[s.key]))){el.innerHTML=`<div class="empty">${o.empty}</div>`;return}
  const f=frame(el),hi=niceMax(Math.max(...data.flatMap(d=>series.map(s=>d[s.key]||0))));
  const n=data.length,slot=f.iw/n,gap=2,bw=Math.max(2,Math.min(22,(slot*0.8-gap*(series.length-1))/series.length));
  const Y=v=>f.m.t+f.ih-v/hi*f.ih;let bars='';
  const every=Math.ceil(n/8),ticks=data.map((d,i)=>[f.m.l+slot*(i+0.5),i%every===0?d.label:'']).filter(t=>t[1]);
  data.forEach((d,i)=>{const cx=f.m.l+slot*(i+0.5),w=bw*series.length+gap*(series.length-1);
    series.forEach((s,j)=>{const v=d[s.key]||0;if(v<=0)return;const x=cx-w/2+j*(bw+gap),y=Y(v),h=f.m.t+f.ih-y,r=Math.min(4,bw/2,h);
      bars+=`<path d="M${x} ${f.m.t+f.ih}V${y+r}Q${x} ${y} ${x+r} ${y}H${x+bw-r}Q${x+bw} ${y} ${x+bw} ${y+r}V${f.m.t+f.ih}Z" fill="${s.color}"/>`});
    bars+=`<rect data-i="${i}" x="${f.m.l+slot*i}" y="${f.m.t}" width="${slot}" height="${f.ih}" fill="transparent"/>`});
  el.innerHTML=`<svg role="img" aria-label="${o.label}">${axes(f,hi,0,o.fmt,ticks)}${bars}</svg>`;
  el.firstChild.onmousemove=e=>{const i=e.target.dataset&&e.target.dataset.i;if(i==null){hideTip();return}const d=data[i];
    showTip(e,`<b>${d.label}</b><br>`+series.map(s=>`<span style="color:var(--text2)">${s.name}:</span> ${o.tip(d[s.key]||0)}`).join('<br>'))};
  el.firstChild.onmouseleave=hideTip;
}

// Water in/out: 5-point rolling median + asymmetric deadband so dry-day
// sensor/temp jitter never logs fake Water In:
//   - Drops book Water Out at >= 2% (~32 gal).
//   - Rises book Water In at >= 4% (~64 gal) when dry, or >= 2% within 6 h of rain.
function flows(rs,cap){
  const good=rs.filter(r=>r.state!==2),med=[];
  for(let i=0;i<good.length;i++){const w=good.slice(Math.max(0,i-2),i+3).map(r=>r.pct).sort((a,b)=>a-b);med.push(w[Math.floor(w.length/2)])}
  const byDay=new Map();if(!med.length)return byDay;
  let ref=med[0];
  for(let i=1;i<good.length;i++){
    let r6=0;for(let j=i;j>=0&&good[i].t-good[j].t<=216e5;j--)r6+=good[j].tips||0;
    const d=med[i]-ref,inMin=r6>0?2:4;
    if(d>=inMin||d<=-2){
      const k=new Date(good[i].t).toDateString(),e=byDay.get(k)||{in:0,out:0};
      if(d>0)e.in+=d/100*cap;else e.out+=-d/100*cap;
      byDay.set(k,e);ref=med[i];
    }
  }
  return byDay;
}
function dayList(t0,t1){const out=[],d=new Date(t0);d.setHours(0,0,0,0);while(d.getTime()<=t1){out.push(new Date(d));d.setDate(d.getDate()+1)}return out}

function render(){
  const s=status?status.settings:{capacity_gal:1600,mm_per_tip:0.3,interval_min:15};
  const now=Date.now(),from=days?now-days*864e5:(rows.length?rows[0].t:now),rs=rows.filter(r=>r.t>=from);
  const gapMs=Math.max(3,s.interval_min*3)*6e4;
  lineChart($('#c-level'),rs.filter(r=>r.state!==2).map(r=>({t:r.t,v:r.pct})),{min:0,max:100,fmt:v=>Math.round(v),tip:v=>v+'%',gapMs,label:'Tank level percent over time'});
  lineChart($('#c-batt'),rs.filter(r=>r.bv>0.5).map(r=>({t:r.t,v:r.bv})),{fmt:v=>v.toFixed(2),tip:v=>v.toFixed(2)+' V',gapMs,label:'Battery voltage over time'});
  const fl=flows(rs,s.capacity_gal),list=dayList(from,now);
  const rainBy=new Map();for(const r of rs){const k=new Date(r.t).toDateString();rainBy.set(k,(rainBy.get(k)||0)+r.tips)}
  const daily=list.map(d=>{const k=d.toDateString(),f=fl.get(k)||{in:0,out:0};return{label:fmtT(d.getTime()),in:f.in,out:f.out,rain:(rainBy.get(k)||0)*s.mm_per_tip/25.4}});
  barChart($('#c-flow'),daily,[{key:'in',name:'In',color:'var(--s1)'},{key:'out',name:'Out',color:'var(--s2)'}],{fmt:v=>Math.round(v),tip:v=>Math.round(v)+' gal',empty:'No level changes in this range',label:'Gallons in and out per day'});
  barChart($('#c-rain'),daily,[{key:'rain',name:'Rain',color:'var(--s1)'}],{fmt:v=>v.toFixed(2),tip:v=>v.toFixed(2)+' in',empty:'No rain in this range',label:'Rain per day in inches'});
  // Log table: newest first
  const last=rows.slice(-50).reverse();
  $('#log').innerHTML='<tr><th>Time</th><th>Level</th><th>Gallons</th><th>Distance</th><th>Pings</th><th>Battery</th><th>Solar</th><th>Rain tips</th></tr>'+
    (last.length?last.map(r=>`<tr><td>${fmtT(r.t,true)}</td><td>${r.state===2?'no echo':r.pct+'%'}</td><td>${r.state===2?'–':r.gal}</td>
    <td>${r.dist>=0?r.dist.toFixed(1)+' cm':(r.state===1?'full':'–')}</td><td>${!isNaN(r.ngood)?(r.ngood>0&&!isNaN(r.dmin)?r.dmin.toFixed(1)+'–'+r.dmax.toFixed(1)+' ('+r.ngood+')':'0'):'–'}</td><td>${r.bpct}%${r.bv>0?' · '+r.bv.toFixed(2)+' V':''}${r.chg?' ⚡':''}</td>
    <td>${r.sv>=0?r.sv.toFixed(2)+' V':'–'}</td><td>${r.tips}</td></tr>`).join(''):'<tr><td colspan="8" style="text-align:center;color:var(--muted)">No readings logged yet</td></tr>');
}

async function refresh(){try{await loadStatus()}catch(e){$('#updated').textContent='Status unavailable'}try{await loadCsv()}catch(e){}render()}
$('#refresh').onclick=refresh;
document.querySelectorAll('[data-days]').forEach(b=>b.onclick=()=>{document.querySelectorAll('[data-days]').forEach(x=>x.classList.remove('on'));b.classList.add('on');days=+b.dataset.days;render()});
addEventListener('resize',()=>{clearTimeout(window._rz);window._rz=setTimeout(render,150)});

$('#settings').onsubmit=async e=>{e.preventDefault();const f=e.target,body={};for(const k of ['gap_cm','interval_min','capacity_gal','mm_per_tip'])body[k]=+f[k].value;
  const r=await fetch('/api/settings',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});
  $('#s-msg').textContent=r.ok?'Saved. Gap and interval reach the node with its next report.':'Not saved: '+await r.text();if(r.ok){document.activeElement.blur();refresh()}};

function upload(url,file,bar,msg,done){if(!file){msg.textContent='Choose a .bin file first.';return}
  const fd=new FormData();fd.append('firmware',file,file.name);const x=new XMLHttpRequest();x.open('POST',url);
  bar.hidden=false;bar.value=0;msg.textContent='Uploading…';x.upload.onprogress=e=>{if(e.lengthComputable)bar.value=e.loaded/e.total*100};
  x.onload=()=>{bar.hidden=true;msg.textContent=x.status===200?done(x.responseText):'Failed: '+x.responseText};x.onerror=()=>{bar.hidden=true;msg.textContent='Upload failed (connection).'};x.send(fd)}
$('#u-node').onclick=()=>upload('/api/node/firmware',$('#f-node').files[0],$('#p-node'),$('#m-node'),()=>{refresh();return 'Queued. The node updates on its next report, or press BOOT on it now.'});
$('#x-node').onclick=async()=>{const r=await fetch('/api/node/cancel',{method:'POST'});$('#m-node').textContent=r.ok?'Pending update cancelled.':'Failed.';refresh()};
$('#u-panel').onclick=()=>upload('/api/update',$('#f-panel').files[0],$('#p-panel'),$('#m-panel'),()=>{setTimeout(refresh,15000);return 'Updated. The CrowPanel is restarting; this page refreshes in 15 s.'});

refresh();setInterval(loadStatus,30000);
</script></body></html>)rawliteral";
