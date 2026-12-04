#include "portal.h"

#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>

#include "config.h"
#include "feed.h"
#include "network.h"
#include "ota_device.h"
#include "provider.h"
#include "settings.h"
#include "timetable_sync.h"
#include "store.h"

namespace {

WebServer server(80);
DNSServer dns;
Settings* gSettings = nullptr;
bool gSetupMode = false;
bool gRunning = false;
bool gSaved = false;
const IPAddress kApIp(192, 168, 4, 1);
char gHostName[32] = MDNS_NAME;

const char kLogo[] PROGMEM = R"SVG(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 160 160" >
  <title>Train Tracker</title>
  <!-- Navy disc -->
  <circle cx="80" cy="80" r="80" fill="#0E1A30"/>
  <!-- Countdown ring: red (too late), green (leave now), blue (time to spare), clockwise from 7 o'clock -->
  <g fill="none" stroke-width="11" stroke-linecap="round">
    <path d="M 40.47 127.11 A 61.5 61.5 0 0 1 40.47 32.89" stroke="#D21414"/>
    <path d="M 54.01 24.26 A 61.5 61.5 0 0 1 135.74 54.01" stroke="#00BE46"/>
    <path d="M 140.57 69.32 A 61.5 61.5 0 0 1 49.25 133.26" stroke="#146EEB"/>
  </g>
  <!-- Train, seen from the front -->
  <rect x="55" y="40" width="50" height="62" rx="13" fill="#FFFFFF"/>
  <rect x="61" y="48" width="38" height="24" rx="6" fill="#0E1A30"/>
  <rect x="70" y="42.5" width="20" height="3.5" rx="1.75" fill="#0E1A30"/>
  <circle cx="66" cy="89" r="5" fill="#FFD21F"/>
  <circle cx="94" cy="89" r="5" fill="#FFD21F"/>
  <rect x="75" y="86" width="10" height="6" rx="2" fill="#0E1A30"/>
  <!-- Track running toward you -->
  <g stroke-linecap="round">
    <line x1="68" y1="110" x2="92" y2="110" stroke="#7F93B5" stroke-width="3"/>
    <line x1="62" y1="121" x2="98" y2="121" stroke="#7F93B5" stroke-width="3"/>
    <line x1="70" y1="102" x2="59" y2="126" stroke="#FFFFFF" stroke-width="4"/>
    <line x1="90" y1="102" x2="101" y2="126" stroke="#FFFFFF" stroke-width="4"/>
  </g>
</svg>)SVG";

const char kPage[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Train Tracker setup</title>
<link rel="icon" href="/logo.svg" type="image/svg+xml">
<style>
:root{--bg:#f4f5f7;--card:#fff;--ink:#1d2330;--muted:#5d6675;--line:#d6dae1;--accent:#0a7d3b;--ok:#0a7d3b;--bad:#c0262d}
@media (prefers-color-scheme:dark){:root{--bg:#14171c;--card:#1e232b;--ink:#e8ebf0;--muted:#9aa3b2;--line:#353c47;--accent:#3ccf78;--ok:#3ccf78;--bad:#ff6b6b}}
*{box-sizing:border-box}body{margin:0;font:16px/1.4 system-ui,-apple-system,Segoe UI,Roboto,sans-serif;background:var(--bg);color:var(--ink)}
main{max-width:480px;margin:0 auto;padding:16px}
header{display:flex;align-items:center;gap:14px;margin:6px 0 18px}header img{width:64px;height:64px}
h1{font-size:24px;margin:0}p.sub{margin:2px 0 0;color:var(--muted)}
fieldset{border:1px solid var(--line);border-radius:12px;background:var(--card);margin:0 0 16px;padding:12px 14px 14px}
legend{font-weight:600;padding:0 6px}label{display:block;margin:10px 0 4px;font-size:14px;color:var(--muted)}
input,select{width:100%;font:inherit;padding:10px;border:1px solid var(--line);border-radius:8px;background:var(--bg);color:var(--ink)}
.row{display:flex;gap:12px}.row>div{flex:1}.radio{display:flex;gap:8px;align-items:flex-start;margin:8px 0;color:var(--ink);font-size:16px}
.radio input{width:auto;margin-top:4px}.radio small{display:block;color:var(--muted);font-size:13px}
button{width:100%;font:inherit;font-weight:600;padding:12px;border:0;border-radius:10px;background:var(--accent);color:#fff}
button.link{background:none;color:var(--accent);width:auto;padding:4px 0;font-weight:500}
a.btn{display:inline-block;margin:6px 0 10px;padding:9px 14px;border-radius:10px;background:var(--accent);color:#fff;text-decoration:none;font-weight:600}
ul.help{padding-left:18px;margin:6px 0}ul.help li{margin:4px 0}ul.help a{color:var(--accent)}
details.hint summary{cursor:pointer;color:var(--accent);font-weight:500}details.hint ol{padding-left:20px;margin:8px 0}details.hint li{margin:4px 0}
.hint{font-size:13px;color:var(--muted);margin-top:6px}
.timeline{display:flex;margin-top:14px;border-radius:8px;overflow:hidden;color:#fff;text-align:center;font-size:12px;line-height:1.25}
.timeline span{padding:6px 2px;flex-basis:0;min-width:54px;overflow:hidden;white-space:nowrap}.timeline b{display:block;font-size:13px}
.skip{background:#6b7280}.r{background:#d21414}.g{background:#00be46}.b1{background:#146eeb}.b2{background:#282896}
.swatch{display:inline-block;width:10px;height:10px;border-radius:50%;margin-right:6px}
</style></head><body><main>
<header><img src="/logo.svg" alt=""><div><h1>Train Tracker</h1><p class="sub">Pick your Wi-Fi and the train to watch.</p></div></header>
<form method="post" action="/save" id="f">
<fieldset><legend>Wi-Fi</legend>
<label for="net">Network</label>
<select id="net"></select>
<input id="ssid" name="ssid" placeholder="Network name" style="display:none;margin-top:8px" maxlength="32">
<button type="button" class="link" id="rescan">Scan again</button>
<label for="pw">Password</label>
<input id="pw" name="password" type="password" maxlength="64" autocomplete="off">
<div class="hint" id="pwhint"></div>
</fieldset>
<fieldset><legend>Your stop</legend>
<label for="city">City</label><select id="city" name="city"></select>
<div class="hint" id="current"></div>
<label for="q">Station or stop</label>
<div class="row"><div style="flex:3"><input id="q" autocomplete="off"></div><div><button type="button" id="go">Find</button></div></div>
<div class="hint" id="qhint"></div>
<select id="results" style="display:none;margin-top:8px"></select>
<label for="choices" id="choiceslabel" style="display:none">Direction</label>
<select id="choices" style="display:none"></select>
<div class="hint" id="found"></div>
<div id="creds"></div>
<input type="hidden" name="agency" id="hagency"><input type="hidden" name="stop" id="hstop">
<input type="hidden" name="stop_name" id="hname"><input type="hidden" name="route" id="hroute">
<input type="hidden" name="dirf" id="hdir">
</fieldset>
<fieldset><legend>When to leave</legend>
<div class="hint" style="margin-top:0">All in minutes before the train leaves (the delay alert: minutes behind schedule, 0 = off).</div>
<div class="row"><div><label for="lf">Best time to leave: from</label><input id="lf" name="leave_from" type="number" min="1" max="90"></div>
<div><label for="lt">to</label><input id="lt" name="leave_to" type="number" min="1" max="120"></div></div>
<label for="tl">Too late under (skip to the next train)</label><input id="tl" name="too_late" type="number" min="0" max="90">
<div class="row"><div><label for="gr">"Get ready" starting at</label><input id="gr" name="get_ready" type="number" min="1" max="180"></div>
<div><label for="lr">Delay alert if late by</label><input id="lr" name="late_ring" type="number" min="0" max="60"></div></div>
<div class="timeline" id="bar"></div>
<div class="hint" id="summary"></div>
</fieldset>
<button type="submit">Save</button>
</form>
<fieldset id="fw" style="display:none"><legend>Firmware</legend>
<div class="hint" style="margin-top:0" id="fwtext"></div>
<button type="button" class="link" id="fwgo" style="display:none">Update now</button>
</fieldset></main>
<script>
const $=id=>document.getElementById(id);let D,S,first=true;
function opt(sel,v,t,on){const o=document.createElement('option');o.value=v;o.textContent=t;if(on)o.selected=true;sel.appendChild(o);return o}
function nets(list,cur){const s=$('net');s.innerHTML='';let found=false;
 list.forEach(n=>{const on=n.ssid===cur;found=found||on;opt(s,n.ssid,n.ssid+(n.secure?'':' (open)'),on)});
 if(cur&&!found)opt(s,cur,cur+' (saved)',true);opt(s,'','Other network...',!list.length&&!cur);pickNet()}
function pickNet(){const v=$('net').value;$('ssid').style.display=v?'none':'block';if(v)$('ssid').value=v;
 const keep=D.cfg.hasPassword&&v===D.cfg.ssid;$('pw').placeholder=keep?'(unchanged)':'';$('pwhint').textContent=keep?'Leave blank to keep the saved password.':''}
let pick=null,R=[],C=[];
function prov(k){return D.providers.find(p=>p.key===k)}
function list(sel,items,first){sel.innerHTML='';opt(sel,'',first,true);items.forEach((x,i)=>opt(sel,i,x.label,false));sel.style.display=items.length?'block':'none'}
function city(){const c=$('city').value,ps=D.providers.filter(p=>p.city===c);pick=null;R=C=[];
 ['results','choices','choiceslabel'].forEach(id=>$(id).style.display='none');$('found').textContent='';creds(null);
 $('q').placeholder=ps.map(p=>p.search).filter(x=>x).join(' / ');
 $('qhint').textContent='Searches '+ps.map(p=>p.name).join(', ')+'.'+(D.online?'':' Without internet yet, only downloaded timetables can be searched: save your Wi-Fi and city first, then search here again.');
 const cur=c===D.cfg.city&&D.cfg.stop;const p=prov(D.cfg.agency),v=p&&p.validUntil?String(p.validUntil):'';
 const L=D.live||{},hm=t=>new Date(t*1000).toLocaleTimeString([],{hour:'numeric',minute:'2-digit'});
 const live=!cur||!D.online?'':L.since?' Live data unavailable since '+hm(L.since)+' ('+L.why+'): showing the timetable.':L.updated?' Live data: updated '+hm(L.updated)+'.':'';
 $('current').textContent=cur?'Now: '+D.cfg.summary+'.'+live+(v?' Timetable valid until '+v.slice(0,4)+'-'+v.slice(4,6)+'-'+v.slice(6)+' (renewed automatically).':'')+' Search to change it.':''}
function creds(p){const box=$('creds');box.innerHTML='';if(!p)return;
 p.creds.forEach(f=>{const l=document.createElement('label');l.textContent=f.label;const i=document.createElement('input');
  i.name=f.key;i.autocomplete='off';i.maxLength=63;if(f.secret){i.type='password';if(f.has)i.placeholder='(unchanged)'}else i.value=f.value||'';
  box.appendChild(l);box.appendChild(i)});
 if(p.creds.some(f=>f.required&&!f.has&&!f.value)){const h=document.createElement('div');h.className='hint';
  h.textContent='Add the '+p.name+' login for live data; without it the timetable is used.';box.appendChild(h)}
 if(p.signupUrl){const d=document.createElement('details');d.className='hint';d.open=!p.creds.some(f=>f.has||f.value);
  const sm=document.createElement('summary');sm.textContent='No '+p.name+' account yet? Get one (free)';d.appendChild(sm);
  const ol=document.createElement('ol');p.signup.split('\n').forEach(t=>{const li=document.createElement('li');li.textContent=t;ol.appendChild(li)});d.appendChild(ol);
  const a=document.createElement('a');a.href=p.signupUrl;a.target='_blank';a.rel='noopener';a.className='btn';a.textContent='Register at '+p.name+' \u2197';d.appendChild(a);
  if(!D.online){const w=document.createElement('div');w.textContent='(The tracker\'s setup Wi-Fi has no internet: open the link on your phone\'s own connection.)';d.appendChild(w)}
  box.insertBefore(d,box.firstChild)}
 if(p.check){const b=document.createElement('button');b.type='button';b.className='link';b.textContent='Check login';
  const out=document.createElement('div');out.className='hint';out.setAttribute('role','status');
  b.onclick=()=>{const fd=new URLSearchParams();fd.append('agency',p.key);box.querySelectorAll('input').forEach(i=>fd.append(i.name,i.value));
   b.disabled=true;out.style.color='';out.textContent='Asking '+p.name+'... (this takes a few seconds)';
   fetch('/api/check',{method:'POST',body:fd}).then(r=>r.json()).then(d=>{out.textContent=(d.ok?'\u2714 ':'\u2716 ')+d.message;
    out.style.color=d.ok?'var(--ok)':'var(--bad)'}).catch(()=>{out.textContent='The tracker didn\'t answer. Try again.'}).finally(()=>{b.disabled=false})};
  if(p.state&&p.state.message){out.textContent=(p.state.level>0?'\u2714 ':p.state.level<0?'\u2716 ':'')+p.state.message;
   out.style.color=p.state.level>0?'var(--ok)':p.state.level<0?'var(--bad)':''}
  box.appendChild(b);box.appendChild(out)}
 if(p.help){const ul=document.createElement('ul');ul.className='hint help';p.help.split('\n').forEach(t=>{const li=document.createElement('li'),[x,u]=t.split('|');
   if(u){const a=document.createElement('a');a.href=u;a.target='_blank';a.rel='noopener';a.textContent=x+' \u2197';li.appendChild(a)}else li.textContent=x;ul.appendChild(li)});
  box.appendChild(ul)}}
function find(){const q=$('q').value.trim();if(!q)return;$('found').textContent='Searching...';pick=null;
 ['choices','choiceslabel'].forEach(id=>$(id).style.display='none');
 fetch('/api/find?city='+$('city').value+'&q='+encodeURIComponent(q)).then(r=>r.json()).then(d=>{R=d.results||[];
  $('found').textContent=R.length?(d.note||''):'Nothing found'+(d.note?' ('+d.note+')':'')+'.';
  R.forEach(r=>r.label=r.label+' · '+r.providerName);list($('results'),R,R.length+' found: pick one')})}
function chosen(c){pick=c;creds(prov(c.agency));$('found').textContent='Selected: '+c.name+' · '+prov(c.agency).name+(c.label&&c.label!==c.name?' — '+c.label:'')}
function options(r){$('found').textContent='Loading...';
 fetch('/api/options?agency='+r.agency+'&stop='+encodeURIComponent(r.stop)+'&name='+encodeURIComponent(r.name)).then(x=>x.json()).then(d=>{
  C=(d.results||[]).map(c=>Object.assign(c,{agency:r.agency}));$('found').textContent=d.error?'Could not load ('+d.error+').':'';
  list($('choices'),C,'Pick one');$('choiceslabel').style.display=C.length?'block':'none';
  $('choiceslabel').textContent=prov(r.agency).timetable?'Direction':'Platform, direction or side of the road'})}
$('results').onchange=()=>{const r=R[$('results').value];if(!r)return;if(r.group)options(r);else{chosen(r);['choices','choiceslabel'].forEach(id=>$(id).style.display='none')}};
$('choices').onchange=()=>{const c=C[$('choices').value];if(!c)return;if(c.group)options(c);else chosen(c)};
$('go').onclick=find;$('q').onkeydown=e=>{if(e.key==='Enter'){e.preventDefault();find()}};
$('city').onchange=city;
function legend(){const v=id=>Math.max(0,parseInt($(id).value)||0);
 const lf=Math.max(1,v('lf')),lt=Math.max(lf,v('lt')),tl=Math.min(v('tl'),lf),gr=Math.max(lt,v('gr')),lr=v('lr'),d='–';
 const segs=[['skip','Skip','<'+tl,0,tl],['r','Run!',tl+d+(lf-1),tl,lf],['g','Leave',lf+d+lt,lf,lt+1],
  ['b1','Ready',(lt+1)+d+gr,lt+1,gr+1],['b2','Relax',(gr+1)+'+',gr+1,gr+11]];
 $('bar').innerHTML=segs.filter(s=>s[4]>s[3]).map(s=>'<span class="'+s[0]+'" style="flex:'+(s[4]-s[3])+'"><b>'+s[1]+'</b>'+s[2]+'</span>').join('');
 $('summary').textContent='Green means leave now: '+lf+d+lt+' minutes before the train. Trains under '+tl+' minutes are skipped; '+
  'while a train is red the screen names the next one. '+(lr?'A yellow rim and a delay alert mean a train is '+lr+'+ minutes late.':'No late-train alert.')}
fetch('/api/config').then(r=>r.json()).then(d=>{D=d;const c=d.cfg;
 d.cities.forEach(x=>opt($('city'),x[0],x[1],x[0]===c.city));city();if(c.agency)creds(prov(c.agency));
 $('tl').value=c.tooLate;$('lf').value=c.leaveFrom;$('lt').value=c.leaveTo;$('gr').value=c.getReady;$('lr').value=c.lateRing;legend();nets(d.networks,c.ssid);fw(d.fw);
 if(!d.networks.length)$('rescan').click()});  // first scan may still be running
function fw(f){if(!f)return;$('fw').style.display='block';
 $('fwtext').textContent='Version '+f.version+'. '+(f.status?'Status: '+f.status+'. ':'')+
  'Updates install automatically at night; if one ever fails, the tracker goes back to the version it had.';
 $('fwgo').style.display=f.available?'inline':'none';$('fwgo').textContent='Update to '+f.available+' now'}
$('fwgo').onclick=()=>{$('fwgo').textContent='Updating: the screen shows progress, then restarts...';
 fetch('/api/update',{method:'POST'})};
$('net').onchange=pickNet;
['tl','lf','lt','gr','lr'].forEach(id=>$(id).oninput=legend);
$('rescan').onclick=()=>{const was=$('net').value,typed=$('ssid').value;$('rescan').textContent='Scanning...';
 fetch('/api/scan').then(r=>r.json()).then(l=>{nets(l,was||D.cfg.ssid);if(!was){$('net').value='';pickNet();$('ssid').value=typed}
 $('rescan').textContent='Scan again'})};
$('f').onsubmit=()=>{if($('net').value)$('ssid').value=$('net').value;const c=D.cfg,keep=!pick&&$('city').value===c.city;
 const v=pick||(keep?{agency:c.agency,stop:c.stop,name:c.stopName,route:c.route,dir:c.dirf}:{agency:'',stop:'',name:'',route:'',dir:''});
 $('hagency').value=v.agency;$('hstop').value=v.stop;$('hname').value=v.name;$('hroute').value=v.route;$('hdir').value=v.dir;return true};
</script></body></html>)HTML";

String jsonEscape(const char* s) {
  String out;
  for (; *s; s++) {
    char c = *s;
    if (c == '"' || c == '\\') { out += '\\'; out += c; }
    else if ((uint8_t)c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); out += b; }
    else out += c;
  }
  return out;
}

String htmlEscape(const char* s) {
  String out;
  for (; *s; s++) {
    if (*s == '&') out += "&amp;";
    else if (*s == '<') out += "&lt;";
    else if (*s == '>') out += "&gt;";
    else if (*s == '"') out += "&quot;";
    else out += *s;
  }
  return out;
}

String networksJson() {
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_FAILED) n = WiFi.scanNetworks();  // never scanned: do it now
  String out = "[";
  int added = 0;
  for (int i = 0; i < n && added < 20; i++) {
    String ssid = WiFi.SSID(i);
    if (!ssid.length()) continue;
    bool dup = false;  // the same network from several access points
    for (int j = 0; j < i && !dup; j++) dup = WiFi.SSID(j) == ssid;
    if (dup) continue;
    if (added++) out += ',';
    out += "{\"ssid\":\"" + jsonEscape(ssid.c_str()) + "\",\"rssi\":" + String(WiFi.RSSI(i)) +
           ",\"secure\":" + (WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "false" : "true") + "}";
  }
  return out + "]";
}

void handleRoot() { server.send_P(200, "text/html", kPage); }

void handleLogo() {
  server.sendHeader("Cache-Control", "max-age=86400");
  server.send_P(200, "image/svg+xml", kLogo);
}

// "Irvington · Metro-North, Hudson line, toward NYC"
String summary(const Settings& s) {
  const Provider* p = providerByKey(s.query.agency);
  if (!p || !s.query.stop[0]) return "";
  String out = String(s.query.stopName[0] ? s.query.stopName : s.query.stop) + " \u00b7 " + p->name();
  Resolved r = p->timetable() ? resolve(s.query) : Resolved();
  if (r.ok()) {
    if (r.line >= 0) out += String(", ") + r.net->lines[r.line].name + " line";
    out += String(s.query.inbound ? ", toward " : ", away from ") + r.net->hubName;
  } else {
    if (s.query.route[0]) out += String(", ") + s.query.route;
    if (s.query.dir[0]) out += String(", ") + s.query.dir;
  }
  return out;
}

String loginStateJson(Provider& p);

void handleConfig() {
  const Settings& s = *gSettings;
  String out;
  out.reserve(2500);
  out += "{\"cfg\":{\"ssid\":\"" + jsonEscape(s.ssid) + "\",\"hasPassword\":" + (s.password[0] ? "true" : "false") +
         ",\"agency\":\"" + jsonEscape(s.query.agency) + "\",\"stop\":\"" + jsonEscape(s.query.stop) +
         "\",\"stopName\":\"" + jsonEscape(s.query.stopName) + "\",\"route\":\"" + jsonEscape(s.query.route) +
         "\",\"dirf\":\"" + (providerByKey(s.query.agency) && providerByKey(s.query.agency)->timetable()
                                   ? String(s.query.inbound ? "in" : "out")
                                   : jsonEscape(s.query.dir)) +
         "\",\"city\":\"" + jsonEscape(s.city) + "\",\"summary\":\"" + jsonEscape(summary(s).c_str()) + "\"" +
         ",\"tooLate\":" + s.timing.tooLate + ",\"leaveFrom\":" + s.timing.leaveFrom + ",\"leaveTo\":" + s.timing.leaveTo +
         ",\"getReady\":" + s.timing.getReady + ",\"lateRing\":" + s.timing.lateRing + "},\"cities\":[";
  for (int i = 0; i < numCities(); i++) {
    if (i) out += ',';
    out += "[\"" + String(cityAt(i).key) + "\",\"" + jsonEscape(cityAt(i).name) + "\"]";
  }
  out += "],\"providers\":[";
  for (int i = 0; i < numProviders(); i++) {
    Provider& p = providerAt(i);
    if (i) out += ',';
    out += "{\"key\":\"" + String(p.key()) + "\",\"validUntil\":" +
           String(p.needsTimetable() ? timetableValidUntil(p.timetable()) : 0) + ",\"name\":\"" + jsonEscape(p.name()) +
           "\",\"city\":\"" + p.cityKey() +
           "\",\"timetable\":" + (p.timetable() ? "true" : "false") + ",\"check\":" +
           (p.canCheckLogin() ? "true" : "false") + ",\"signupUrl\":\"" + jsonEscape(p.signupUrl() ? p.signupUrl() : "") +
           "\",\"signup\":\"" + jsonEscape(p.signupSteps() ? p.signupSteps() : "") + "\",\"help\":\"" +
           jsonEscape(p.loginHelp() ? p.loginHelp() : "") + "\",\"state\":" + loginStateJson(p) + ",\"search\":\"" +
           jsonEscape(p.searchHint() ? p.searchHint() : "") + "\",\"creds\":[";
    // Login/key fields for this provider only; secrets are never sent back.
    const CredField* f;
    int m = p.credFields(&f);
    for (int j = 0; j < m; j++) {
      int idx = credFieldIndex(f[j].key);
      const char* value = idx >= 0 ? s.creds[idx] : "";
      if (j) out += ',';
      out += "{\"key\":\"" + String(f[j].key) + "\",\"label\":\"" + jsonEscape(f[j].label) + "\",\"secret\":" +
             (f[j].secret ? "true" : "false") + ",\"required\":" + (f[j].required ? "true" : "false") +
             ",\"has\":" + (value[0] ? "true" : "false") + ",\"value\":\"" +
             (f[j].secret ? String() : jsonEscape(value)) + "\"}";
    }
    out += "]}";
  }
  out += "],\"online\":" + String(WiFi.status() == WL_CONNECTED ? "true" : "false") +
         ",\"live\":{\"updated\":" + String((long)liveHealth().updated) + ",\"since\":" +
         String((long)liveHealth().failingSince) + ",\"why\":\"" + jsonEscape(liveErrorWords(liveHealth().error)) +
         "\"}" + ",\"fw\":{\"version\":\"" + jsonEscape(otaVersion()) + "\",\"available\":\"" +
         jsonEscape(otaAvailable()) + "\",\"status\":\"" + jsonEscape(otaStatus()) + "\"}" +
         ",\"networks\":" + networksJson() + "}";
  server.send(200, "application/json", out);
}

// The saved login's state (no network, no login spent): {"level":1|0|-1,"message":"..."}
String loginStateJson(Provider& p) {
  static char msg[512];
  int level = p.loginStatus(credsFor(*gSettings, p), msg, sizeof msg);
  return String("{\"level\":") + level + ",\"message\":\"" + jsonEscape(msg) + "\"}";
}

String choicesJson(const StopChoice* c, int n, const char* error) {
  String out = "{";
  if (error) out += "\"error\":\"" + jsonEscape(error) + "\",";
  out += "\"results\":[";
  for (int i = 0; i < n; i++) {
    if (i) out += ',';
    out += "{\"stop\":\"" + jsonEscape(c[i].stop) + "\",\"name\":\"" + jsonEscape(c[i].name) + "\",\"route\":\"" +
           jsonEscape(c[i].route) + "\",\"dir\":\"" + jsonEscape(c[i].dir) + "\",\"label\":\"" +
           jsonEscape(c[i].label) + "\",\"group\":" + (c[i].needsOptions ? "true" : "false") + "}";
  }
  return out + "]}";
}

// /api/find?city=nyc&q=irvington: stations and stops from every provider in
// the city. Railroads search their (local) timetables, so this works offline;
// online providers are skipped until the tracker has internet.
void handleFind() {
  String q = server.arg("q"), city = server.arg("city");
  const int cap = 60;
  StopChoice* found = new StopChoice[cap];  // ~13 KB, only while searching
  String out = "{\"results\":[";
  int total = 0;
  bool skipped = false;
  for (int i = 0; i < numProviders(); i++) {
    Provider& p = providerAt(i);
    if (city != p.cityKey()) continue;
    if (!p.timetable() && WiFi.status() != WL_CONNECTED) {
      skipped = true;
      continue;
    }
    const char* error = nullptr;
    int n = p.search(q.c_str(), credsFor(*gSettings, p), deviceFetcher(), found, cap, &error);
    for (int j = 0; j < n && total < 120; j++, total++) {
      if (total) out += ',';
      out += "{\"agency\":\"" + String(p.key()) + "\",\"providerName\":\"" + jsonEscape(p.name()) + "\",\"stop\":\"" +
             jsonEscape(found[j].stop) + "\",\"name\":\"" + jsonEscape(found[j].name) + "\",\"route\":\"" +
             jsonEscape(found[j].route) + "\",\"dir\":\"" + jsonEscape(found[j].dir) + "\",\"label\":\"" +
             jsonEscape(found[j].label) + "\",\"group\":" + (found[j].needsOptions ? "true" : "false") + "}";
    }
  }
  delete[] found;
  out += "]";
  if (skipped) out += ",\"note\":\"bus and online systems are searched once the tracker is on your Wi-Fi\"";
  server.send(200, "application/json", out + "}");
}

// /api/options?agency=&stop=&name=: directions, platforms or sides of the road.
void handleOptions() {
  Provider* p = providerByKey(server.arg("agency").c_str());
  if (!p) {
    server.send(404, "application/json", "{\"error\":\"unknown\",\"results\":[]}");
    return;
  }
  if (!p->timetable() && WiFi.status() != WL_CONNECTED) {
    server.send(200, "application/json", "{\"error\":\"offline\",\"results\":[]}");
    return;
  }
  const int cap = 60;
  StopChoice* found = new StopChoice[cap];
  StopChoice group;
  strncpy(group.stop, server.arg("stop").c_str(), sizeof group.stop - 1);
  strncpy(group.name, server.arg("name").c_str(), sizeof group.name - 1);
  const char* error = nullptr;
  int n = p->options(group, credsFor(*gSettings, *p), deviceFetcher(), found, cap, &error);
  String out = choicesJson(found, n, n ? nullptr : error);
  delete[] found;
  server.send(200, "application/json", out);
}


void handleScan() {
  WiFi.scanDelete();
  WiFi.scanNetworks();
  server.send(200, "application/json", networksJson());
}

// "Check login" (POST agency + the provider's login fields, as typed; a blank
// secret means the saved one): asks the provider to log in now, on the
// tracker's own internet connection, and reports what happened.
void handleCheckLogin() {
  Provider* p = providerByKey(server.arg("agency").c_str());
  String out;
  if (!p || !p->canCheckLogin()) {
    server.send(400, "application/json", "{\"ok\":false,\"message\":\"Nothing to check for this system.\"}");
    return;
  }
  bool ok = false;
  static char msg[512];
  if (WiFi.status() != WL_CONNECTED) {
    snprintf(msg, sizeof msg,
             "The tracker isn't on the internet yet. Save your Wi-Fi first, then check from %s.local.", gHostName);
  } else {
    Settings s = *gSettings;
    for (int i = 0; i < server.args(); i++) {
      String k = server.argName(i);
      if (credFieldIndex(k.c_str()) >= 0) applyFormField(s, k.c_str(), server.arg(i).c_str());
    }
    ok = p->checkLogin(credsFor(s, *p), deviceFetcher(), msg, sizeof msg);
  }
  Serial.printf("check login %s: %s\n", p->key(), ok ? "ok" : msg);
  server.send(200, "application/json",
              String("{\"ok\":") + (ok ? "true" : "false") + ",\"message\":\"" + jsonEscape(msg) + "\"}");
}

void handleSave() {
  Settings s = *gSettings;
  // ssid before password (see applyFormField), then everything else.
  for (const char* k : {"ssid", "password"})
    if (server.hasArg(k)) applyFormField(s, k, server.arg(k).c_str());
  for (int i = 0; i < server.args(); i++) {
    String k = server.argName(i);
    if (k != "ssid" && k != "password" && k != "plain") applyFormField(s, k.c_str(), server.arg(i).c_str());
  }
  const char* err = validateSettings(s);
  if (err) {
    server.send(400, "text/html",
                String("<meta name=viewport content='width=device-width'><p style='font:18px system-ui'>") + err +
                    " <a href='/'>Back</a></p>");
    return;
  }
  *gSettings = s;
  saveSettings(s);
  gSaved = true;
  String name = htmlEscape(s.ssid);
  server.send(200, "text/html",
              "<meta name=viewport content='width=device-width,initial-scale=1'>"
              "<div style='font:18px/1.5 system-ui;max-width:420px;margin:40px auto;padding:0 16px'>"
              "<h2>Saved</h2><p>The tracker is restarting and joining <b>" + name +
              "</b>.</p><p>Later, change these settings at <b>http://" + String(gHostName) + ".local/</b> "
              "from a device on the same Wi-Fi.</p></div>");
}

void redirectToPortal() {
  server.sendHeader("Location", String("http://") + kApIp.toString() + "/", true);
  server.send(302, "text/plain", "");
}

void handleNotFound() {
  if (gSetupMode) redirectToPortal();  // captive portal: every unknown URL leads to setup
  else server.send(404, "text/plain", "Not found");
}

}  // namespace

void portalBegin(Settings& settings, bool setupMode, const char* apSsid, const char* apPassword) {
  gSettings = &settings;
  gSetupMode = setupMode;
  gSaved = false;

  if (setupMode) {
    WiFi.mode(WIFI_AP_STA);  // STA side lets the page scan for networks
    WiFi.softAPConfig(kApIp, kApIp, IPAddress(255, 255, 255, 0));
    WiFi.softAP(apSsid, apPassword);
    dns.setErrorReplyCode(DNSReplyCode::NoError);
    dns.start(53, "*", kApIp);
    WiFi.scanNetworks(true);  // async; ready by the time a phone opens the page
    // Phones and laptops probe these to detect a captive portal.
    for (const char* p : {"/generate_204", "/gen_204", "/hotspot-detect.html", "/library/test/success.html",
                          "/connecttest.txt", "/ncsi.txt", "/redirect", "/fwlink", "/canonical.html"})
      server.on(p, redirectToPortal);
  } else {
    // Zeroconf: http://<name>.local/, and listed as a web service by network browsers.
    if (MDNS.begin(gHostName)) {
      String instance = String("Train Tracker (") + gHostName + ")";
      MDNS.setInstanceName(instance);
      MDNS.addService("http", "tcp", 80);
      MDNS.addServiceTxt("http", "tcp", "path", "/");
      MDNS.addServiceTxt("http", "tcp", "product", "traintracker");
    }
  }
  server.on("/", HTTP_GET, handleRoot);
  server.on("/logo.svg", HTTP_GET, handleLogo);
  server.on("/api/config", HTTP_GET, handleConfig);
  server.on("/api/find", HTTP_GET, handleFind);
  server.on("/api/options", HTTP_GET, handleOptions);
  server.on("/api/scan", HTTP_GET, handleScan);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/api/check", HTTP_POST, handleCheckLogin);
  server.on("/api/update", HTTP_POST, [] {
    otaRequestInstall();
    server.send(200, "application/json", "{\"ok\":true}");
  });
  server.onNotFound(handleNotFound);
  server.begin();
  gRunning = true;
}

void portalLoop() {
  if (!gRunning) return;
  if (gSetupMode) dns.processNextRequest();
  server.handleClient();
}

void portalEnd() {
  if (!gRunning) return;
  server.stop();
  if (gSetupMode) {
    dns.stop();
    WiFi.softAPdisconnect(true);
  }
  gRunning = false;
}

bool portalSaved() { return gSaved; }

void portalSetHostName(const char* name) { snprintf(gHostName, sizeof gHostName, "%s", name); }

int portalSetupClients() { return gSetupMode ? WiFi.softAPgetStationNum() : 0; }
