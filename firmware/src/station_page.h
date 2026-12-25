// The stationary node's web page (env:station), served by net.cpp instead of
// net_page.h. It answers a repeater's questions first: is it relaying, does
// anyone hear it, who does it hear, what happened to each packet. One HTML file
// with no outside resources (it must work without internet), on /api/* plus
// the station's own /api/station, /api/packets and /api/traffic (traffic.h).
// Everything from the mesh (names, texts) goes through esc() or textContent.
#pragma once

static const char STATION_PAGE[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Mesh station</title>
<link rel="icon" href="data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 16 16'%3E%3Crect width='16' height='16' rx='3' fill='%2316202e'/%3E%3Cpath d='M8 13V7M4.5 8a4 4 0 0 1 7 0M2.5 6a6.5 6.5 0 0 1 11 0' stroke='%236aabf1' stroke-width='1.5' fill='none' stroke-linecap='round'/%3E%3C/svg%3E">
<style>
:root{color-scheme:light;--bg:#fff;--soft:#f3f5f8;--fg:#17202b;--mut:#5b6775;--line:#dfe4ea;--axis:#b9c2cc;--acc:#1b64be;--s1:#257de0;--s2:#00b894;--s3:#aab4bf;--h1:#0e3d7e;--h2:#257de0;--h3:#84b9f3;--ok:#006c10;--okd:#0aac23;--warn:#8a5a00;--warnd:#fbb315;--bad:#b3261e;--badd:#dc3c3d;--rail:#16202e;--btn:#1b64be}
@media(prefers-color-scheme:dark){:root{color-scheme:dark;--bg:#141b26;--soft:#1c2532;--fg:#e8edf3;--mut:#9aa7b6;--line:#2a3544;--axis:#465364;--acc:#84b9f3;--s1:#338ced;--s2:#00a888;--s3:#5d6a79;--h1:#cce3fd;--h2:#519ced;--h3:#2370cd;--ok:#53c556;--warn:#fbb315;--bad:#ff8a80;--rail:#0d131c;--btn:#2370cd}}
*{box-sizing:border-box}
body{margin:0;font:15px/1.5 system-ui,-apple-system,"Segoe UI",sans-serif;background:var(--bg);color:var(--fg);-webkit-text-size-adjust:100%;display:grid;grid-template-columns:216px minmax(0,1fr);min-height:100vh}
[hidden]{display:none!important}
#rail{background:var(--rail);color:#e8edf3;padding:20px 12px;position:sticky;top:0;height:100vh;display:flex;flex-direction:column;gap:18px}
#who{padding:0 10px}#who b{display:block;font-size:16px;line-height:1.3;overflow-wrap:anywhere}#who span{color:#9aa7b6;font-size:13px}
#link{padding:0 10px;font-size:13px;color:#b9c4d0;margin-top:auto}
.dot{display:inline-block;width:9px;height:9px;border-radius:50%;background:#9aa7b6;margin-right:7px}.dot.ok{background:#53c556}.dot.warn{background:#fbb315}.dot.bad{background:#ff6b60}
nav{display:flex;flex-direction:column;gap:2px}
nav button{border:0;background:none;color:#b9c4d0;padding:8px 10px;border-radius:6px;font:inherit;text-align:left;cursor:pointer;white-space:nowrap}
nav button:hover{color:#fff}nav button.on{background:#27354a;color:#fff;font-weight:600}
nav .n{margin-left:6px;padding:0 6px;border-radius:9px;background:#338ced;color:#fff;font-size:12px}
main{padding:26px 34px 80px;max-width:1180px;min-width:0}
section{display:none}section.on{display:block}
#lost{background:var(--badd);color:#fff;padding:9px 14px;border-radius:8px;margin-bottom:18px}
.stale section{opacity:.5}
h1{font-size:30px;line-height:1.2;margin:0 0 4px;font-weight:680;letter-spacing:-.01em;text-wrap:balance}
h2{font-size:17px;margin:0 0 2px;font-weight:650}
.sub{color:var(--mut);margin:0 0 14px;max-width:70ch}
.block{border-top:1px solid var(--line);padding-top:18px;margin-top:26px}
.head{display:flex;gap:12px 18px;align-items:flex-end;flex-wrap:wrap;justify-content:space-between}.head .sub{margin-bottom:12px}
.mut{color:var(--mut)}.ok{color:var(--ok)}.warn{color:var(--warn)}.bad{color:var(--bad)}.sm{font-size:13px}
.mono{font-family:ui-monospace,SFMono-Regular,Menlo,monospace;font-size:.9em}
a{color:var(--acc)}
#todo{list-style:none;margin:16px 0 0;padding:0;display:grid;gap:8px}
#todo li{background:var(--soft);border-radius:8px;padding:10px 14px;display:grid;grid-template-columns:20px 1fr;gap:0 8px}
#todo svg{width:18px;height:18px;margin-top:2px}#todo p{margin:0;color:var(--mut);max-width:75ch}
.seg{display:inline-flex;background:var(--soft);border-radius:8px;padding:3px}.seg button{border:0;background:none;color:var(--mut);font:inherit;font-size:14px;padding:4px 12px;border-radius:6px;cursor:pointer}.seg button.on{background:var(--bg);color:var(--fg);font-weight:600;box-shadow:0 1px 2px rgba(0,0,0,.16)}
.figs{display:flex;flex-wrap:wrap;gap:16px 40px;margin:4px 0 18px}
.figs b{display:block;font-size:26px;line-height:1.2;font-weight:650}.figs span{color:var(--mut);font-size:13.5px}
.legend{display:flex;gap:4px 18px;flex-wrap:wrap;font-size:13.5px;color:var(--mut);margin:0 0 6px}.legend i{display:inline-block;width:11px;height:11px;border-radius:3px;margin-right:6px;vertical-align:-1px}
.plot{position:relative}.plot svg{display:block;width:100%;touch-action:pan-y}.plot text{fill:var(--mut);font-size:12px}
.tip{position:absolute;pointer-events:none;background:var(--bg);border:1px solid var(--axis);border-radius:8px;padding:8px 11px;font-size:13px;box-shadow:0 4px 16px rgba(0,0,0,.16);z-index:4;white-space:nowrap}
.tip b{font-variant-numeric:tabular-nums}.tip i{display:inline-block;width:11px;height:3px;border-radius:2px;margin-right:6px;vertical-align:3px}
details{margin-top:10px}summary{cursor:pointer;color:var(--acc);font-size:14px}
.cols{display:grid;grid-template-columns:minmax(0,1.7fr) minmax(0,1fr);gap:0 44px}
.scroll{overflow-x:auto}
table{width:100%;border-collapse:collapse;font-size:14px}
th{color:var(--mut);font-weight:500;font-size:13px;text-align:left;padding:6px 12px 6px 0;border-bottom:1px solid var(--axis);white-space:nowrap}
td{padding:8px 12px 8px 0;border-bottom:1px solid var(--line);vertical-align:top;font-variant-numeric:tabular-nums}
td.num,th.num{text-align:right}td.nw{white-space:nowrap}
td .mut{font-size:13px}
.empty{color:var(--mut);padding:22px 0}
.sig{display:inline-flex;gap:2px;align-items:flex-end;height:13px;margin-right:7px}.sig i{width:4px;background:var(--line);border-radius:1px}.sig i.f{background:var(--s1)}
.bar{height:8px;border-radius:0 4px 4px 0;background:var(--s1);min-width:2px}
.badge{display:inline-block;white-space:nowrap;padding:0 7px;border-radius:5px;background:var(--soft);color:var(--mut);font-size:12px;margin-left:6px}
input,select{padding:8px 10px;border:1px solid var(--axis);border-radius:7px;background:var(--bg);color:var(--fg);font:inherit;min-width:0}
:focus-visible{outline:2px solid var(--s1);outline-offset:2px}
.btn{border:0;border-radius:7px;padding:9px 16px;font:inherit;font-weight:600;cursor:pointer;background:var(--btn);color:#fff}.btn.alt{background:var(--soft);color:var(--fg)}.btn:disabled{opacity:.5;cursor:default}
.tools{display:flex;gap:8px;flex-wrap:wrap;margin:0 0 12px;align-items:center}
form .f{display:grid;grid-template-columns:repeat(auto-fit,minmax(190px,1fr));gap:14px 18px;margin-top:10px;align-items:end}
label.l{display:block}label.l>span{display:block;font-size:14px;margin-bottom:4px}label.l input,label.l select{width:100%}
.role{display:grid;gap:8px;margin-top:10px;max-width:760px}.role label{display:grid;grid-template-columns:20px 1fr;gap:0 8px;padding:11px 14px;border:1px solid var(--line);border-radius:8px;cursor:pointer}.role label:has(:checked){border-color:var(--s1);background:var(--soft)}.role input{margin:4px 0 0}.role span{color:var(--mut)}
.save{position:sticky;bottom:0;background:var(--bg);border-top:1px solid var(--line);padding:12px 0;margin-top:24px;display:flex;gap:10px;align-items:center}
.kv{display:grid;grid-template-columns:minmax(120px,auto) 1fr;gap:7px 20px;margin-top:8px}.kv dt{color:var(--mut)}.kv dd{margin:0;overflow-wrap:anywhere}
.two{display:grid;grid-template-columns:1fr 1fr;gap:0 44px}
.msg{padding:11px 0;border-bottom:1px solid var(--line);max-width:760px}.msg p{margin:2px 0 0;white-space:pre-wrap;overflow-wrap:anywhere}
#drop{display:block;border:1.5px dashed var(--axis);border-radius:8px;padding:20px;text-align:center;color:var(--mut);cursor:pointer;margin:10px 0}#drop.over{border-color:var(--s1);color:var(--fg)}
progress{width:100%;accent-color:var(--s1)}
#toast{position:fixed;bottom:20px;left:50%;transform:translateX(-50%);background:var(--fg);color:var(--bg);padding:9px 16px;border-radius:8px;z-index:9;max-width:90vw}
@media(max-width:860px){body{display:block}#rail{position:sticky;height:auto;z-index:6;padding:10px 12px 0;gap:6px}#who{display:flex;gap:4px 10px;align-items:baseline;flex-wrap:wrap}#who b{font-size:15px}#link{order:1;margin:0}nav{order:2;flex-direction:row;overflow-x:auto;margin:0 -12px;padding:0 12px 6px}main{padding:18px 16px 70px}.cols,.two{grid-template-columns:minmax(0,1fr)}h1{font-size:25px}.figs{display:grid;grid-template-columns:1fr 1fr;margin-top:16px}}
@media(max-width:600px){.wide{display:none}}
@media(min-width:601px){.narrow{display:none}}
</style></head><body>
<div id="rail"><div id="who"><b id="name">Mesh station</b><span class="mono" id="nid"></span></div>
<nav id="nav"><button data-t="over" class="on">Overview</button><button data-t="pkts">Packets</button><button data-t="nodes">Nodes</button><button data-t="msgs">Messages<span class="n" id="unread" hidden></span></button><button data-t="cfg">Settings</button><button data-t="sys">System</button></nav>
<div id="link"><span class="dot" id="ldot"></span><span id="ltext">Connecting</span></div></div>
<main id="main"><div id="lost" role="alert" hidden></div>

<section id="over" class="on">
<h1 id="vt">Connecting to the station</h1><p class="sub" id="vs"></p>
<ul id="todo"></ul>
<div class="block"><div class="head"><div><h2>What it did with the packets it heard</h2><p class="sub" id="since"></p></div>
<div class="seg" id="range"><button data-h="24" class="on">24 hours</button><button data-h="168">7 days</button></div></div>
<div class="figs" id="figs"></div>
<div class="legend"><span><i style="background:var(--s1)"></i>Repeated by this station</span><span><i style="background:var(--s2)"></i>A neighbour repeated it first</span><span><i style="background:var(--s3)"></i>Not for repeating</span></div>
<div class="plot" id="plot"></div>
<details><summary>Show as a table</summary><div class="scroll"><table id="ptab"></table></div></details></div>
<div class="cols"><div class="block"><h2>Neighbours</h2><p class="sub">The nodes whose signal reaches the antenna directly. Everything else arrives through them. <a id="mapl" target="_blank" rel="noopener noreferrer">Who hears this station, on meshmap.pro</a></p><div class="scroll"><table id="links"></table></div></div>
<div class="block"><h2>Kinds of packets</h2><p class="sub">Since the last restart.</p><table id="types"></table></div></div>
</section>

<section id="pkts"><div class="head"><div><h1>Packets</h1><p class="sub">The last 60 heard, and what the station did with each. Copies of the same packet are counted, not listed.</p></div></div>
<div class="tools"><select id="pfate" aria-label="Outcome"><option value="">All outcomes</option><option value="relayed">Repeated</option><option value="covered">Neighbour was first</option><option value="lasthop">No hops left</option><option value="forus">For this station</option><option value="elsewhere">Meant for another relay</option><option value="dropped">Dropped</option></select>
<select id="ptype" aria-label="Kind"><option value="">All kinds</option></select><button class="btn alt" id="pause">Pause</button></div>
<div class="scroll"><table><thead><tr><th>Heard</th><th>From</th><th class="wide">To</th><th>Kind</th><th class="wide">Hops</th><th class="wide">Reached us from</th><th class="wide">Signal</th><th>Outcome</th></tr></thead><tbody id="pl"></tbody></table></div></section>

<section id="nodes"><h1>Nodes</h1><p class="sub" id="nsum"></p>
<div id="reach"><h2>Reach</h2><p class="sub">Nodes that share a position, by distance and direction from here. North is up.</p>
<div class="legend"><span><i style="background:var(--h1);border-radius:50%"></i>Direct or 1 hop</span><span><i style="background:var(--h2);border-radius:50%"></i>2 or 3 hops</span><span><i style="background:var(--h3);border-radius:50%"></i>4 hops or more</span></div>
<div class="plot" id="rplot" style="max-width:520px"></div></div>
<div class="block"><div class="tools"><input id="q" type="search" placeholder="Search by name or ID" aria-label="Search nodes"><select id="sort" aria-label="Sort by"><option value="heard">Last heard</option><option value="pkts">Most packets</option><option value="hops">Fewest hops</option><option value="dist">Nearest</option><option value="name">Name</option></select></div>
<div class="scroll"><table><thead><tr><th>Node</th><th>Heard</th><th>Hops</th><th class="num">Packets</th><th class="wide">Last came through</th><th class="wide">Power</th><th>Distance</th></tr></thead><tbody id="nl"></tbody></table></div></div></section>

<section id="msgs"><h1>Messages</h1><p class="sub">The station can send too. Direct messages are retried until the other node confirms.</p>
<div class="tools"><select id="to" aria-label="Send to" style="max-width:240px"></select><input id="text" aria-label="Message" placeholder="Message" autocomplete="off" style="flex:1;min-width:180px"><button class="btn" id="send">Send</button></div><p class="sm mut" id="cnt" style="margin:0 0 6px"></p><div id="ml"></div></section>

<section id="cfg"><h1>Settings</h1><p class="sub">Saving restarts the radio for a moment. Nodes, messages and the traffic record are kept.</p>
<form id="cf"><input type="hidden" name="fixedPos" value="1">
<div class="block" style="margin-top:0"><h2>How it repeats</h2><div class="role">
<label><input type="radio" name="role" value="0"><div><b>Client</b><br><span>Repeats a packet unless a neighbour does it first. Right for most places, a home window included.</span></div></label>
<label><input type="radio" name="role" value="1"><div><b>Router, late</b><br><span>Repeats every packet, after the others have had their turn. Good where a pocket of nodes is only reached from here. Uses more airtime.</span></div></label>
<label><input type="radio" name="role" value="2"><div><b>Router</b><br><span>Repeats every packet, before the others. Only for a rooftop or hill with a clear view: from a poor spot it uses up hops that better placed nodes need.</span></div></label></div></div>
<div class="block"><h2>Name</h2><div class="f"><label class="l"><span>Long name</span><input name="long" maxlength="39" required></label><label class="l"><span>Short name, 4 characters</span><input name="short" maxlength="4" required></label></div></div>
<div class="block"><h2>Position</h2><p class="sub" id="sharehint"></p><div class="f"><label class="l"><span>Latitude</span><input name="lat" inputmode="decimal" placeholder="Paste &quot;lat, lon&quot; here"></label><label class="l"><span>Longitude</span><input name="lon" inputmode="decimal"></label><label class="l"><span>Altitude, m</span><input name="alt" type="number" min="-500" max="9000"></label><label class="l"><span>Share on the mesh</span><select name="sharePos"><option value="0">Not shared</option><option value="1" id="approx">Approximate</option><option value="2">Exact</option></select></label></div></div>
<div class="block"><h2>Radio</h2><p class="sub">Region, preset, slot and primary channel have to match the nodes around, or the station hears nobody.</p><div class="f"><label class="l"><span>Mesh radio</span><select name="meshOn"><option value="1">On</option><option value="0">Off</option></select></label><label class="l"><span>Region</span><select name="region"></select></label><label class="l"><span>Preset</span><select name="preset"></select></label><label class="l"><span>Frequency slot, 0 = automatic</span><input name="freqSlot" type="number" min="0" max="255"></label><label class="l"><span>Hop limit of its own packets</span><input name="hopLimit" type="number" min="1" max="7"></label><label class="l"><span>Primary channel, blank = preset name</span><input name="channel" maxlength="11"></label><label class="l"><span>Primary channel key, base64</span><input name="psk" class="mono"></label></div>
<p class="sm mut" id="chl"></p>
<div class="tools"><input id="chu" aria-label="Channel link" placeholder="https://meshtastic.org/e/#..." style="flex:1;min-width:200px;max-width:460px"><button type="button" class="btn alt" id="chi">Import channel link</button></div></div>
<div class="block"><h2>Connections</h2><p class="sub">A new WiFi network is used after a restart. If it's wrong this page is gone, and it can only be put right on the board: WiFi app, push for the hotspot.</p><div class="f"><label class="l"><span>WiFi network</span><input name="ssid" maxlength="32"></label><label class="l"><span>WiFi password, blank = keep</span><input name="pass" type="password" maxlength="63" autocomplete="new-password"></label><label class="l"><span>Bluetooth, for the phone app</span><select name="bluetooth"><option value="0">Off</option><option value="1">On</option></select></label><label class="l"><span>Sound and screen for messages</span><select name="alerts"><option value="0">All messages</option><option value="1">Direct ones only</option><option value="2">Never</option></select></label></div></div>
<div class="save"><button class="btn" id="saveb" disabled>Save</button><button type="button" class="btn alt" id="revert" disabled>Revert</button><span class="mut" id="dirty"></span></div></form></section>

<section id="sys"><h1>System</h1><p class="sub" id="sysup"></p>
<div class="two"><div class="block" style="margin-top:8px"><h2>Board</h2><dl class="kv" id="board"></dl></div><div class="block" style="margin-top:8px"><h2>Radio</h2><dl class="kv" id="radio"></dl></div></div>
<div class="block"><h2>Records</h2><p class="sub">Traffic goes back up to 7 days, one row per 10 minutes. The room sensor (temperature, humidity, pressure) goes back 24 hours.</p><div class="tools"><button class="btn alt" id="tcsv">Download traffic (CSV)</button><a class="btn alt" style="text-decoration:none" href="/api/history.csv" download="station-room.csv">Download room sensor (CSV)</a></div></div>
<div class="block"><h2>Firmware</h2><p class="sub">Build it with <span class="mono">pio run -e station</span>, then choose <span class="mono">.pio/build/station/firmware.bin</span>. The file is checked before anything is written.</p>
<label id="drop"><input type="file" id="bin" accept=".bin" hidden><span id="dropt">Drop firmware.bin here, or click to choose it</span></label><p id="fchk" style="margin:0 0 10px"></p><progress id="upbar" max="100" value="0" hidden></progress><button class="btn" id="up" disabled>Update and restart</button></div>
<div class="block"><h2>Restart</h2><p class="sub">Takes about 15 seconds. Packets that arrive meanwhile aren't repeated.</p><button class="btn alt" id="rst">Restart the station</button></div></section>
</main><div id="toast" role="status" hidden></div>
<script>
const $=s=>document.querySelector(s),$$=s=>[...document.querySelectorAll(s)];
const esc=s=>String(s??'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
let tt;function toast(t){const e=$('#toast');e.textContent=t;e.hidden=false;clearTimeout(tt);tt=setTimeout(()=>e.hidden=true,3500)}
async function j(u,o){const r=await fetch(u,Object.assign({signal:AbortSignal.timeout(9000)},o));if(!r.ok)throw Error(r.status);return r.json()}
const post=(u,d)=>j(u,{method:'POST',body:new URLSearchParams(d)});
const num=n=>n>=1e5?(n/1e3).toFixed(0)+'K':Math.round(n).toLocaleString('en');
const span=s=>s<60?Math.round(s)+' s':s<3600?Math.round(s/60)+' min':s<172800?Math.round(s/3600)+' h':Math.round(s/86400)+' days';
const ago=s=>s==null?'before restart':s<5?'just now':span(s)+' ago';
const size=m=>m>=1e4?Math.round(m/1e3)+' km':m>=1e3?+(m/1e3).toFixed(1)+' km':Math.round(m)+' m';
const clock=(d,day)=>d.toLocaleString([],Object.assign({hour:'2-digit',minute:'2-digit',hour12:false},day?{weekday:'short',day:'numeric',month:'short'}:{}));
const hex=n=>'!'+n.toString(16).padStart(8,'0');
const pct=v=>v<10?v.toFixed(1)+'%':Math.round(v)+'%';
const kv=r=>r.filter(x=>x).map(x=>'<dt>'+x[0]+'</dt><dd>'+x[1]+'</dd>').join('');
const KINDS={1:'Text',3:'Position',4:'Node info',5:'Confirmation',67:'Telemetry',70:'Traceroute',65535:'Encrypted'},kind=p=>KINDS[p]||'Other ('+p+')';
const TYPES=['Text','Position','Node info','Telemetry','Confirmation','Traceroute','Other','Encrypted, no key'];
const FATES={pending:['Waiting to repeat','mut'],relayed:['Repeated','ok'],covered:['Neighbour was first',''],lasthop:['No hops left','mut'],forus:['For this station','ok'],elsewhere:['Meant for another relay','mut'],dropped:['Dropped','bad']};
const ROLES={1:'mute',2:'router',3:'router',4:'repeater',11:'router late',12:'base'};
// Weakest SNR each preset can still decode (its spreading factor)
const LIMIT={LongFast:-17.5,LongMod:-17.5,LongSlow:-20,LongTurbo:-17.5,MediumSlow:-15,MediumFast:-12.5,ShortSlow:-10,ShortFast:-7.5,ShortTurbo:-7.5};

let tab='over',S=null,T=null,rows=[],N=[],P=[],hours=24,paused=false,C=null,lastOk=0,fails=0,busyUp=false;
const at={};  // when each list was last fetched
const byNum=n=>N.find(x=>x.id==hex(n));
const nodeName=x=>x.short||x.id.slice(-4);
function who(n){if(S&&hex(n)==S.id)return'this station';if(n==4294967295)return'everyone';const x=byNum(n);return x&&x.short?x.short:hex(n)}
// A relay is only known by the last byte of its number
function lowName(low,n){if(n){const w=who(n);return{t:w,s:w==hex(n)?'no name yet':hex(n)}}const c=N.filter(x=>parseInt(x.id.slice(-2),16)==low),h=low.toString(16).padStart(2,'0');
 if(c.length==1)return{t:nodeName(c[0]),s:'probably, ID ends in '+h};
 return{t:'…'+h,s:c.length?'one of '+c.length+' nodes whose ID ends in '+h:'ID ends in '+h}}
function sig(snr){const lim=LIMIT[S?.mesh.preset]??-15,m=snr-lim,n=m>15?4:m>9?3:m>4?2:1;
 return'<span class="sig" title="'+Math.max(0,m).toFixed(0)+' dB above the weakest signal this preset can read">'+[4,7,10,13].map((h,i)=>'<i'+(i<n?' class="f"':'')+' style="height:'+h+'px"></i>').join('')+'</span>'+snr.toFixed(1)+' dB'}

// ---- overview ----
const K={t:0,secs:1,rx:2,dupes:3,echoes:4,bad:5,relayed:6,covered:7,dropped:8,own:9,busy:10,air:11,floor:12};
function sum(list){const o={secs:0,rx:0,fresh:0,relayed:0,covered:0,dropped:0,echoes:0,dupes:0,bad:0,own:0,busy:0,air:0};
 for(const r of list){for(const k of['secs','rx','relayed','covered','dropped','echoes','dupes','bad','own'])o[k]+=r[K[k]];o.busy+=r[K.busy]*r[1];o.air+=r[K.air]*r[1]}
 o.fresh=o.rx-o.dupes-o.echoes;o.busy=o.secs?o.busy/o.secs/100:0;o.air=o.secs?o.air/o.secs/100:0;return o}
const ICON={bad:'<svg viewBox="0 0 18 18" aria-label="Problem"><circle cx="9" cy="9" r="8" fill="var(--badd)"/><path d="M6 6l6 6M12 6l-6 6" stroke="#fff" stroke-width="2"/></svg>',warn:'<svg viewBox="0 0 18 18" aria-label="Warning"><path d="M9 1.5l8 14.5H1z" fill="var(--warnd)"/><path d="M9 7v4.5M9 13v1.5" stroke="#191919" stroke-width="1.8"/></svg>',info:'<svg viewBox="0 0 18 18" aria-label="Note"><circle cx="9" cy="9" r="8" fill="none" stroke="var(--mut)" stroke-width="1.5"/><path d="M9 8v5M9 5v1.6" stroke="var(--mut)" stroke-width="1.8"/></svg>'};
function problems(){const m=S.mesh,o=[],add=(l,t,d)=>o.push([l,t,d]),day=sum(rows.filter(r=>r[0]>Date.now()/1000-86400));
 if({crash:1,watchdog:1}[T.reset]&&S.uptime<86400)add('warn','The firmware crashed '+span(S.uptime)+' ago','It restarted by itself and is running again. If this repeats, the serial log over USB shows the cause.');
 if(T.reset=='brownout')add('warn','The supply voltage dropped','That caused the last restart, '+span(S.uptime)+' ago. Try another USB charger or a shorter cable.');
 if(m.chUtil>25)add('warn','The channel is crowded: '+pct(m.chUtil)+' busy in the last hour','Above 25% Meshtastic nodes start holding back their own packets.'+(T.role?' Setting this station to Client would free some airtime.':''));
 if(S.uptime>21600&&m.tx>50&&!m.echoes&&!m.toUs)add('bad','No sign that anyone hears this station','It sent '+num(m.tx)+' packets and none came back repeated or answered. Check the antenna and its connector.');
 if(day.fresh>50&&day.dropped>day.fresh*.02)add('warn',num(day.dropped)+' packets dropped in 24 hours','They arrived faster than they could be repeated.');
 if(!T.radio.tcxo&&m.freq)add('warn','The radio runs without its precise clock','Reception may be poor. Unplug the board for a few seconds.');
 if(T.rssi&&T.rssi<-80)add('warn','WiFi is weak here ('+T.rssi+' dBm)','This page may drop out. Repeating isn\'t affected.');
 if(T.heapMin&&T.heapMin<25000)add('warn','Memory ran low','Down to '+num(T.heapMin/1024)+' KB at some point. A restart clears it.');
 if(!S.clock.ok)add('info','The clock isn\'t set','It comes from the internet or a nearby GPS node. Traffic is recorded from then on.');
 if(!S.pos.have)add('info','No position set','Distances and the reach plot need it. Settings, Position.');
 const rank={bad:0,warn:1,info:2};return o.sort((a,b)=>rank[a[0]]-rank[b[0]])}
function verdict(){const m=S.mesh,h=sum(rows.filter(r=>r[0]>Date.now()/1000-3900)),q=T.quiet;
 const last=q==null?'':' Last packet '+ago(q)+'.';
 if(m.status!='Listening'&&m.status!='Sending')return['bad','Not repeating: '+({'Off':'the radio is off','Choose a region':'no region is set','Radio error':'the radio failed to start'}[m.status]||m.status),m.status=='Radio error'?'Restart the station. If it stays like this, the radio module isn\'t answering.':'Change it in Settings, Radio.'];
 if(q==null)return S.uptime<900?['ok','Just started, listening','Nothing heard yet.']:['warn','Nothing heard since the restart','That was '+span(S.uptime)+' ago. Check the antenna, and that region, preset and slot match the nodes around.'];
 if(q>1800)return['warn','Nothing heard for '+span(q),'Either the mesh around is quiet, or the antenna came loose.'];
 if(h.secs<600)return['ok','Repeating normally','Collecting the first figures.'+last];
 const w=h.secs>=3300?'In the last hour':'In the last '+span(h.secs);
 return['ok','Repeating normally',w+' it heard '+num(h.fresh)+' new packets, repeated '+num(h.relayed)+' and left '+num(h.covered)+' to neighbours who were faster.'+last]}
let level='ok';
function drawOver(){const v=verdict(),p=problems();level=v[0]=='ok'&&p.some(x=>x[0]=='bad')?'bad':v[0]=='ok'&&p.some(x=>x[0]=='warn')?'warn':v[0];
 $('#vt').textContent=v[0]=='ok'&&level=='bad'?'Repeating, but maybe not heard':v[0]=='ok'&&level=='warn'?'Repeating, with '+(p.filter(x=>x[0]=='warn').length>1?'some things':'one thing')+' to look at':v[1];$('#vs').textContent=v[2];
 $('#todo').innerHTML=p.map(x=>'<li>'+ICON[x[0]]+'<div><b>'+esc(x[1])+'</b><p>'+esc(x[2])+'</p></div></li>').join('');
 drawFigs();drawLinks();drawTypes()}
function shown(){const from=Date.now()/1000-hours*3600;return rows.filter(r=>r[0]>=from)}
function drawFigs(){const r=shown(),o=sum(r),share=o.fresh?o.relayed/o.fresh*100:0;
 $('#since').textContent=!r.length?(S.clock.ok?'Recording starts now.':'Recording starts once the clock is set.'):r[0][0]>Date.now()/1000-hours*3600+1800?'Recorded since '+clock(new Date(r[0][0]*1000),true)+'.':'';
 $('#figs').innerHTML=[[num(o.fresh),'new packets heard'],[num(o.relayed)+(o.fresh?' <small class="mut" style="font-size:15px;font-weight:400">'+Math.min(100,Math.round(share))+'%</small>':''),'repeated'],[num(o.covered),'left to a neighbour'],[num(o.echoes),'times others repeated ours'],[pct(o.busy),'channel busy'],[pct(o.air),'spent sending']].map(f=>'<div><b>'+f[0]+'</b><span>'+f[1]+'</span></div>').join('')}
function drawLinks(){const l=T.links.slice().sort((a,b)=>b.heard-a.heard),tot=l.reduce((a,x)=>a+x.heard,0);
 $('#links').innerHTML=l.length?'<thead><tr><th>Node</th><th>Signal</th><th class="num">Packets</th><th>Hears us</th><th class="wide">Last</th></tr></thead><tbody>'+l.map(x=>{const n=lowName(x.low,x.num);return'<tr><td><b>'+esc(n.t)+'</b><div class="mut">'+esc(n.s)+'</div></td><td class="nw">'+sig(x.snr)+'<div class="mut">'+x.rssi+' dBm</div></td><td class="num">'+num(x.heard)+'<div class="mut">'+Math.round(x.heard/tot*100)+'%</div></td><td>'+(x.echoes?'<span class="ok">Yes</span><div class="mut">'+num(x.echoes)+' repeats</div>':'<span class="mut">Not seen yet</span>')+'</td><td class="nw wide">'+ago(x.ago)+'</td></tr>'}).join('')+'</tbody>':'<tbody><tr><td class="empty">None heard yet.</td></tr></tbody>'}
function drawTypes(){const l=T.types.map((t,i)=>[TYPES[i],t[0],t[1]]).filter(t=>t[1]||t[2]).sort((a,b)=>b[1]-a[1]),mx=Math.max(1,...l.map(t=>t[1]));
 $('#types').innerHTML=l.length?'<thead><tr><th>Kind</th><th class="num">Heard</th><th class="num">Sent by us</th></tr></thead><tbody>'+l.map(t=>'<tr><td>'+t[0]+'<div class="bar" style="margin-top:5px;width:'+t[1]/mx*100+'%"></div></td><td class="num">'+num(t[1])+'</td><td class="num">'+num(t[2])+'</td></tr>').join('')+'</tbody>':'<tbody><tr><td class="empty">None yet.</td></tr></tbody>'}

// Two panels on one time axis: packets by outcome, and how busy the channel was
let bins=[],pick=-1;
function makeBins(){const w=hours==24?1800:10800,tz=new Date().getTimezoneOffset()*60,end=Math.floor((Date.now()/1000-tz)/w)*w+tz,n=hours*3600/w,b=[];
 for(let i=n-1;i>=0;i--)b.push({t:end-i*w,w,r:[]});
 for(const r of rows){const i=Math.floor((r[0]-b[0].t)/w);if(i>=0&&i<n)b[i].r.push(r)}
 return b.map(x=>Object.assign(x,x.r.length?sum(x.r):null,{rest:0},x.r.length?(o=>({rest:Math.max(0,o.fresh-o.relayed-o.covered)}))(sum(x.r)):null))}
function nice(m){const p=10**Math.floor(Math.log10(m||1));for(const k of[1,1.5,2,3,4,5,6,8,10])if(k*p>=m)return k*p}
function drawPlot(){const box=$('#plot'),W=Math.max(280,box.clientWidth),L=40,R=8,H1=170,G=40,H2=70,top=8,H=top+H1+G+H2+26;bins=makeBins();
 const n=bins.length,bw=(W-L-R)/n,x=i=>L+i*bw,mx=nice(Math.max(8,...bins.map(b=>(b.relayed||0)+(b.covered||0)+b.rest))),my=nice(Math.max(5,...bins.map(b=>b.busy||0)));
 const y=v=>top+H1-v/mx*H1,y2t=top+H1+G,y2=v=>y2t+H2-v/my*H2;let s='';
 for(const v of[0,mx/2,mx])s+='<line x1="'+L+'" x2="'+(W-R)+'" y1="'+y(v)+'" y2="'+y(v)+'" stroke="var(--'+(v?'line':'axis')+')"/><text x="'+(L-7)+'" y="'+(y(v)+4)+'" text-anchor="end">'+num(v)+'</text>';
 for(const v of[0,my])s+='<line x1="'+L+'" x2="'+(W-R)+'" y1="'+y2(v)+'" y2="'+y2(v)+'" stroke="var(--'+(v?'line':'axis')+')"/><text x="'+(L-7)+'" y="'+(y2(v)+4)+'" text-anchor="end">'+v+'%</text>';
 s+='<text x="'+L+'" y="'+(y2t-9)+'">Channel busy'+(my<=25?', crowded above 25%':'')+'</text>';
 if(my>25)s+='<line x1="'+L+'" x2="'+(W-R)+'" y1="'+y2(25)+'" y2="'+y2(25)+'" stroke="var(--mut)" stroke-width="1.5" stroke-dasharray="6 4"/><text x="'+(W-R)+'" y="'+(y2(25)-4)+'" text-anchor="end">crowded, 25%</text>';
 const gap=bw>5?2:1,cw=Math.min(24,bw-gap);let line='',pen=false;
 bins.forEach((b,i)=>{const cx=x(i)+(bw-cw)/2;let base=0;const parts=[['--s1',b.relayed||0],['--s2',b.covered||0],['--s3',b.rest]].filter(p=>p[1]);
  parts.forEach((p,k)=>{const y1=y(base+p[1]),h=Math.max(1,y(base)-y1-(k?2:0)),r=k==parts.length-1?Math.min(4,h,cw/2):0;base+=p[1];
   s+='<path d="M'+cx+' '+(y1+h)+'v'+-(h-r)+'q0 '+-r+' '+r+' '+-r+'h'+(cw-2*r)+'q'+r+' 0 '+r+' '+r+'v'+(h-r)+'z" fill="var('+p[0]+')"/>'});
  if(b.secs){line+=(pen?'L':'M')+(x(i)+bw/2).toFixed(1)+' '+y2(b.busy).toFixed(1);pen=true}else pen=false;
  const d=new Date(b.t*1000),hh=d.getHours(),every=hours==24?(W<560?6:3):24;if(hh%every==0&&d.getMinutes()==0&&x(i)<W-34&&(hours==24||W>=560||d.getDate()%2))s+='<text x="'+x(i)+'" y="'+(H-6)+'">'+(hours==24?clock(d):d.toLocaleDateString([],{weekday:'short',day:'numeric'}))+'</text>'});
 s+='<path d="'+line+'" fill="none" stroke="var(--s1)" stroke-width="2" stroke-linejoin="round" stroke-linecap="round"/><line id="cross" y1="'+top+'" y2="'+(y2t+H2)+'" stroke="var(--mut)" visibility="hidden"/>';
 const have=bins.some(b=>b.secs);
 box.innerHTML='<svg viewBox="0 0 '+W+' '+H+'" height="'+H+'" tabindex="0" role="img" aria-label="Packets heard over time by outcome, and how busy the channel was. Arrow keys step through; the same figures are in the table below.">'+s+(have?'':'<text x="'+(L+(W-L)/2)+'" y="'+(top+H1/2)+'" text-anchor="middle">No traffic recorded yet</text>')+'</svg><div class="tip" hidden></div>';
 const svg=box.firstChild,tip=box.lastChild,show=i=>{pick=i;const b=bins[i],c=svg.querySelector('#cross');if(!b){tip.hidden=true;c.setAttribute('visibility','hidden');return}
  const X=x(i)+bw/2;c.setAttribute('x1',X);c.setAttribute('x2',X);c.setAttribute('visibility','visible');
  const a=new Date(b.t*1000),row=(k,v,t)=>'<div>'+(k?'<i style="background:var('+k+')"></i>':'')+'<b>'+v+'</b> <span class="mut">'+t+'</span></div>';
  tip.innerHTML='<div class="mut">'+clock(a,hours>24)+' to '+clock(new Date((b.t+b.w)*1000))+'</div>'+(b.secs?row('--s1',num(b.relayed),'repeated')+row('--s2',num(b.covered),'neighbour first')+row('--s3',num(b.rest),'not for repeating')+row('',pct(b.busy),'channel busy'):'No record: off, or before recording began');
  tip.hidden=false;tip.style.top='8px';tip.style.left=Math.max(0,Math.min(box.clientWidth-tip.offsetWidth,X*box.clientWidth/W+(X>W/2?-tip.offsetWidth-12:12)))+'px'};
 svg.onpointermove=e=>{const r=svg.getBoundingClientRect(),i=Math.floor(((e.clientX-r.left)*W/r.width-L)/bw);show(i>=0&&i<n?i:-1)};svg.onpointerleave=()=>show(-1);svg.onblur=()=>show(-1);
 svg.onkeydown=e=>{const d={ArrowLeft:-1,ArrowRight:1}[e.key];if(d){e.preventDefault();show(pick<0?n-1:Math.max(0,Math.min(n-1,pick+d)))}else if(e.key=='Escape')show(-1)};
 $('#ptab').innerHTML='<thead><tr><th>From</th><th class="num">New</th><th class="num">Repeated</th><th class="num">Neighbour first</th><th class="num">Not for repeating</th><th class="num">Channel busy</th></tr></thead><tbody>'+bins.filter(b=>b.secs).reverse().map(b=>'<tr><td class="nw">'+clock(new Date(b.t*1000),true)+'</td><td class="num">'+num(b.fresh)+'</td><td class="num">'+num(b.relayed)+'</td><td class="num">'+num(b.covered)+'</td><td class="num">'+num(b.rest)+'</td><td class="num">'+pct(b.busy)+'</td></tr>').join('')+'</tbody>'}
$$('#range button').forEach(b=>b.onclick=()=>{hours=+b.dataset.h;$$('#range button').forEach(x=>x.classList.toggle('on',x==b));if(S&&T){drawFigs();drawPlot()}});
let rz;addEventListener('resize',()=>{clearTimeout(rz);rz=setTimeout(()=>{if(tab=='over'&&S)drawPlot();if(tab=='nodes'&&S)drawReach()},150)});

// ---- packets ----
function drawPkts(){const f=$('#pfate').value,k=$('#ptype').value,seen=[...new Set(P.map(p=>kind(p.port)))].sort();
 const sel=$('#ptype');if(seen.join()!=sel.dataset.s){sel.dataset.s=seen.join();sel.innerHTML='<option value="">All kinds</option>'+[...new Set(k?[k,...seen]:seen)].map(x=>'<option>'+esc(x)+'</option>').join('');sel.value=k}
 const l=P.filter(p=>(!f||p.fate==f)&&(!k||kind(p.port)==k));
 $('#pl').innerHTML=l.length?l.map(p=>{const v=p.via?lowName(p.via,p.hops==0?p.from:0):null,o=FATES[p.fate]||[p.fate,''],ch=p.ch>0&&S?.mesh.channels[p.ch];
  return'<tr><td class="nw">'+ago(p.ago)+'</td><td><b>'+esc(who(p.from))+'</b>'+(p.mqtt?'<span class="badge">internet</span>':'')+'<div class="narrow mut">to '+esc(who(p.to))+'</div></td><td class="wide">'+esc(who(p.to))+'</td><td>'+kind(p.port)+(ch?'<div class="mut">'+esc(ch)+'</div>':'')+'</td><td class="wide nw">'+(p.hops<0?'?':p.hops==0?'direct':p.hops)+'<div class="mut">'+p.left+' left</div></td><td class="wide" title="'+esc(v?.s||'')+'">'+(v?esc(v.t):'<span class="mut">not stated</span>')+'</td><td class="wide nw">'+sig(p.snr)+'</td><td><span class="'+o[1]+'">'+o[0]+'</span>'+(p.copies>1?'<div class="mut">heard '+p.copies+' times</div>':'')+'</td></tr>'}).join(''):'<tr><td colspan="8" class="empty">'+(P.length?'None of the last '+P.length+' packets match.':'No packets heard since the restart.')+'</td></tr>'}
$('#pfate').onchange=$('#ptype').onchange=drawPkts;
$('#pause').onclick=()=>{paused=!paused;$('#pause').textContent=paused?'Resume':'Pause';if(!paused)tick(true)};

// ---- nodes ----
const rad=Math.PI/180;
function dist(a,b,c,d){const x=Math.sin((c-a)*rad/2)**2+Math.cos(a*rad)*Math.cos(c*rad)*Math.sin((d-b)*rad/2)**2;return 12742000*Math.asin(Math.sqrt(x))}
function bearing(a,b,c,d){const y=Math.sin((d-b)*rad)*Math.cos(c*rad),x=Math.cos(a*rad)*Math.sin(c*rad)-Math.sin(a*rad)*Math.cos(c*rad)*Math.cos((d-b)*rad);return Math.atan2(y,x)}
function place(){const p=S.pos;for(const x of N){const ok=p.have&&x.lat!=null&&(x.lat||x.lon);x.d=ok?dist(p.lat,p.lng,x.lat,x.lon):null;x.b=ok?bearing(p.lat,p.lng,x.lat,x.lon):null}}
function drawNodes(){place();const q=$('#q').value.trim().toLowerCase(),k=$('#sort').value,big=1e12,hour=N.filter(x=>x.ago!=null&&x.ago<3600).length;
 $('#nsum').textContent=N.length?num(hour)+' heard in the last hour, '+num(N.length)+' remembered'+(T&&N.length>=T.nodeCap?' (the most it can keep; the oldest make room).':'.'):'None heard yet.';
 const n=N.filter(x=>!q||(x.short+' '+x.long+' '+x.id).toLowerCase().includes(q));
 n.sort({heard:(a,b)=>(a.ago??big)-(b.ago??big),pkts:(a,b)=>b.pkts-a.pkts,hops:(a,b)=>(a.hops<0?99:a.hops)-(b.hops<0?99:b.hops)||(a.ago??big)-(b.ago??big),dist:(a,b)=>(a.d??big)-(b.d??big),name:(a,b)=>(a.short||'~').localeCompare(b.short||'~')}[k]);
 $('#nl').innerHTML=n.length?n.map(x=>'<tr><td><b>'+esc(x.short||'No name yet')+'</b>'+(ROLES[x.role]?'<span class="badge">'+ROLES[x.role]+'</span>':'')+'<div class="mut">'+(x.long?esc(x.long)+' · ':'')+'<span class="mono">'+esc(x.id)+'</span></div></td><td class="nw">'+ago(x.ago)+'</td><td class="nw">'+(x.hops<0?'?':x.hops==0?'direct':x.hops)+'</td><td class="num">'+num(x.pkts)+'</td><td class="wide">'+(x.hops==0?sig(x.snr):x.via?esc(lowName(x.via).t):'<span class="mut">–</span>')+'</td><td class="wide nw">'+(x.battery?(x.battery>100?'plugged in':x.battery+'%'):'<span class="mut">–</span>')+'</td><td class="nw">'+(x.d!=null?size(x.d):'<span class="mut">–</span>')+'</td></tr>').join(''):'<tr><td colspan="7" class="empty">'+(N.length?'No node matches the search.':'None heard yet.')+'</td></tr>';
 drawReach()}
$('#q').oninput=$('#sort').onchange=drawNodes;
function drawReach(){const box=$('#rplot'),l=N.filter(x=>x.d!=null);$('#reach').hidden=!l.length;if(!l.length||!box.clientWidth)return;
 const W=box.clientWidth,c=W/2,R=c-16,far=Math.max(...l.map(x=>x.d)),near=300,rings=[1e3,3e3,1e4,3e4,1e5,3e5,1e6,3e6,2e7].filter((v,i,a)=>!i||a[i-1]<far),max=rings[rings.length-1],r=d=>R*Math.log(1+d/near)/Math.log(1+max/near);
 let s='';for(const v of rings)s+='<circle cx="'+c+'" cy="'+c+'" r="'+r(v)+'" fill="none" stroke="var(--line)"/>';
 const pts=l.map(x=>({x,px:c+r(x.d)*Math.sin(x.b),py:c-r(x.d)*Math.cos(x.b)})).sort((a,b)=>b.x.hops-a.x.hops);
 for(const p of pts)s+='<circle cx="'+p.px.toFixed(1)+'" cy="'+p.py.toFixed(1)+'" r="5" fill="var(--h'+(p.x.hops<0||p.x.hops>3?3:p.x.hops>1?2:1)+')" stroke="var(--bg)" stroke-width="2"/>';
 for(const v of rings)s+='<text x="'+c+'" y="'+(c+r(v)-4)+'" text-anchor="middle" style="paint-order:stroke;stroke:var(--bg);stroke-width:4px">'+size(v)+'</text>';
 s+='<path d="M'+c+' '+(c-6)+'l6 11h-12z" fill="var(--fg)" stroke="var(--bg)" stroke-width="2"/><circle id="rsel" r="9" fill="none" stroke="var(--fg)" stroke-width="2" visibility="hidden"/>';
 box.innerHTML='<svg viewBox="0 0 '+W+' '+W+'" height="'+W+'" role="img" aria-label="'+l.length+' nodes around the station, the farthest '+size(far)+' away. The list below has every distance.">'+s+'</svg><div class="tip" hidden></div>';
 const svg=box.firstChild,tip=box.lastChild,sel=svg.querySelector('#rsel');
 svg.onpointermove=e=>{const b=svg.getBoundingClientRect(),X=e.clientX-b.left,Y=e.clientY-b.top;let best=null,bd=24;for(const p of pts){const d=Math.hypot(p.px-X,p.py-Y);if(d<bd){bd=d;best=p}}
  if(!best){tip.hidden=true;sel.setAttribute('visibility','hidden');return}
  sel.setAttribute('cx',best.px);sel.setAttribute('cy',best.py);sel.setAttribute('visibility','visible');const x=best.x;
  tip.innerHTML='<b>'+size(x.d)+'</b> <span class="mut">'+(x.hops<0?'hops unknown':x.hops==0?'direct':x.hops+' hop'+(x.hops>1?'s':''))+'</span><div>'+esc(x.long||x.short||x.id)+'</div><div class="mut">'+ago(x.ago)+'</div>';tip.hidden=false;
  tip.style.left=Math.max(0,Math.min(W-tip.offsetWidth,best.px+(best.px>c?-tip.offsetWidth-14:14)))+'px';tip.style.top=Math.max(0,best.py-20)+'px'};
 svg.onpointerleave=()=>{tip.hidden=true;sel.setAttribute('visibility','hidden')}}

// ---- messages ----
function fillTo(){const to=$('#to'),cur=to.value;to.innerHTML=S.mesh.channels.map((c,i)=>'<option value="#'+i+'">Everyone on '+esc(c)+'</option>').join('')+N.filter(x=>x.short).sort((a,b)=>a.short.localeCompare(b.short)).map(x=>'<option value="'+x.id+'">'+esc(x.short+', '+x.long)+'</option>').join('');to.value=cur||'#0';if(!to.value)to.value='#0'}
const DELIV={queued:['waiting to send','mut'],sent:['sent','mut'],relayed:['repeated by a neighbour','ok'],delivered:['delivered','ok'],failed:['not delivered','bad']};
async function msgs(){const m=await j('/api/messages');$('#unread').hidden=true;S.mesh.unread=0;
 $('#ml').innerHTML=m.length?m.map(x=>{const dm=x.toName!='All',d=DELIV[x.status];
  return'<div class="msg"><b>'+(x.mine?'This station':esc(x.fromName))+'</b> <span class="mut sm">'+(dm?'to '+esc(x.toName=='You'?'this station':x.toName):'on '+esc(x.channel))+(x.time?' · '+clock(new Date(x.time*1000),true):'')+(x.mine&&d?' · <span class="'+d[1]+'">'+d[0]+'</span>':x.hops>0?' · '+x.hops+' hop'+(x.hops>1?'s':''):x.hops==0?' · direct':'')+'</span><p>'+esc(x.text)+'</p></div>'}).join(''):'<p class="empty">No messages yet.</p>'}
function count(){const n=new TextEncoder().encode($('#text').value).length;$('#cnt').textContent=n>150?n+' of 200 bytes'+(n>200?', the end will be cut off':''):'';}
$('#text').oninput=count;
$('#send').onclick=async()=>{const t=$('#text').value.trim();if(!t)return;$('#send').disabled=true;try{const r=await post('/api/send',{text:t,to:$('#to').value});if(r.ok){$('#text').value='';count();await msgs()}else toast(r.error||'Not sent')}catch(e){toast('Not sent: the station didn\'t answer')}$('#send').disabled=false};
$('#text').onkeydown=e=>{if(e.key=='Enter'&&!e.isComposing)$('#send').click()};

// ---- settings ----
const cf=$('#cf'),FIELDS=['long','short','channel','psk','region','preset','ssid','sharePos','alerts','freqSlot','hopLimit','alt','role'];
const cell=b=>size(23300/2**(b-10)*1);
function dirty(on){$('#saveb').disabled=$('#revert').disabled=!on;$('#dirty').textContent=on?'Unsaved changes':''}
function hint(){const v=cf.sharePos.value;$('#sharehint').textContent=v==0?'Nobody sees where this station is, and it won\'t appear on mesh maps.':v==1?'Others and the public maps see the middle of an area about '+cell(C.approxBits)+' across.':'Other nodes see the exact spot, and public maps may show it (meshmap.pro rounds it to about 3 km). For a station at home, that is your address.'}
async function loadCfg(){const c=C=await j('/api/config');for(const k of['region','preset'])cf[k].innerHTML=c[k+'s'].map((r,i)=>'<option value="'+i+'">'+esc(r)+'</option>').join('');
 for(const k of FIELDS)cf[k].value=c[k];cf.meshOn.value=c.meshOn?1:0;cf.bluetooth.value=c.bluetooth?1:0;cf.pass.value='';const set=c.lat||c.lon;cf.lat.value=set?c.lat:'';cf.lon.value=set?c.lon:'';
 $('#approx').textContent='Approximate, about '+cell(c.approxBits);$('#chl').textContent='Channels: '+c.channels.map((x,i)=>i?x:x+' (primary)').join(', ')+'. A channel link replaces them all.';dirty(false);hint()}
cf.oninput=e=>{if(e.target.name=='lat'){const m=e.target.value.split(/[,\s]+/).filter(x=>x);if(m.length==2){cf.lat.value=m[0];cf.lon.value=m[1]}}if(e.target.name){dirty(true);hint()}};
$('#revert').onclick=()=>loadCfg().catch(()=>toast('The station didn\'t answer'));
cf.onsubmit=async e=>{e.preventDefault();const la=cf.lat.value.trim(),lo=cf.lon.value.trim();
 if((la||lo)&&!(isFinite(la)&&isFinite(lo)&&la&&lo&&Math.abs(la)<=90&&Math.abs(lo)<=180)){toast('Latitude has to be -90 to 90 and longitude -180 to 180');cf.lat.focus();return}
 const w=[],ch=k=>String(cf[k].value)!=String(C[k]);
 if(cf.meshOn.value=='0'&&C.meshOn)w.push('The radio goes off: the station stops repeating.');
 if(['region','preset','freqSlot','channel','psk'].some(ch))w.push('The radio settings change: it only hears nodes that use the same ones.');
 if(ch('ssid')||cf.pass.value)w.push('The WiFi changes: if the name or password is wrong, this page is gone after the next restart.');
 if(cf.role.value=='2'&&C.role!=2)w.push('Router repeats ahead of everyone else. In a poor spot that makes the mesh around it worse.');
 if(w.length&&!confirm(w.join('\n\n')+'\n\nSave?'))return;
 $('#saveb').disabled=true;try{const r=await post('/api/config',new FormData(cf));if(r.ok){toast('Saved');await loadCfg();tick(true)}else{toast(r.error||'Not saved');dirty(true)}}catch(x){toast('No answer. Check whether it was saved.');dirty(true)}};
$('#chi').onclick=async()=>{const u=$('#chu').value.trim();if(!u)return;if(!confirm('This replaces all channels, and the radio settings if the link carries them.\n\nImport?'))return;try{const r=await post('/api/channels',{url:u});toast(r.ok?'Channels imported':r.error||'Not imported');if(r.ok){$('#chu').value='';await loadCfg();tick(true)}}catch(e){toast('The station didn\'t answer')}};

// ---- system ----
function drawSys(){const up=new Date(Date.now()-S.uptime*1000),e=S.env,r=T.radio;
 $('#sysup').textContent='Running for '+span(S.uptime)+', since '+clock(up,true)+'.';
 const why={power:'power came on',restart:'restarted on request or by an update',crash:'the firmware crashed',watchdog:'the firmware hung',brownout:'the supply voltage dropped',other:'unknown'}[T.reset];
 $('#board').innerHTML=kv([['Last start',why],['Firmware','station, built '+esc(T.built)],['Address',esc(S.wifi.ip)+' or <a href="http://meshthingy.local">meshthingy.local</a>'],['WiFi',esc(S.wifi.ssid)+(T.rssi?', '+T.rssi+' dBm'+(T.rssi>-67?' (good)':T.rssi>-80?' (fair)':' (weak)'):'')],['Clock',S.clock.ok?(S.clock.mesh?'from the mesh':'from the internet'):'<span class="warn">not set</span>'],['Supply',S.battery.vsys.toFixed(2)+' V, USB'],['Free memory',num(T.heap/1024)+' KB, lowest '+num(T.heapMin/1024)+' KB'],['Chip',T.chip+' °C'],e?['Room',e.t.toFixed(1)+' °C, '+e.rh.toFixed(0)+'% humidity, '+e.p.toFixed(0)+' hPa']:null,['Bluetooth',S.ble.on?'on, PIN <span class="mono">'+S.ble.pin+'</span>':'off']]);
 const m=S.mesh;$('#radio').innerHTML=kv([['State',esc(m.status)],['Role',['Client','Router, late','Router'][T.role]],['Tuned to',m.freq?m.freq.toFixed(3)+' MHz, '+esc(m.region+' '+m.preset)+(m.slot?', slot '+m.slot:''):'–'],['Power',m.power+' dBm'],['Quietest level',r.floor<0?r.floor+' dBm':'–'],['Received',num(r.rx)+', of which '+num(r.dupes)+' repeats'],['Damaged',num(r.crc)+(r.rx?' ('+pct(r.crc/(r.rx+r.crc)*100)+')':'')],['Sent',num(m.tx)+', of which '+num(m.tx-m.relayed)+' its own'],['Send queue',T.queue+' of '+T.slots],['Public maps',m.mqtt?'gateways may upload its packets':'gateways are asked not to upload']])}
$('#tcsv').onclick=async()=>{try{const d=await j('/api/traffic?h=168');if(!d.length)return toast('Nothing recorded yet');
 const csv='unix,utc,seconds,received,repeats,echoes_of_ours,damaged,relayed,neighbour_first,dropped,own_sent,channel_busy_pct,sending_pct,quietest_dbm\n'+d.map(r=>[r[0],new Date(r[0]*1000).toISOString().slice(0,16).replace('T',' '),...r.slice(1,10),r[10]/100,r[11]/100,r[12]||''].join()).join('\n')+'\n';
 const a=document.createElement('a');a.href=URL.createObjectURL(new Blob([csv],{type:'text/csv'}));a.download='station-traffic.csv';a.click();setTimeout(()=>URL.revokeObjectURL(a.href),5000)}catch(e){toast('The station didn\'t answer')}};
// Waits for the station to come back (its uptime starts over)
async function comeBack(done){const before=T?.built;for(let i=0;i<40;i++){await new Promise(r=>setTimeout(r,2500));try{const s=await j('/api/status',{signal:AbortSignal.timeout(2500)});if(s.uptime<100){const t=await j('/api/station');busyUp=false;fails=0;done(t.built!=before,t.built);tick(true);return}}catch(e){}}
 busyUp=false;done(null)}
$('#rst').onclick=async()=>{if(!confirm('Restart the station now?'))return;busyUp=true;$('#rst').disabled=true;$('#rst').textContent='Restarting…';try{await post('/api/restart',{})}catch(e){}
 comeBack(ok=>{$('#rst').disabled=false;$('#rst').textContent='Restart the station';toast(ok==null?'It hasn\'t come back after 2 minutes':'Restarted')})};
let file=null;
async function choose(f){file=null;$('#up').disabled=true;const say=(c,t)=>{const e=$('#fchk');e.className=c;e.textContent=t};if(!f)return;$('#dropt').textContent=f.name+', '+num(f.size/1024)+' KB';
 if(f.size>5*1024*1024)return say('bad','Too big for the update slot (5 MB). This isn\'t the firmware.bin.');
 const b=new Uint8Array(await f.arrayBuffer()),txt=new TextDecoder('latin1').decode(b),tag='MESHTHINGY-'+'BUILD:';
 if(b[0]!=0xE9)return say('bad','This isn\'t ESP32 firmware.');
 if(txt.includes(tag+'handheld'))return say('bad','This is the handheld build. It would turn the station into a handheld and could take it off WiFi. Use the one in .pio/build/station.');
 if(!txt.includes(tag+'station'))return say('bad','This isn\'t a station build from this version on, so it can\'t be checked. Flash it over USB if you mean to go back.');
 file=f;$('#up').disabled=false;say('ok','Station build, ready.')}
$('#bin').onchange=e=>choose(e.target.files[0]);
const dz=$('#drop');['dragover','dragenter'].forEach(v=>dz.addEventListener(v,e=>{e.preventDefault();dz.classList.add('over')}));['dragleave','drop'].forEach(v=>dz.addEventListener(v,()=>dz.classList.remove('over')));dz.addEventListener('drop',e=>{e.preventDefault();choose(e.dataTransfer.files[0])});
$('#up').onclick=()=>{if(!file)return;const x=new XMLHttpRequest(),d=new FormData(),bar=$('#upbar'),say=(c,t)=>{$('#fchk').className=c;$('#fchk').textContent=t};d.append('firmware',file);bar.hidden=false;$('#up').disabled=true;busyUp=true;
 x.upload.onprogress=e=>{bar.value=e.loaded/e.total*100;say('','Writing, '+Math.round(bar.value)+'%. Keep the station plugged in.')};
 x.onload=()=>{if(x.status!=200){busyUp=false;$('#up').disabled=false;return say('bad','Not updated: '+x.responseText+'. The old firmware is still running.')}say('','Written. Restarting…');comeBack((n,b)=>{bar.hidden=true;say(n==null?'bad':'ok',n==null?'It hasn\'t come back after 2 minutes. Check the board.':'Updated. Now running the build from '+b+'.')})};
 x.onerror=()=>{busyUp=false;$('#up').disabled=false;say('bad','The connection broke. The old firmware is still running.')};x.open('POST','/update');x.send(d)};

// ---- polling: one request at a time, the board serves them between packets ----
const old=(k,ms)=>Date.now()-(at[k]||0)>ms;
async function get(k,u,ms){if(!old(k,ms))return null;const d=await j(u);at[k]=Date.now();return d}
function drawRail(){const m=S.mesh,off=fails>1;$('#name').textContent=S.name;$('#nid').textContent=S.id;$('#mapl').hidden=m.region!='TW'||!m.mqtt;$('#mapl').href='https://meshmap.pro/node/'+parseInt(S.id.slice(1),16);document.title=S.name;
 $('#ldot').className='dot '+(off?'bad':level);$('#ltext').textContent=off?'Not answering':m.freq?m.freq.toFixed(3)+' MHz, up '+span(S.uptime):m.status;$('#unread').hidden=!m.unread;$('#unread').textContent=m.unread}
let running=false,again=false;
async function tick(force){if(running){again=again||force;return}if(busyUp||(document.hidden&&!force))return;running=true;if(force)for(const k in at)if(k!='traffic')at[k]=0;
 try{const s=await get('status','/api/status',4000);if(s)S=s;const t=await get('station','/api/station',4000);if(t)T=t;
  let d;if(tab=='over'||!rows.length){if(d=await get('traffic','/api/traffic?h=168',60000)){rows=d;if(tab=='over')drawPlot()}}
  const now=tab;if(now!='cfg'&&now!='sys'&&(d=await get('nodes','/api/nodes',now=='nodes'?10000:60000)))N=d;
  if(now=='pkts'&&!paused&&(d=await get('pkts','/api/packets',3000)))P=d;
  if(now=='msgs'&&old('msgs',5000)){fillTo();await msgs();at.msgs=Date.now()}
  if(now=='cfg'&&!C)await loadCfg();
  drawOver();if(tab=='pkts')drawPkts();if(tab=='nodes'&&d!==null)drawNodes();if(tab=='sys')drawSys();
  lastOk=Date.now();fails=0;$('#lost').hidden=true;$('#main').classList.remove('stale')
 }catch(e){fails++;if(!(e instanceof TypeError)&&e.name!='TimeoutError'&&!/^\d+$/.test(e.message))console.error(e);
  if(fails>1){$('#lost').textContent=lastOk?'The station hasn\'t answered since '+clock(new Date(lastOk))+'. What you see is from then. Trying again.':'The station isn\'t answering. Trying again.';$('#lost').hidden=false;$('#main').classList.add('stale')}}
 if(S)drawRail();running=false;if(again){again=false;tick(true)}}
$$('nav button').forEach(b=>b.onclick=()=>{if(tab=='cfg'&&b.dataset.t!='cfg'){if(!$('#saveb').disabled&&!confirm('Leave without saving the changes?'))return;C=null}
 tab=b.dataset.t;$$('nav button,section').forEach(x=>x.classList.remove('on'));b.classList.add('on');$('#'+tab).classList.add('on');scrollTo(0,0);history.replaceState(null,'','#/'+tab);
 if(S&&T){if(tab=='over')drawPlot();if(tab=='pkts')drawPkts();if(tab=='nodes')drawNodes();if(tab=='sys')drawSys()}for(const k of['nodes','pkts','msgs'])if(k==tab)at[k]=0;tick()});
document.addEventListener('visibilitychange',()=>{if(!document.hidden)tick()});
const h0=$('nav [data-t="'+location.hash.slice(2)+'"]');if(h0)h0.click();else tick();setInterval(tick,2500);
</script></body></html>
)HTML";
