#include "portal.h"

#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>

#include "config.h"
#include "network.h"
#include "store.h"

namespace {

WebServer server(80);
DNSServer dns;
Settings* gSettings = nullptr;
bool gSetupMode = false;
bool gRunning = false;
bool gSaved = false;
const IPAddress kApIp(192, 168, 4, 1);

const char kPage[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Train Tracker setup</title>
<style>
:root{--bg:#f4f5f7;--card:#fff;--ink:#1d2330;--muted:#5d6675;--line:#d6dae1;--accent:#0a7d3b}
@media (prefers-color-scheme:dark){:root{--bg:#14171c;--card:#1e232b;--ink:#e8ebf0;--muted:#9aa3b2;--line:#353c47;--accent:#3ccf78}}
*{box-sizing:border-box}body{margin:0;font:16px/1.4 system-ui,-apple-system,Segoe UI,Roboto,sans-serif;background:var(--bg);color:var(--ink)}
main{max-width:480px;margin:0 auto;padding:16px}h1{font-size:22px;margin:8px 0 4px}p.sub{margin:0 0 16px;color:var(--muted)}
fieldset{border:1px solid var(--line);border-radius:12px;background:var(--card);margin:0 0 16px;padding:12px 14px 14px}
legend{font-weight:600;padding:0 6px}label{display:block;margin:10px 0 4px;font-size:14px;color:var(--muted)}
input,select{width:100%;font:inherit;padding:10px;border:1px solid var(--line);border-radius:8px;background:var(--bg);color:var(--ink)}
.row{display:flex;gap:12px}.row>div{flex:1}.radio{display:flex;gap:8px;align-items:center;margin:8px 0;color:var(--ink);font-size:16px}
.radio input{width:auto}button{width:100%;font:inherit;font-weight:600;padding:12px;border:0;border-radius:10px;background:var(--accent);color:#fff}
button.link{background:none;color:var(--accent);width:auto;padding:4px 0;font-weight:500}
.hint{font-size:13px;color:var(--muted);margin-top:6px}
.bands{display:flex;margin-top:12px;border-radius:8px;overflow:hidden;font-size:13px;font-weight:600;color:#fff;text-align:center}
.bands span{flex:1;padding:6px 2px}.r{background:#d21414}.g{background:#00be46}.b{background:linear-gradient(90deg,#146eeb,#282896)}
</style></head><body><main>
<h1>Train Tracker</h1><p class="sub">Pick your Wi-Fi and the train to watch.</p>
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
<fieldset><legend>Train</legend>
<label for="line">Line</label><select id="line" name="route"></select>
<label for="stop">Station</label><select id="stop" name="stop"></select>
<label class="radio"><input type="radio" name="dir" value="in"> Toward NYC (Grand Central)</label>
<label class="radio"><input type="radio" name="dir" value="out"> Away from NYC</label>
</fieldset>
<fieldset><legend>Colors</legend>
<div class="row"><div><label for="red">Red at or under</label><input id="red" name="red" type="number" min="0" max="60"></div>
<div><label for="green">Green up to</label><input id="green" name="green" type="number" min="1" max="90"></div></div>
<label for="min">Hide trains leaving in under</label><input id="min" name="min" type="number" min="0" max="30">
<div class="bands"><span class="r" id="lr"></span><span class="g" id="lg"></span><span class="b" id="lb"></span></div>
<div class="hint">Minutes until the train leaves. Set red to the time it takes you to get to the platform: green means leave now.</div>
</fieldset>
<button type="submit">Save</button>
</form></main>
<script>
const $=id=>document.getElementById(id);let D;
function opt(sel,v,t,on){const o=document.createElement('option');o.value=v;o.textContent=t;if(on)o.selected=true;sel.appendChild(o)}
function nets(list,cur){const s=$('net');s.innerHTML='';let found=false;
 list.forEach(n=>{const on=n.ssid===cur;found=found||on;opt(s,n.ssid,n.ssid+(n.secure?'':' (open)'),on)});
 if(cur&&!found)opt(s,cur,cur+' (saved)',true);opt(s,'','Other network...',!list.length&&!cur);pickNet()}
function pickNet(){const v=$('net').value;$('ssid').style.display=v?'none':'block';if(v)$('ssid').value=v;
 const keep=D.cfg.hasPassword&&v===D.cfg.ssid;$('pw').placeholder=keep?'(unchanged)':'';$('pwhint').textContent=keep?'Leave blank to keep the saved password.':''}
function stations(){const r=+$('line').value,s=$('stop'),cur=+(s.value||D.cfg.stop);s.innerHTML='';
 D.stations.forEach(x=>{if(!r||x[2]&(1<<(r-1)))opt(s,x[0],x[1],x[0]===cur)})}
fetch('/api/config').then(r=>r.json()).then(d=>{D=d;const c=d.cfg;
 opt($('line'),0,'Any line',c.route===0);d.lines.forEach(l=>opt($('line'),l[0],l[1],l[0]===c.route));stations();
 document.querySelector('input[name=dir][value='+(c.inbound?'in':'out')+']').checked=true;
 $('red').value=c.red;$('green').value=c.green;$('min').value=c.min;legend();nets(d.networks,c.ssid);
 if(!d.networks.length)$('rescan').click()});  // first scan may still be running
function legend(){const r=+$('red').value,g=Math.max(+$('green').value,r+1);
 $('lr').textContent='\u2264 '+r+' min';$('lg').textContent=(r+1)+'\u2013'+g;$('lb').textContent=(g+1)+'+'}
$('net').onchange=pickNet;$('line').onchange=stations;$('red').oninput=$('green').oninput=legend;
$('rescan').onclick=()=>{const was=$('net').value,typed=$('ssid').value;$('rescan').textContent='Scanning...';
 fetch('/api/scan').then(r=>r.json()).then(l=>{nets(l,was||D.cfg.ssid);if(!was){$('net').value='';pickNet();$('ssid').value=typed}
 $('rescan').textContent='Scan again'})};
$('f').onsubmit=()=>{if($('net').value)$('ssid').value=$('net').value;return true};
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

void handleConfig() {
  const Settings& s = *gSettings;
  String out;
  out.reserve(5000);
  out += "{\"cfg\":{\"ssid\":\"" + jsonEscape(s.ssid) + "\",\"hasPassword\":" + (s.password[0] ? "true" : "false") +
         ",\"stop\":" + s.query.originStop + ",\"route\":" + s.query.route +
         ",\"inbound\":" + (s.query.inbound ? "true" : "false") + ",\"red\":" + s.bands.red + ",\"green\":" + s.bands.green +
         ",\"min\":" + s.minMinutes + "},\"lines\":[";
  for (int i = 0; i < numLines(); i++) {
    if (i) out += ',';
    out += "[" + String(lineRouteId(i)) + ",\"" + jsonEscape(lineName(i)) + "\"]";
  }
  out += "],\"stations\":[";
  for (int i = 0; i < numStations(); i++) {
    StationInfo st = stationAt(i);
    if (i) out += ',';
    out += "[" + String(st.stopId) + ",\"" + jsonEscape(st.name) + "\"," + st.lines + "]";
  }
  out += "],\"networks\":" + networksJson() + "}";
  server.send(200, "application/json", out);
}

void handleScan() {
  WiFi.scanDelete();
  WiFi.scanNetworks();
  server.send(200, "application/json", networksJson());
}

void handleSave() {
  Settings s = *gSettings;
  // ssid before password (see applyFormField).
  static const char* const kOrder[] = {"ssid", "password", "stop", "route", "dir", "red", "green", "min"};
  for (const char* k : kOrder)
    if (server.hasArg(k)) applyFormField(s, k, server.arg(k).c_str());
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
  server.on("/api/config", HTTP_GET, handleConfig);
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
