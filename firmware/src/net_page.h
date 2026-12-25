// The web page served by net.cpp: one HTML file, talking to /api/* with fetch.
// Everything from the mesh (names, texts) goes through esc() before it's shown.
#pragma once

static const char NET_PAGE[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>meshthingy</title>
<link rel="icon" href="data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 16 16'%3E%3Ccircle cx='8' cy='8' r='6' fill='%230b7a75'/%3E%3C/svg%3E">
<style>
:root{--bg:#f3f4f6;--card:#fff;--fg:#151a23;--mut:#667085;--acc:#0b7a75;--acc2:#e3f2f1;--line:#e3e6eb;--ok:#15803d;--warn:#b45309;--bad:#b42318;--chip:#eef0f3}
@media(prefers-color-scheme:dark){:root{--bg:#0e1218;--card:#171d26;--fg:#e7eaf0;--mut:#98a2b3;--acc:#3cc4b9;--acc2:#173734;--line:#273040;--ok:#4ade80;--warn:#fbbf24;--bad:#f87171;--chip:#212a36}}
*{box-sizing:border-box}
body{margin:0;font:15px/1.45 system-ui,-apple-system,"Segoe UI",sans-serif;background:var(--bg);color:var(--fg);-webkit-text-size-adjust:100%}
.mono{font-family:ui-monospace,SFMono-Regular,Menlo,monospace;font-size:.92em}
header{position:sticky;top:0;z-index:5;background:var(--card);border-bottom:1px solid var(--line)}
.top{display:flex;align-items:center;gap:10px;padding:10px 16px;max-width:860px;margin:auto;flex-wrap:wrap}
.logo{width:12px;height:12px;border-radius:50%;background:var(--mut);flex:none}
.logo.live{background:var(--ok);box-shadow:0 0 0 4px color-mix(in srgb,var(--ok) 22%,transparent)}
.top b{font-size:17px}.top .mono{color:var(--mut)}
.chips{display:flex;gap:6px;margin-left:auto;flex-wrap:wrap}
.chip{display:inline-flex;align-items:center;gap:5px;background:var(--chip);border-radius:999px;padding:2px 10px;font-size:12.5px;color:var(--fg);white-space:nowrap}
.chip.acc{background:var(--acc2);color:var(--acc)}
nav{display:flex;gap:2px;padding:0 12px;max-width:860px;margin:auto;overflow-x:auto}
nav button{border:0;background:none;color:var(--mut);padding:9px 12px;font:inherit;font-weight:500;cursor:pointer;white-space:nowrap;border-bottom:2px solid transparent}
nav button.on{color:var(--fg);border-color:var(--acc)}
nav .n{display:inline-block;min-width:18px;margin-left:4px;padding:0 5px;border-radius:9px;background:var(--acc);color:#fff;font-size:11px;line-height:18px;text-align:center}
main{padding:4px 16px 96px;max-width:860px;margin:auto}
section{display:none}section.on{display:block}
.card{background:var(--card);border:1px solid var(--line);border-radius:14px;padding:14px 16px;margin:12px 0}
h2{font-size:13px;font-weight:600;letter-spacing:.04em;text-transform:uppercase;color:var(--mut);margin:0 0 10px}
.tiles{display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:10px;margin:12px 0}
.tile{background:var(--card);border:1px solid var(--line);border-radius:14px;padding:12px 14px}
.tile .v{font-size:24px;font-weight:650;font-variant-numeric:tabular-nums;line-height:1.2}
.tile .l{color:var(--mut);font-size:12.5px}
.kv{display:grid;grid-template-columns:minmax(90px,auto) 1fr;gap:6px 16px}.kv>div:nth-child(odd){color:var(--mut)}
.grid2{display:grid;grid-template-columns:1fr 1fr;gap:12px;margin:12px 0}.grid2>.card{margin:0}
@media(max-width:640px){.grid2{grid-template-columns:1fr}.tile .v{font-size:21px}.tiles{grid-template-columns:1fr 1fr}}
@media(max-width:440px){nav button{padding:9px 8px}.top{padding:10px 12px}main{padding:4px 12px 96px}}
.meta{color:var(--mut);font-size:12.5px}
.ok{color:var(--ok)}.warn{color:var(--warn)}.bad{color:var(--bad)}
a{color:var(--acc)}
.map{width:100%;height:220px;border:0;border-radius:10px;margin-top:10px;background:var(--chip)}
input,select{width:100%;padding:9px 10px;border:1px solid var(--line);border-radius:9px;background:var(--bg);color:var(--fg);font:inherit}
input:focus,select:focus{outline:2px solid color-mix(in srgb,var(--acc) 45%,transparent);border-color:var(--acc)}
label{display:block;margin:12px 0 5px;color:var(--mut);font-size:13px}
.row{display:flex;gap:10px}.row>*{flex:1;min-width:0}
@media(max-width:520px){.row.wrap{flex-direction:column;gap:0}}
.hint{color:var(--mut);font-size:12.5px;margin:6px 0 0}
button.go,button.ghost{border:0;border-radius:9px;padding:9px 16px;font:inherit;font-weight:550;cursor:pointer}
button.go{background:var(--acc);color:#fff}button.go:disabled{opacity:.5;cursor:default}
button.ghost{background:var(--chip);color:var(--fg)}
.savebar{position:sticky;bottom:12px;display:flex;align-items:center;gap:12px;justify-content:flex-end;background:var(--card);border:1px solid var(--line);border-radius:14px;padding:10px 12px;box-shadow:0 6px 24px rgba(0,0,0,.12)}
.compose{display:flex;gap:8px;align-items:center}.compose input{flex:1}
.compose select{width:auto;max-width:42%}
.msgs{display:flex;flex-direction:column;gap:10px}
.msg{max-width:82%;align-self:flex-start;background:var(--chip);border-radius:14px 14px 14px 4px;padding:8px 12px}
.msg.mine{align-self:flex-end;background:var(--acc2);border-radius:14px 14px 4px 14px}
.msg .who{font-weight:600;font-size:13px}.msg .txt{white-space:pre-wrap;overflow-wrap:anywhere}
.tag{display:inline-block;padding:0 7px;border-radius:6px;background:var(--card);border:1px solid var(--line);font-size:11.5px;color:var(--mut);margin-left:4px}
.tools{display:flex;gap:8px;align-items:center;flex-wrap:wrap}.tools input{flex:1;min-width:160px}.tools select{width:auto}
.tablewrap{overflow-x:auto;margin:0 -4px}
table{width:100%;border-collapse:collapse;font-size:14px}
td,th{padding:8px 6px;text-align:left;border-bottom:1px solid var(--line);white-space:nowrap;font-variant-numeric:tabular-nums}
th{color:var(--mut);font-weight:550;font-size:12.5px}tr:last-child td{border:0}
td.name{white-space:normal;min-width:150px}
.sn{display:inline-block;min-width:44px;text-align:center;padding:1px 6px;border-radius:6px;background:var(--acc2);color:var(--acc);font-weight:650;font-size:12.5px;margin-right:6px}
.bar{height:8px;border-radius:5px;background:var(--chip);overflow:hidden;margin-top:12px}.bar i{display:block;height:100%;width:0;background:var(--acc);transition:width .3s}
.drop{border:2px dashed var(--line);border-radius:12px;padding:22px;text-align:center;color:var(--mut);cursor:pointer}
.drop.over{border-color:var(--acc);color:var(--acc)}
.empty{color:var(--mut);text-align:center;padding:18px 0}
body.station .nost{display:none}
#toast{position:fixed;bottom:20px;left:50%;transform:translateX(-50%);background:var(--fg);color:var(--bg);padding:9px 16px;border-radius:10px;display:none;z-index:9;box-shadow:0 6px 24px rgba(0,0,0,.2)}
</style></head><body>
<header><div class="top"><span class="logo" id="live"></span><b id="hname">meshthingy</b><span class="mono" id="hid"></span>
<div class="chips" id="chips"></div></div>
<nav><button data-t="status" class="on">Status</button><button data-t="msgs">Messages<span class="n" id="unread" hidden></span></button><button data-t="nodes">Nodes</button><button data-t="cfg">Settings</button><button data-t="fw">Firmware</button></nav></header>
<main>

<section id="status" class="on">
<div class="tiles" id="tiles"></div>
<div class="grid2">
<div class="card"><h2>Radio</h2><div class="kv" id="radio"></div></div>
<div class="card"><h2>Device</h2><div class="kv" id="dev"></div></div>
</div>
<div class="card"><h2>Position</h2><div id="pos"></div><iframe class="map" id="smap" hidden loading="lazy" title="Map"></iframe></div>
<div class="card"><h2>Log</h2><p class="meta" style="margin:0 0 8px">Last 24 h, one row every 2 minutes: power, temperature, humidity, pressure.</p><a href="/api/history.csv" download="meshthingy-log.csv">Download the log (CSV)</a></div>
</section>

<section id="msgs">
<div class="card"><div class="compose"><select id="to" aria-label="Send to"></select><input id="text" maxlength="200" placeholder="Message" autocomplete="off"><button class="go" id="send">Send</button></div>
<p class="hint" id="cnt"></p></div>
<div class="card"><div class="msgs" id="ml"></div></div>
</section>

<section id="nodes">
<div class="card"><div class="tools"><input id="q" placeholder="Search name or !id" autocomplete="off"><select id="sort" aria-label="Sort"><option value="heard">Last heard</option><option value="snr">Signal</option><option value="dist">Distance</option><option value="name">Name</option></select><span class="meta" id="ncount"></span></div></div>
<div class="card"><div class="tablewrap"><table><thead><tr><th>Node</th><th>Heard</th><th>SNR</th><th>Hops</th><th>Power</th><th>Distance</th></tr></thead><tbody id="nl"></tbody></table></div></div>
</section>

<section id="cfg"><form id="cf">
<div class="card"><h2>Node</h2>
<div class="row wrap"><div><label>Long name</label><input name="long" maxlength="39"></div><div style="flex:.5"><label>Short name (4)</label><input name="short" maxlength="4"></div></div></div>

<div class="card"><h2>Position</h2>
<div class="row wrap"><div class="nost"><label>Position from</label><select name="fixedPos"><option value="0">The GPS</option><option value="1">A fixed spot (below)</option></select></div>
<div><label>Share on the mesh and map</label><select name="sharePos"><option value="0">Off</option><option value="1" id="approxOpt">Approximate</option><option value="2">Exact</option></select></div></div>
<p class="hint" id="sharehint"></p>
<div id="fixedbox"><div class="row wrap"><div><label>Latitude</label><input name="lat" inputmode="decimal" placeholder="25.0330 (or paste &quot;lat, lon&quot;)"></div><div><label>Longitude</label><input name="lon" inputmode="decimal" placeholder="121.5654"></div><div style="flex:.6"><label>Altitude, m</label><input name="alt" type="number" min="-500" max="9000"></div></div>
<p class="hint">Long-press the spot in Google Maps and copy the numbers, then paste them into Latitude. Or, in the Meshtastic app: Position &rsaquo; Fixed position uses the phone's location. <a href="#" id="chk" target="_blank" rel="noopener">Check the spot on a map</a></p></div></div>

<div class="card"><h2>Radio</h2>
<div class="row wrap"><div><label>Mesh radio</label><select name="meshOn"><option value="1">On</option><option value="0">Off</option></select></div><div><label>LoRa region</label><select name="region"></select></div><div><label>Preset</label><select name="preset"></select></div></div>
<div class="row wrap"><div><label>Frequency slot (0 = from the channel name)</label><input name="freqSlot" type="number" min="0" max="255"></div><div><label>Hop limit</label><input name="hopLimit" type="number" min="1" max="7"></div></div>
<div class="row wrap"><div><label>Primary channel name (blank = the preset's)</label><input name="channel" maxlength="11"></div><div><label>Channel key, base64 (AQ== = public)</label><input name="psk" class="mono"></div></div></div>

<div class="card"><h2>Power and connections</h2>
<div class="row wrap nost"><div><label>Battery</label><select name="battery"><option value="0">Fitted</option><option value="1">None (USB powered)</option></select></div>
<div><label>WiFi</label><select name="wifiAlways"><option value="0">Only in the WiFi app</option><option value="1">Always on (home network)</option></select></div></div>
<div class="row wrap"><div><label>Bluetooth</label><select name="bluetooth"><option value="1">On</option><option value="0">Off</option></select></div>
<div><label>Message alerts</label><select name="alerts"><option value="0">All</option><option value="1">Direct only</option><option value="2">Off</option></select></div></div>
<div class="row wrap"><div><label>Home WiFi name</label><input name="ssid" maxlength="32"></div><div><label>Password (blank = keep)</label><input name="pass" type="password" maxlength="63" autocomplete="new-password"></div></div></div>

<div class="savebar"><span class="meta" id="dirty"></span><button type="button" class="ghost" id="revert">Revert</button><button class="go">Save</button></div>
</form>

<div class="card"><h2>Channels</h2><div class="chips" id="chl" style="margin:0 0 4px"></div>
<label>Import a channel link (replaces all channels, and region / preset / slot / hop limit if it has them)</label>
<div class="row"><input id="chu" placeholder="https://meshtastic.org/e/#..."><button class="go" id="chi" type="button" style="flex:0 0 auto">Import</button></div></div>
</section>

<section id="fw"><div class="card"><h2>Firmware update</h2>
<p class="meta" style="margin-top:0">Upload a <span class="mono">firmware.bin</span> built with <span class="mono">pio run</span> (<span class="mono">.pio/build/meshthingy/firmware.bin</span>). Settings, nodes and messages are kept; the board restarts when it's done.</p>
<label class="drop" id="drop"><input type="file" id="bin" accept=".bin" hidden><span id="dropt">Drop the .bin here, or tap to choose it</span></label>
<div class="bar" id="upbar" hidden><i></i></div>
<div class="row" style="margin-top:12px;align-items:center"><p class="meta" id="upst" style="margin:0"></p><button class="go" id="up" style="flex:0 0 auto" disabled>Upload</button></div></div></section>
</main><div id="toast"></div>
<script>
const $=s=>document.querySelector(s);
const esc=s=>String(s??'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
let tt;function toast(t){const e=$('#toast');e.textContent=t;e.style.display='block';clearTimeout(tt);tt=setTimeout(()=>e.style.display='none',2600)}
async function j(u,o){const r=await fetch(u,o);return r.json()}
const post=(u,d)=>j(u,{method:'POST',body:new URLSearchParams(d)});
function ago(s){if(s==null)return'–';if(s<60)return'now';if(s<3600)return Math.round(s/60)+' min';if(s<86400)return Math.round(s/3600)+' h';return Math.round(s/86400)+' d'}
function dur(s){const d=Math.floor(s/86400),h=Math.floor(s%86400/3600),m=Math.floor(s%3600/60);return(d?d+'d ':'')+(d||h?h+'h ':'')+m+'m'}
const kv=rows=>rows.filter(r=>r).map(r=>'<div>'+r[0]+'</div><div>'+r[1]+'</div>').join('');
const meters=b=>b>=32?0:Math.round(23300/Math.pow(2,b-10));
const size=m=>m>=1000?(m/1000).toFixed(1)+' km':m+' m';
function trunc(v,b){if(b>=32)return v;const x=Math.round(v*1e7),m=b?(~0<<(32-b)):0;return(((x&m)+(1<<(31-b)))|0)/1e7}
function dist(a,b,c,d){const r=Math.PI/180,x=Math.sin((c-a)*r/2)**2+Math.cos(a*r)*Math.cos(c*r)*Math.sin((d-b)*r/2)**2;return 12742000*Math.asin(Math.sqrt(x))}
const osm=(la,lo,z)=>'https://www.openstreetmap.org/?mlat='+la+'&mlon='+lo+'#map='+(z||15)+'/'+la+'/'+lo;
function embed(la,lo,d){return'https://www.openstreetmap.org/export/embed.html?bbox='+(lo-d*1.6)+','+(la-d)+','+(lo+d*1.6)+','+(la+d)+'&layer=mapnik&marker='+la+','+lo}

let tab='status',S=null,chans=['primary'],nodesData=[];
document.querySelectorAll('nav button').forEach(b=>b.onclick=()=>{document.querySelectorAll('nav button,section').forEach(x=>x.classList.remove('on'));b.classList.add('on');$('#'+b.dataset.t).classList.add('on');tab=b.dataset.t;refresh()});

async function status(){
 const s=S=await j('/api/status'),m=s.mesh,b=s.battery,p=s.pos;chans=m.channels;
 $('#hname').textContent=s.name;$('#hid').textContent=s.id;document.title=s.name;
 const live=m.status=='Listening'||m.status=='Sending';$('#live').className='logo'+(live?' live':'');
 const pw=b.state=='USB power'?'USB powered':b.percent+'% · '+b.state;
 $('#chips').innerHTML='<span class="chip'+(live?' acc':'')+'">'+esc(m.status)+(m.freq?' · '+m.freq.toFixed(3)+' MHz':'')+'</span><span class="chip">'+esc(pw)+'</span>'+(s.wifi.mode!='off'?'<span class="chip">WiFi '+esc(s.wifi.ssid)+'</span>':'');
 const u=$('#unread');u.hidden=!m.unread;u.textContent=m.unread;
 const tiles=[[m.nodes,'nodes heard'],[m.rx,'packets received'],[m.tx,'sent'],[m.relayed,'relayed for others'],[m.echoes,'echoes of ours','others repeated our packets'],[m.toUs,'sent to us','ACKs, replies and direct messages'],[m.air.toFixed(1)+'%','our airtime, 1 h'],[m.chUtil.toFixed(1)+'%','channel busy, 1 h']];
 $('#tiles').innerHTML=tiles.map(t=>'<div class="tile"'+(t[2]?' title="'+t[2]+'"':'')+'><div class="v">'+t[0]+'</div><div class="l">'+t[1]+'</div></div>').join('');
 $('#radio').innerHTML=kv([['Status',esc(m.status)],m.freq?['Band',esc(m.region+' · '+m.preset)+' · slot '+(m.slot||'auto')]:null,m.freq?['Frequency',m.freq.toFixed(3)+' MHz · '+m.power+' dBm']:null,['Hop limit',m.hopLimit],['Channels',m.channels.map(c=>'<span class="chip">'+esc(c)+'</span>').join(' ')],['Map upload',m.mqtt?'<span class="ok">allowed</span> (ok_to_mqtt)':'<span class="warn">not allowed</span>'],['Heard by others',m.echoes||m.toUs?'<span class="ok">yes</span> · '+m.echoes+' echoes, '+m.toUs+' to us':'<span class="meta">not yet</span>']]);
 const t=s.clock.ok?new Date(s.clock.unix*1000).toLocaleString([], {dateStyle:'medium',timeStyle:'short'})+(s.clock.mesh?' <span class="meta">(from the mesh)</span>':''):'<span class="meta">not set yet</span>';
 const power=b.state=='USB power'?'USB, no battery · '+b.vsys.toFixed(2)+' V':b.percent+'% · '+b.cell.toFixed(2)+' V · '+esc(b.state);
 $('#dev').innerHTML=kv([['Power',power],['Clock',t],['Up',dur(s.uptime)],['Weather',s.env?s.env.t.toFixed(1)+' °C · '+s.env.rh.toFixed(0)+'% · '+s.env.p.toFixed(1)+' hPa':'–'],['GPS',s.gps.fix?'fix · '+s.gps.sats+' sats':(s.gps.sats?'searching · '+s.gps.sats+' sats':'<span class="meta">no fix</span>')],['WiFi',esc(s.wifi.mode)+(s.wifi.ip?' · '+esc(s.wifi.ip):'')],['Bluetooth',s.ble.on?'on · PIN <span class="mono">'+s.ble.pin+'</span>':'off']]);
 let h;
 if(!p.have)h='<p style="margin:0">'+(p.fixed?'<span class="warn">Fixed position chosen, but no spot set yet.</span> Enter it in Settings.':'<span class="meta">No GPS fix, so no position to share.</span> A board without a GPS can use a fixed spot: Settings &rsaquo; Position.')+'</p>';
 else{
  const bits=p.share==2?32:p.bits,ml=trunc(p.lat,bits),mo=trunc(p.lng,bits);
  const share=p.share==0?'<span class="warn">Not shared.</span> Turn on "Share on the mesh and map" in Settings to appear on meshmap.pro.':p.share==1?'<span class="ok">Shared, approximately:</span> the map shows the middle of a ~'+size(meters(bits))+' area, not the exact spot.':'<span class="ok">Shared exactly:</span> anyone on the map sees this spot.';
  h='<div class="kv">'+kv([['Source',p.fixed?'fixed spot':'GPS'],['Here',p.lat.toFixed(5)+', '+p.lng.toFixed(5)+' · <a target="_blank" rel="noopener" href="'+osm(p.lat,p.lng,16)+'">map</a>'],p.share?['On the map',ml.toFixed(5)+', '+mo.toFixed(5)]:null,['Sharing',share]])+'</div>';
  const f=$('#smap'),src=embed(p.share?ml:p.lat,p.share?mo:p.lng,p.share==1?Math.max(.004,meters(bits)/90000):.004);
  if(s.wifi.mode=='home network'){f.hidden=false;if(f.dataset.src!=src){f.dataset.src=src;f.src=src}}
 }
 $('#pos').innerHTML=h;if(!p.have)$('#smap').hidden=true;
}

function statusTag(x){const c={delivered:'ok',relayed:'ok',failed:'bad',queued:'warn'}[x.status]||'';return'<span class="'+c+'">'+(x.status=='failed'?'not delivered':x.status)+'</span>'}
async function msgs(){const m=await j('/api/messages');
 $('#ml').innerHTML=m.length?m.map(x=>{const dm=x.toName!='All',when=x.time?new Date(x.time*1000).toLocaleString([], {month:'short',day:'numeric',hour:'2-digit',minute:'2-digit'}):'';
  const head=x.mine?'You → '+(dm?esc(x.toName):'#'+esc(x.channel)):esc(x.fromName)+(dm?'<span class="tag">direct</span>':'<span class="tag">#'+esc(x.channel)+'</span>');
  const meta=[when,x.mine?statusTag(x):x.snr.toFixed(1)+' dB'+(x.hops>=0?' · '+x.hops+' hop'+(x.hops==1?'':'s'):'')].filter(v=>v).join(' · ');
  return'<div class="msg'+(x.mine?' mine':'')+'"><div class="who">'+head+'</div><div class="txt">'+esc(x.text)+'</div><div class="meta">'+meta+'</div></div>'}).join(''):'<div class="empty">No messages yet</div>';
 $('#unread').hidden=true}
function fillTo(n){const to=$('#to'),cur=to.value;to.innerHTML=chans.map((c,i)=>'<option value="#'+i+'">'+(i?'#'+esc(c):'Everyone ('+esc(c)+')')+'</option>').join('')+n.filter(x=>x.short).map(x=>'<option value="'+x.id+'">DM '+esc(x.short+' · '+x.long)+'</option>').join('');to.value=cur||'#0';if(!to.value)to.value='#0'}
async function nodes(){nodesData=await j('/api/nodes');fillTo(nodesData);drawNodes()}
function drawNodes(){
 const q=$('#q').value.trim().toLowerCase(),me=S&&S.pos.have?S.pos:null;
 let n=nodesData.map(x=>Object.assign({d:me&&x.lat!=null?dist(me.lat,me.lng,x.lat,x.lon):null},x)).filter(x=>!q||(x.short+' '+x.long+' '+x.id).toLowerCase().includes(q));
 const k=$('#sort').value,big=1e12;
 if(k=='snr')n.sort((a,b)=>b.snr-a.snr);else if(k=='dist')n.sort((a,b)=>(a.d??big)-(b.d??big));else if(k=='name')n.sort((a,b)=>(a.short||'~').localeCompare(b.short||'~'));else n.sort((a,b)=>(a.ago??big)-(b.ago??big));
 $('#ncount').textContent=n.length+(n.length==nodesData.length?'':' of '+nodesData.length)+' nodes';
 $('#nl').innerHTML=n.length?n.map(x=>{const snr=x.snr>=0?'ok':x.snr>-10?'':'warn';
  const pos=x.lat!=null?' <a target="_blank" rel="noopener" href="'+osm(x.lat,x.lon,14)+'">map</a>':'';
  return'<tr><td class="name"><span class="sn">'+esc(x.short||x.id.slice(-4))+'</span>'+esc(x.long||'')+'<div class="meta mono">'+esc(x.id)+'</div></td><td>'+ago(x.ago)+'</td><td class="'+snr+'">'+x.snr.toFixed(1)+'<div class="meta">'+x.rssi+' dBm</div></td><td>'+(x.hops<0?'?':x.hops==0?'direct':x.hops)+'</td><td>'+(x.battery?(x.battery>100?'powered':x.battery+'%'):'–')+'</td><td>'+(x.d!=null?size(Math.round(x.d)):(x.lat!=null?'–':''))+pos+'</td></tr>'}).join(''):'<tr><td colspan="6" class="empty">'+(nodesData.length?'No match':'No nodes heard yet')+'</td></tr>'}
$('#q').oninput=drawNodes;$('#sort').onchange=drawNodes;

// ---- settings ----
let C=null,approx=15;
function shareHint(){const f=$('#cf'),v=f.sharePos.value;$('#sharehint').innerHTML=v==0?'Your position isn\'t sent: the node won\'t appear on meshmap.pro\'s map.':v==1?'Others and the map see the middle of a ~'+size(meters(approx))+' area around the spot (the channel\'s precision).':'Others and the map see the exact spot. For a node at home, that\'s your address.';
 $('#fixedbox').style.display=f.fixedPos.value=='1'||document.body.classList.contains('station')?'':'none';
 const la=parseFloat(f.lat.value),lo=parseFloat(f.lon.value),a=$('#chk');if(isFinite(la)&&isFinite(lo)){a.href=osm(la,lo,17);a.style.visibility=''}else a.style.visibility='hidden'}
function markDirty(){$('#dirty').textContent='Unsaved changes';shareHint()}
async function cfg(){const c=C=await j('/api/config'),f=$('#cf');approx=c.approxBits||13;document.body.classList.toggle('station',!!c.station);
 f.region.innerHTML=c.regions.map((r,i)=>'<option value="'+i+'">'+esc(r)+'</option>').join('');
 f.preset.innerHTML=c.presets.map((r,i)=>'<option value="'+i+'">'+esc(r)+'</option>').join('');
 for(const k of['long','short','channel','psk','region','preset','ssid','sharePos','alerts','freqSlot','hopLimit','battery','wifiAlways','fixedPos','alt'])f[k].value=c[k];
 f.meshOn.value=c.meshOn?1:0;f.bluetooth.value=c.bluetooth?1:0;f.pass.value='';
 const set=c.lat||c.lon;f.lat.value=set?c.lat:'';f.lon.value=set?c.lon:'';
 $('#approxOpt').textContent='Approximate (~'+size(meters(approx))+')';
 $('#chl').innerHTML=c.channels.map((x,i)=>'<span class="chip'+(i?'':' acc')+'">'+(i?i+' · ':'primary · ')+esc(x)+'</span>').join('');
 $('#dirty').textContent='';shareHint()}
$('#cf').addEventListener('input',e=>{if(e.target.name=='lat'){const m=e.target.value.split(/[,\s]+/).filter(x=>x);if(m.length==2){e.target.value=m[0];$('#cf').lon.value=m[1]}}markDirty()});
$('#cf').addEventListener('change',markDirty);
$('#revert').onclick=()=>cfg();
$('#cf').onsubmit=async e=>{e.preventDefault();const f=$('#cf');
 if(f.fixedPos.value=='1'&&!(parseFloat(f.lat.value)||parseFloat(f.lon.value))){toast('Enter the fixed spot first');f.lat.focus();return}
 const r=await post('/api/config',new FormData(f));toast(r.ok?'Saved':(r.error||'Not saved'));if(r.ok){cfg();status().catch(()=>{})}};
$('#chi').onclick=async()=>{const u=$('#chu').value.trim();if(!u)return;const r=await post('/api/channels',{url:u});toast(r.ok?'Channels imported':(r.error||'Not imported'));if(r.ok){$('#chu').value='';cfg();status()}};

// ---- messages ----
function count(){const n=new TextEncoder().encode($('#text').value).length;$('#cnt').textContent=n?n+' / 200 bytes':'Enter sends. Messages go out on the mesh; direct ones are retried until delivered.'}
$('#text').oninput=count;count();
$('#send').onclick=async()=>{const t=$('#text').value.trim();if(!t)return;const b=$('#send');b.disabled=true;
 try{const r=await post('/api/send',{text:t,to:$('#to').value});if(r.ok){$('#text').value='';count();msgs()}else toast(r.error||'Not sent')}finally{b.disabled=false}};
$('#text').onkeydown=e=>{if(e.key=='Enter'&&!e.isComposing)$('#send').click()};

// ---- firmware ----
let file=null;const pick=f=>{file=f;$('#dropt').textContent=f?f.name+' · '+(f.size/1024).toFixed(0)+' KB':'Drop the .bin here, or tap to choose it';$('#up').disabled=!f};
$('#bin').onchange=e=>pick(e.target.files[0]);
const d=$('#drop');['dragover','dragenter'].forEach(v=>d.addEventListener(v,e=>{e.preventDefault();d.classList.add('over')}));
['dragleave','drop'].forEach(v=>d.addEventListener(v,()=>d.classList.remove('over')));d.addEventListener('drop',e=>{e.preventDefault();pick(e.dataTransfer.files[0])});
$('#up').onclick=()=>{if(!file)return;const x=new XMLHttpRequest(),fd=new FormData(),bar=$('#upbar');fd.append('firmware',file);bar.hidden=false;$('#up').disabled=true;
 x.upload.onprogress=e=>{const p=Math.round(e.loaded/e.total*100);bar.firstChild.style.width=p+'%';$('#upst').textContent='Uploading '+p+'%'};
 x.onload=()=>{if(x.status==200){$('#upst').textContent='Done. The board is restarting…';setTimeout(()=>location.reload(),9000)}else{$('#upst').textContent='Failed: '+x.responseText;$('#up').disabled=false}};
 x.onerror=()=>{$('#upst').textContent='Upload failed (connection lost)';$('#up').disabled=false};x.open('POST','/update');x.send(fd)};

async function refresh(){try{if(tab=='status')await status();if(tab=='msgs'){await nodes();await msgs()}if(tab=='nodes'){if(!S)await status();await nodes()}if(tab=='cfg')await cfg()}catch(e){}}
status().catch(()=>{});refresh();setInterval(()=>{if(tab!='cfg'&&tab!='fw'&&!document.hidden)refresh()},4000);
</script></body></html>
)HTML";
