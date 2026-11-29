#include "portal.h"

#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>

#include "config.h"
#include "feed.h"
#include "network.h"
#include "provider.h"
#include "settings.h"
#include "store.h"

namespace {

WebServer server(80);
DNSServer dns;
Settings* gSettings = nullptr;
bool gSetupMode = false;
bool gRunning = false;
bool gSaved = false;
const IPAddress kApIp(192, 168, 4, 1);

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
:root{--bg:#f4f5f7;--card:#fff;--ink:#1d2330;--muted:#5d6675;--line:#d6dae1;--accent:#0a7d3b}
@media (prefers-color-scheme:dark){:root{--bg:#14171c;--card:#1e232b;--ink:#e8ebf0;--muted:#9aa3b2;--line:#353c47;--accent:#3ccf78}}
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
<fieldset><legend>Train or bus</legend>
<div class="row"><div><label for="city">City</label><select id="city"></select></div>
<div style="flex:2"><label for="agency">Transit</label><select id="agency" name="agency"></select></div></div>
<div class="hint" id="agencyhint"></div>
<div id="creds"></div>
<div id="tt">
<label for="line">Line</label><select id="line"></select>
<label for="stop">Station</label><select id="stop"></select>
<label class="radio"><input type="radio" name="dir" value="in"><span><span id="inlabel">Toward the city</span><small id="indest"></small></span></label>
<label class="radio"><input type="radio" name="dir" value="out"><span><span id="outlabel">Away from the city</span><small id="outdest"></small></span></label>
</div>
<div id="srch" style="display:none">
<div class="hint" id="current"></div>
<label for="q">Find a stop</label>
<div class="row"><div style="flex:3"><input id="q" autocomplete="off"></div><div><button type="button" id="go">Search</button></div></div>
<select id="results" style="display:none;margin-top:8px"></select>
<select id="choices" style="display:none;margin-top:8px"></select>
<div class="hint" id="found"></div>
</div>
<input type="hidden" name="stop" id="hstop"><input type="hidden" name="stop_name" id="hname">
<input type="hidden" name="route" id="hroute"><input type="hidden" name="dirf" id="hdir">
</fieldset>
<fieldset><legend>When to leave</legend>
<div class="hint" style="margin-top:0">All in minutes before the train leaves (the ring: minutes behind schedule, 0 = off).</div>
<div class="row"><div><label for="lf">Best time to leave: from</label><input id="lf" name="leave_from" type="number" min="1" max="90"></div>
<div><label for="lt">to</label><input id="lt" name="leave_to" type="number" min="1" max="120"></div></div>
<label for="tl">Too late under (skip to the next train)</label><input id="tl" name="too_late" type="number" min="0" max="90">
<div class="row"><div><label for="gr">"Get ready" starting at</label><input id="gr" name="get_ready" type="number" min="1" max="180"></div>
<div><label for="lr">Yellow ring if late by</label><input id="lr" name="late_ring" type="number" min="0" max="60"></div></div>
<div class="timeline" id="bar"></div>
<div class="hint" id="summary"></div>
</fieldset>
<button type="submit">Save</button>
</form></main>
<script>
const $=id=>document.getElementById(id);let D,S,first=true;
function opt(sel,v,t,on){const o=document.createElement('option');o.value=v;o.textContent=t;if(on)o.selected=true;sel.appendChild(o);return o}
function nets(list,cur){const s=$('net');s.innerHTML='';let found=false;
 list.forEach(n=>{const on=n.ssid===cur;found=found||on;opt(s,n.ssid,n.ssid+(n.secure?'':' (open)'),on)});
 if(cur&&!found)opt(s,cur,cur+' (saved)',true);opt(s,'','Other network...',!list.length&&!cur);pickNet()}
function pickNet(){const v=$('net').value;$('ssid').style.display=v?'none':'block';if(v)$('ssid').value=v;
 const keep=D.cfg.hasPassword&&v===D.cfg.ssid;$('pw').placeholder=keep?'(unchanged)':'';$('pwhint').textContent=keep?'Leave blank to keep the saved password.':''}
function prov(){return D.providers.find(p=>p.key===$('agency').value)}
function cities(){const c=$('city').value,s=$('agency');s.innerHTML='';
 D.providers.filter(p=>p.city===c).forEach(p=>opt(s,p.key,p.name,p.key===D.cfg.agency));agency()}
function creds(p){const box=$('creds');box.innerHTML='';
 p.creds.forEach(f=>{const l=document.createElement('label');l.textContent=f.label;const i=document.createElement('input');
  i.name=f.key;i.autocomplete='off';i.maxLength=63;if(f.secret){i.type='password';if(f.has)i.placeholder='(unchanged)'}else i.value=f.value||'';
  box.appendChild(l);box.appendChild(i)})}
let pick=null;
function agency(){const p=prov(),same=p.key===D.cfg.agency;creds(p);pick=null;
 const missing=p.creds.some(f=>f.required&&!f.has&&!f.value);
 $('tt').style.display=p.timetable?'block':'none';$('srch').style.display=p.timetable?'none':'block';
 if(p.timetable){
  $('agencyhint').textContent=missing?'Add your login below for live data; without it, the built-in timetable is used.':'';
  fetch('/api/stations?agency='+p.key).then(r=>r.json()).then(d=>{S=d;const keep=first&&same;
   $('line').innerHTML='';opt($('line'),'','Any line',keep&&D.cfg.route==='');
   d.lines.forEach(l=>opt($('line'),l[0],l[1],keep&&l[0]===D.cfg.route));
   $('inlabel').textContent='Toward '+d.hub;$('outlabel').textContent='Away from '+d.hub;
   stations(keep?D.cfg.stop:'');first=false})  // another railroad: its own ids, start from its first station
 }else{
  first=false;$('q').placeholder=p.search;$('results').style.display=$('choices').style.display='none';$('found').textContent='';
  $('current').textContent=same&&D.cfg.stop?'Now showing: '+D.cfg.stopName+(D.cfg.route?' ('+D.cfg.route+')':'')+'. Search to change it.':'';
  $('agencyhint').textContent=D.online?'Departures come live from the internet.':
   'Stop search needs the internet: save your Wi-Fi first, then pick the stop at http://traintracker.local/';
 }}
function stations(want){const li=$('line').selectedIndex-1,s=$('stop'),cur=want===undefined?s.value:want;s.innerHTML='';
 S.stations.forEach(x=>{if(li<0||x[2]&(1<<li))opt(s,x[0],x[1],x[0]===cur)});dirs()}
function dirs(){const q='agency='+$('agency').value+'&stop='+encodeURIComponent($('stop').value)+'&route='+encodeURIComponent($('line').value);
 fetch('/api/directions?'+q).then(r=>r.json()).then(d=>{$('indest').textContent=d.in.length?'to '+d.in.join(', '):'no trains';
  $('outdest').textContent=d.out.length?'to '+d.out.join(', '):'no trains'})}
function list(sel,items,first){sel.innerHTML='';opt(sel,'',first,true);items.forEach((x,i)=>opt(sel,i,x.label,false));sel.style.display=items.length?'block':'none'}
let R=[],C=[];
function search(){const q=$('q').value.trim();if(!q)return;$('found').textContent='Searching...';pick=null;$('choices').style.display='none';
 fetch('/api/search?agency='+$('agency').value+'&q='+encodeURIComponent(q)).then(r=>r.json()).then(d=>{R=d.results||[];
  $('found').textContent=d.error?(d.error==='offline'?'The tracker is not online yet: save your Wi-Fi first.':'Nothing found ('+d.error+').'):'';
  list($('results'),R,R.length+' found: pick one')})}
function chosen(c){pick=c;$('found').textContent='Selected: '+c.name+(c.label&&c.label!==c.name?' — '+c.label:'')}
$('results').onchange=(()=>{const r=R[$('results').value];if(!r)return;
 if(!r.group){chosen(r);$('choices').style.display='none';return}
 $('found').textContent='Loading...';
 fetch('/api/options?agency='+$('agency').value+'&stop='+encodeURIComponent(r.stop)+'&name='+encodeURIComponent(r.name)).then(x=>x.json()).then(d=>{
  C=d.results||[];$('found').textContent=d.error?'Could not load ('+d.error+').':'';list($('choices'),C,'Platform, direction or side of the road')})});
$('choices').onchange=()=>{const c=C[$('choices').value];if(c&&c.group){$('results').value='';R=[c];$('results').innerHTML='';
  opt($('results'),0,c.label,true);$('results').onchange()}else if(c)chosen(c)};
$('go').onclick=search;$('q').onkeydown=e=>{if(e.key==='Enter'){e.preventDefault();search()}};
function legend(){const v=id=>Math.max(0,parseInt($(id).value)||0);
 const lf=Math.max(1,v('lf')),lt=Math.max(lf,v('lt')),tl=Math.min(v('tl'),lf),gr=Math.max(lt,v('gr')),lr=v('lr'),d='–';
 const segs=[['skip','Skip','<'+tl,0,tl],['r','Run!',tl+d+(lf-1),tl,lf],['g','Leave',lf+d+lt,lf,lt+1],
  ['b1','Ready',(lt+1)+d+gr,lt+1,gr+1],['b2','Relax',(gr+1)+'+',gr+1,gr+11]];
 $('bar').innerHTML=segs.filter(s=>s[4]>s[3]).map(s=>'<span class="'+s[0]+'" style="flex:'+(s[4]-s[3])+'"><b>'+s[1]+'</b>'+s[2]+'</span>').join('');
 $('summary').textContent='Green means leave now: '+lf+d+lt+' minutes before the train. Trains under '+tl+' minutes are skipped; '+
  'while a train is red the screen names the next one. '+(lr?'A yellow ring means a train is '+lr+'+ minutes late.':'No late-train ring.')}
fetch('/api/config').then(r=>r.json()).then(d=>{D=d;const c=d.cfg;
 const city=(d.providers.find(p=>p.key===c.agency)||d.providers[0]).city;
 d.cities.forEach(x=>opt($('city'),x[0],x[1],x[0]===city));cities();
 document.querySelector('input[name=dir][value='+(c.inbound?'in':'out')+']').checked=true;
 $('tl').value=c.tooLate;$('lf').value=c.leaveFrom;$('lt').value=c.leaveTo;$('gr').value=c.getReady;$('lr').value=c.lateRing;legend();nets(d.networks,c.ssid);
 if(!d.networks.length)$('rescan').click()});  // first scan may still be running
$('net').onchange=pickNet;$('city').onchange=cities;$('agency').onchange=agency;$('line').onchange=()=>stations();$('stop').onchange=dirs;
['tl','lf','lt','gr','lr'].forEach(id=>$(id).oninput=legend);
$('rescan').onclick=()=>{const was=$('net').value,typed=$('ssid').value;$('rescan').textContent='Scanning...';
 fetch('/api/scan').then(r=>r.json()).then(l=>{nets(l,was||D.cfg.ssid);if(!was){$('net').value='';pickNet();$('ssid').value=typed}
 $('rescan').textContent='Scan again'})};
$('f').onsubmit=()=>{if($('net').value)$('ssid').value=$('net').value;const p=prov(),c=D.cfg,same=p.key===c.agency;
 if(p.timetable){$('hstop').value=$('stop').value;$('hroute').value=$('line').value;$('hname').value='';$('hdir').value=''}
 else if(pick){$('hstop').value=pick.stop;$('hname').value=pick.name;$('hroute').value=pick.route;$('hdir').value=pick.dir}
 else{$('hstop').value=same?c.stop:'';$('hname').value=same?c.stopName:'';$('hroute').value=same?c.route:'';$('hdir').value=same?c.dirf:''}
 return true};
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

void handleConfig() {
  const Settings& s = *gSettings;
  String out;
  out.reserve(2500);
  out += "{\"cfg\":{\"ssid\":\"" + jsonEscape(s.ssid) + "\",\"hasPassword\":" + (s.password[0] ? "true" : "false") +
         ",\"agency\":\"" + jsonEscape(s.query.agency) + "\",\"stop\":\"" + jsonEscape(s.query.stop) +
         "\",\"stopName\":\"" + jsonEscape(s.query.stopName) + "\",\"route\":\"" + jsonEscape(s.query.route) +
         "\",\"dirf\":\"" + jsonEscape(s.query.dir) + "\",\"inbound\":" + (s.query.inbound ? "true" : "false") +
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
    out += "{\"key\":\"" + String(p.key()) + "\",\"name\":\"" + jsonEscape(p.name()) + "\",\"city\":\"" + p.cityKey() +
           "\",\"timetable\":" + (p.timetable() ? "true" : "false") + ",\"search\":\"" +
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
         ",\"networks\":" + networksJson() + "}";
  server.send(200, "application/json", out);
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

// Search providers: /api/search?agency=tfl&q=oxford -> stops; /api/options?agency=&stop=&name= -> platforms.
void handleSearchOrOptions(bool options) {
  Provider* p = providerByKey(server.arg("agency").c_str());
  if (!p || !p->searchHint()) {
    server.send(404, "application/json", "{\"error\":\"not searchable\",\"results\":[]}");
    return;
  }
  if (WiFi.status() != WL_CONNECTED) {  // setup network only: no internet yet
    server.send(200, "application/json", "{\"error\":\"offline\",\"results\":[]}");
    return;
  }
  const int cap = 80;
  StopChoice* found = new StopChoice[cap];  // ~20 KB, only while searching
  const char* error = nullptr;
  int n;
  if (options) {
    StopChoice group;
    strncpy(group.stop, server.arg("stop").c_str(), sizeof group.stop - 1);
    strncpy(group.name, server.arg("name").c_str(), sizeof group.name - 1);
    n = p->options(group, credsFor(*gSettings, *p), deviceFetcher(), found, cap, &error);
  } else {
    n = p->search(server.arg("q").c_str(), credsFor(*gSettings, *p), deviceFetcher(), found, cap, &error);
  }
  String out = choicesJson(found, n, n ? nullptr : error);
  delete[] found;
  server.send(200, "application/json", out);
}
void handleSearch() { handleSearchOrOptions(false); }
void handleOptions() { handleSearchOrOptions(true); }

// Lines and stations of one railroad: {"hub":"NYC","lines":[[id,name]],"stations":[[id,name,lineMask]]}
void handleStations() {
  const NetData* net = agencyByKey(server.arg("agency").c_str());
  if (!net) {
    server.send(404, "application/json", "{}");
    return;
  }
  String out;
  out.reserve(6000);
  out += "{\"hub\":\"" + jsonEscape(net->hubName) + "\",\"lines\":[";
  for (int i = 0; i < net->numLines; i++) {
    if (i) out += ',';
    out += "[\"" + jsonEscape(net->lines[i].id) + "\",\"" + jsonEscape(net->lines[i].name) + "\"]";
  }
  out += "],\"stations\":[";
  for (int i = 0; i < net->numStations; i++) {
    if (i) out += ',';
    out += "[\"" + jsonEscape(net->stations[i].id) + "\",\"" + jsonEscape(net->stations[i].name) + "\"," +
           String(net->stations[i].lines) + "]";
  }
  out += "]}";
  server.send(200, "application/json", out);
}

// Where trains from a station go each way: {"in":["Grand Central"],"out":["Croton-Harmon",...]}
void handleDirections() {
  Query q;
  strncpy(q.agency, server.arg("agency").c_str(), sizeof q.agency - 1);
  strncpy(q.stop, server.arg("stop").c_str(), sizeof q.stop - 1);
  strncpy(q.route, server.arg("route").c_str(), sizeof q.route - 1);
  Resolved r = resolve(q);
  String out = "{";
  for (int dir = 1; dir >= 0; dir--) {
    out += dir ? "\"in\":[" : ",\"out\":[";
    int dest[3];
    int n = commonDestinations(r, dir, dest, 3);
    for (int i = 0; i < n; i++) {
      if (i) out += ',';
      out += "\"" + jsonEscape(r.net->stations[dest[i]].name) + "\"";
    }
    out += "]";
  }
  out += "}";
  server.send(200, "application/json", out);
}

void handleScan() {
  WiFi.scanDelete();
  WiFi.scanNetworks();
  server.send(200, "application/json", networksJson());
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
              "</b>.</p><p>Later, change these settings at <b>http://" MDNS_NAME ".local/</b> "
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
    if (MDNS.begin(MDNS_NAME)) MDNS.addService("http", "tcp", 80);
  }
  server.on("/", HTTP_GET, handleRoot);
  server.on("/logo.svg", HTTP_GET, handleLogo);
  server.on("/api/config", HTTP_GET, handleConfig);
  server.on("/api/stations", HTTP_GET, handleStations);
  server.on("/api/directions", HTTP_GET, handleDirections);
  server.on("/api/search", HTTP_GET, handleSearch);
  server.on("/api/options", HTTP_GET, handleOptions);
  server.on("/api/scan", HTTP_GET, handleScan);
  server.on("/save", HTTP_POST, handleSave);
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

int portalSetupClients() { return gSetupMode ? WiFi.softAPgetStationNum() : 0; }
