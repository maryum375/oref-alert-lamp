#include "portal.h"

#include <ArduinoJson.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <WiFi.h>

#include "alerts.h"
#include "areas_data.h"
#include "led.h"
#include "log.h"
#include "ota.h"
#include "settings.h"
#include "version.h"
#include "web_ui.h"

namespace {

DNSServer dns;
WebServer web(80);        // configuration portal
WebServer runtimeWeb(80); // status/settings UI while running on WiFi
// The same zero-arg handlers are registered on BOTH servers (so /settings,
// /dev and the live log also answer while the lamp is running); they reply
// on g_srv, the server that is currently dispatching. tick()/runtimeTick()
// and the registration helpers re-point it before use.
WebServer* g_srv = &web;
bool running = false;
bool runtimeOn = false;

const char* AP_SSID = "Homefront-Alert-Lamp";
IPAddress apIP(192, 168, 4, 1);

// Log tags (see log.h)
const char* TAG = "portal";
const char* TAG_WEB = "web";

String jsonEscape(const String& s) {
  String out;
  out.reserve(s.length() + 4);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') { out += '\\'; out += c; }
    else if ((uint8_t)c < 0x20) { out += ' '; }
    else out += c;
  }
  return out;
}

// WebServer handles ONE client at a time and, while waiting for the first
// request bytes, holds it for HTTP_MAX_DATA_WAIT (5 s) — long enough to stall
// every other connection. Browsers routinely open parallel sockets that send
// nothing for a while (preconnect), which used to make the page "hang forever".
// Close such idle sockets after a short grace period instead.
void dropIdleClient(WebServer& srv, uint32_t& idleSince) {
  NetworkClient& c = srv.client();
  if (c.connected() && c.available() == 0) {
    if (!idleSince) idleSince = millis();
    else if (millis() - idleSince > 500) {  // real requests arrive in ~1-5 ms
      c.stop();
      idleSince = 0;
    }
  } else {
    idleSince = 0;
  }
}

// ──────────────────────────────────────────────
// Routes
// ──────────────────────────────────────────────

void handleAreas() {
  // Stream from flash in chunks: the full list is about 33 KB.
  (*g_srv).setContentLength(CONTENT_LENGTH_UNKNOWN);
  (*g_srv).send(200, "application/json; charset=utf-8", "");
  String buf;
  buf.reserve(1400);
  buf = "{\"d\":[";
  for (int i = 0; i < AREAS_DISTRICT_COUNT; i++) {
    if (i) buf += ',';
    buf += '"' + jsonEscape(AREAS_DISTRICTS[i]) + '"';
    if (buf.length() > 1200) { (*g_srv).sendContent(buf); buf = ""; }
  }
  buf += "],\"a\":[";
  for (int i = 0; i < AREAS_COUNT; i++) {
    if (i) buf += ',';
    buf += '[' + String(AREAS[i].district) + ",\"" + jsonEscape(AREAS[i].label) + "\"]";
    if (buf.length() > 1200) { (*g_srv).sendContent(buf); buf = ""; }
  }
  buf += "]}";
  (*g_srv).sendContent(buf);
  (*g_srv).sendContent("");
}

// Asynchronous: a blocking scan would stop alert polling for several seconds.
// 202 = still scanning, ask again.
void handleScan() {
  int n = WiFi.scanComplete();
  if (n < 0) {
    if (n == WIFI_SCAN_FAILED) WiFi.scanNetworks(true, true);
    (*g_srv).send(202, "application/json", "{\"scanning\":true}");
    return;
  }
  JsonDocument doc;
  JsonArray arr = doc.to<JsonArray>();
  for (int i = 0; i < n && i < 40; i++) {
    JsonObject o = arr.add<JsonObject>();
    o["ssid"] = WiFi.SSID(i);
    o["rssi"] = WiFi.RSSI(i);
    o["sec"] = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
  }
  WiFi.scanDelete();
  String out;
  serializeJson(doc, out);
  (*g_srv).send(200, "application/json; charset=utf-8", out);
}

String buildStatusJson();

void handleStatus() {
  (*g_srv).send(200, "application/json; charset=utf-8", buildStatusJson());
}

String buildStatusJson() {
  JsonDocument doc;
  doc["version"] = FW_VERSION;
  doc["ssid"] = g_settings.ssid;
  doc["hasPass"] = g_settings.pass.length() > 0;
  doc["led_pin"] = g_settings.ledPin;
  doc["led_count"] = g_settings.ledCount;
  doc["led_bri"] = g_settings.ledBri;
  doc["update_interval"] = g_settings.updateIntervalSec;
  doc["log_level"] = g_settings.logLevel;
  doc["heap"] = ESP.getFreeHeap();
  doc["uptime_s"] = millis() / 1000;

  doc["mode"] = running ? "portal" : "run";
  doc["complete"] = g_settings.isComplete();
  doc["has_areas"] = g_settings.hasAreas();
  doc["sta_ssid"] = WiFi.SSID();
  auto put = [&doc](const char* key, const std::vector<String>& v) {
    JsonArray arr = doc[key].to<JsonArray>();
    for (const String& a : v) arr.add(a);
  };
  put("region_p", g_settings.regionP);
  put("region_s", g_settings.regionS);
  put("excluded", g_settings.excluded);

  JsonArray p = doc["primary"].to<JsonArray>();
  for (const String& a : g_settings.primary) p.add(a);
  JsonArray s = doc["secondary"].to<JsonArray>();
  for (const String& a : g_settings.secondary) s.add(a);

  doc["wifi_status"] = (int)WiFi.status();
  doc["ip"] = WiFi.localIP().toString();
  doc["rssi"] = WiFi.RSSI();

  String a = alerts::status();
  JsonDocument ad;
  if (!deserializeJson(ad, a)) doc["alerts"] = ad.as<JsonVariant>();

  String o = ota::status();
  JsonDocument od;
  if (!deserializeJson(od, o)) doc["ota"] = od.as<JsonVariant>();

  String out;
  serializeJson(doc, out);
  return out;
}

// ── step 1: join a WiFi network (test only – nothing is persisted here) ──
void handleConnect() {
  String ssid = (*g_srv).arg("ssid");
  ssid.trim();
  String pass = (*g_srv).arg("pass");
  if (!ssid.length()) {
    (*g_srv).send(400, "text/plain; charset=utf-8", "חסר שם רשת");
    return;
  }
  // Empty password for the already-configured network → reuse the stored one
  // (the password fields are never pre-filled in the UI).
  if (!pass.length() && (*g_srv).arg("clearpass") != "1" && ssid == g_settings.ssid)
    pass = g_settings.pass;
  LOGI(TAG, "trying to join '" + ssid + "' …");
  WiFi.mode(WIFI_AP_STA);  // the AP stays up so the page keeps answering
  WiFi.begin(ssid.c_str(), pass.c_str());
  (*g_srv).send(200, "application/json; charset=utf-8", "{\"ok\":true}");
}

bool readList(JsonDocument& doc, const char* key, std::vector<String>& out) {
  if (!doc[key].is<JsonArray>()) return false;
  out.clear();
  for (JsonVariant v : doc[key].as<JsonArray>()) {
    String s = v.as<String>();
    if (s.indexOf('\n') >= 0) return false;  // the storage separator
    if (s.length()) out.push_back(s);
  }
  return true;
}

// Replaces the whole selection; a malformed body changes nothing.
bool applyAreas(const String& json) {
  JsonDocument doc;
  std::vector<String> p, s, rp, rs, x;
  if (deserializeJson(doc, json)) return false;
  if (!readList(doc, "p", p) || !readList(doc, "s", s) || !readList(doc, "rp", rp) ||
      !readList(doc, "rs", rs) || !readList(doc, "x", x)) return false;
  g_settings.primary = p;
  g_settings.secondary = s;
  g_settings.regionP = rp;
  g_settings.regionS = rs;
  g_settings.excluded = x;
  return true;
}

// Returns false (and explains) when the request must be refused.
bool applyWifi() {
  String ssid = (*g_srv).arg("ssid");
  ssid.trim();
  String pass = (*g_srv).arg("pass");
  bool open = (*g_srv).arg("clearpass") == "1";
  if (!ssid.length()) ssid = g_settings.ssid;
  if (!ssid.length()) {
    (*g_srv).send(400, "text/plain; charset=utf-8", "חסר שם רשת");
    return false;
  }
  // An empty password keeps the stored one, but only for the same network.
  if (!pass.length() && !open && ssid != g_settings.ssid) {
    (*g_srv).send(400, "text/plain; charset=utf-8", "חסרה סיסמה");
    return false;
  }
  g_settings.ssid = ssid;
  if (pass.length()) g_settings.pass = pass;
  else if (open) g_settings.pass = "";
  return true;
}

// Persist, or put the previous settings back and report the failure.
bool saveOrRevert(const Settings& old) {
  if (cfg::save()) {
    LOGI(TAG, "saved: " + cfg::dump());
    return true;
  }
  g_settings = old;
  bool restored = cfg::save();
  LOGE(TAG, String("save FAILED, previous settings ") + (restored ? "restored" : "NOT fully restored"));
  (*g_srv).send(507, "text/plain; charset=utf-8",
                restored ? "השמירה נכשלה: הבחירה גדולה מדי. נסו לבחור מחוזות שלמים."
                         : "השמירה נכשלה. בדקו את ההגדרות.");
  return false;
}

const char* RESTART_HTML =
    "<!DOCTYPE html><html lang='he'><head><meta charset='utf-8'></head>"
    "<body dir='rtl' style='font-family:sans-serif;padding:30px'>"
    "<h3>ההגדרות נשמרו</h3><p>המכשיר מפעיל מחדש ומתחבר לרשת…</p></body></html>";

// ── initial setup finish: WiFi + areas → save and reboot into normal mode ──
void handleSave() {
  Settings old = g_settings;
  if (!applyWifi()) return;
  if (!applyAreas((*g_srv).arg("areas"))) {
    g_settings = old;
    (*g_srv).send(400, "text/plain; charset=utf-8", "רשימת האזורים אינה תקינה");
    return;
  }
  if (!saveOrRevert(old)) return;
  (*g_srv).send(200, "text/html; charset=utf-8", RESTART_HTML);
  delay(700);
  ESP.restart();
}

// ── settings › networking: persist new credentials and reboot to apply ──
void handleSaveNet() {
  Settings old = g_settings;
  if (!applyWifi() || !saveOrRevert(old)) return;
  (*g_srv).send(200, "text/html; charset=utf-8", RESTART_HTML);
  delay(700);
  ESP.restart();
}

// ── settings › areas: persist and apply live (matching reads the settings directly) ──
void handleSaveAreas() {
  Settings old = g_settings;
  if (!applyAreas((*g_srv).arg("areas"))) {
    (*g_srv).send(400, "text/plain; charset=utf-8", "רשימת האזורים אינה תקינה");
    return;
  }
  if (!saveOrRevert(old)) return;
  (*g_srv).send(200, "text/plain; charset=utf-8", "נשמר");
}

// ── settings › LED: brightness, applied live ──
void handleSaveLed() {
  Settings old = g_settings;
  if (!(*g_srv).arg("bri").length()) {
    (*g_srv).send(400, "text/plain; charset=utf-8", "חסרה בהירות");
    return;
  }
  g_settings.ledBri = constrain((*g_srv).arg("bri").toInt(), 1, 100);
  if (!saveOrRevert(old)) return;
  led::begin(g_settings.ledPin, g_settings.ledCount, g_settings.ledBri);
  (*g_srv).send(200, "text/plain; charset=utf-8", "נשמר");
}

// ── dev page: hardware + update-interval + log-level settings, applied live ──
// Uses (*g_srv) instead of the global `web` so it works on whichever server
// is currently active (portal or runtime).
void handleSaveDev() {
  Settings old = g_settings;
  if ((*g_srv).arg("pin").length()) g_settings.ledPin = constrain((*g_srv).arg("pin").toInt(), 0, 48);
  if ((*g_srv).arg("count").length()) g_settings.ledCount = constrain((*g_srv).arg("count").toInt(), 1, 1024);
  if ((*g_srv).arg("bri").length()) g_settings.ledBri = constrain((*g_srv).arg("bri").toInt(), 1, 100);
  if ((*g_srv).arg("upd_int").length()) {
    int secs = constrain((*g_srv).arg("upd_int").toInt(), 0, 86400);
    if (secs > 0 && secs < 60) secs = 60;  // GitHub rate limit: 60 calls/hour
    g_settings.updateIntervalSec = secs;
  }
  if ((*g_srv).arg("loglevel").length()) {
    g_settings.logLevel = constrain((*g_srv).arg("loglevel").toInt(), 0, 3);
  }
  if (!saveOrRevert(old)) return;
  logger::setLevel((logger::Level)g_settings.logLevel);
  led::begin(g_settings.ledPin, g_settings.ledCount, g_settings.ledBri);
  LOGI(TAG, "dev settings saved: " + cfg::dump());
  (*g_srv).send(200, "text/plain; charset=utf-8", "נשמר");
}

// ── dev page: alert simulation through the real matching code ──
void handleSim() {
  String m = (*g_srv).arg("m");
  if (m == "p") alerts::simulatePrimary();
  else if (m == "s") alerts::simulateSecondary();
  else alerts::clearSimulation();
  (*g_srv).send(200, "application/json", "{\"ok\":true}");
}

// ── dev page: reboot ──
void handleRestart() {
  (*g_srv).send(200, "text/plain; charset=utf-8", "restarting");
  delay(300);
  ESP.restart();
}

// ── dev page: live log – lines captured since ?since=N (0/absent = all) ──
void handleLogsJson() {
  uint32_t since = (*g_srv).hasArg("since") ? (uint32_t)(*g_srv).arg("since").toInt() : 0;
  String out;
  uint32_t dropped = 0;
  logger::since(since, out, dropped);
  (*g_srv).send(200, "application/json; charset=utf-8", out);
}

// ── dev page: live log – download the whole buffer as a text file ──
void handleLogsTxt() {
  String out;
  logger::toText(out);
  (*g_srv).sendHeader("Content-Disposition", "attachment; filename=alert-lamp.log");
  (*g_srv).send(200, "text/plain; charset=utf-8", out);
}

// ── dev page: live log – drop every captured line ──
void handleLogClear() {
  logger::clear();
  (*g_srv).send(200, "application/json; charset=utf-8", "{\"ok\":true}");
}

void handleTestFor(WebServer& srv) {
  // Apply whatever is currently typed in the LED fields, so wiring can be
  // tested before (or without) saving and rebooting.
  if (srv.hasArg("pin") && srv.hasArg("count") && srv.hasArg("bri")) {
    int pin = constrain(srv.arg("pin").toInt(), 0, 48);
    int count = constrain(srv.arg("count").toInt(), 1, 1024);
    int bri = constrain(srv.arg("bri").toInt(), 1, 100);
    if (pin != g_settings.ledPin || count != g_settings.ledCount || bri != g_settings.ledBri) {
      led::begin(pin, count, bri);  // re-init the driver with the form's values
    }
  } else if (srv.hasArg("bri")) {
    // brightness-only preview (settings page): keep the saved pin/count
    int bri = constrain(srv.arg("bri").toInt(), 1, 100);
    if (bri != g_settings.ledBri) led::begin(g_settings.ledPin, g_settings.ledCount, bri);
  }

  String m = srv.arg("m");
  if (m == "primary") led::overrideFor(LedMode::ALERT_PRIMARY, 6000);
  else if (m == "secondary") led::overrideFor(LedMode::ALERT_SECONDARY, 6000);
  else if (m == "pixels") led::overrideFor(LedMode::TEST, 8000);
  else if (m == "off") led::overrideFor(LedMode::OFF, 3000);
  else led::overrideFor(LedMode::PORTAL, 3000);
  srv.send(200, "application/json", "{\"ok\":true}");
}

void handleTest() { handleTestFor(*g_srv); }

void handleUpdCheck() {
  // Queue the check; the portal loop's ota::tick(false) runs it right after
  // this response is sent, so the browser isn't left hanging on a download.
  ota::checkNow();
  (*g_srv).send(200, "application/json; charset=utf-8", "{\"ok\":true}");
}

void handleReset() {
  cfg::factoryReset();
  (*g_srv).send(200, "text/html; charset=utf-8",
           "<!DOCTYPE html><html lang='he'><head><meta charset='utf-8'></head>"
           "<body dir='rtl' style='font-family:sans-serif;padding:30px'>"
           "<h3>ההגדרות נמחקו</h3><p>מפעיל מחדש…</p></body></html>");
  delay(700);
  ESP.restart();
}

void handleNotFound() {
  // Redirect to the same host the browser used (AP IP while joined to the
  // hotspot, STA IP if the portal is open while already on the home network).
  web.sendHeader("Location",
                 String("http://") + web.client().localIP().toString() + "/", true);
  web.send(302, "text/plain", "");
}

// ──────────────────────────────────────────────
// Shared stylesheet + helpers (served once, used by all portal pages)
// ──────────────────────────────────────────────

const char STYLE_CSS[] PROGMEM = R"CSS(*{box-sizing:border-box}
body{font-family:system-ui,"Segoe UI",Arial,sans-serif;margin:0;background:#f5f6f8;color:#1b1f24;direction:rtl}
header{background:#171a1f;color:#fff;padding:13px 16px;display:flex;justify-content:space-between;align-items:center}
header .tag{font-size:12px;background:#2f6fed;border-radius:10px;padding:2px 9px;margin-inline-start:8px}
main{max-width:760px;margin:0 auto;padding:12px}
section{background:#fff;border:1px solid #e3e6ea;border-radius:10px;padding:14px;margin-bottom:12px}
h2{font-size:16px;margin:0 0 10px}
label{display:block;font-size:13px;color:#66707b;margin:8px 0 3px}
input,select{width:100%;padding:9px;border:1px solid #ccd2d9;border-radius:6px;font-size:15px}
input[type=range]{padding:0}
button{padding:10px 14px;border:0;border-radius:6px;background:#2f6fed;color:#fff;font-size:15px;cursor:pointer}
button:disabled{opacity:.5}
.ghost{background:#e9edf2;color:#222}
a.ghost{display:inline-block;padding:10px 14px;border-radius:6px;background:#e9edf2;color:#222;font-size:15px;text-decoration:none}
.danger{background:#e63946}
.grid{display:flex;gap:8px}.grid>div{flex:1}
#list{max-height:52vh;overflow:auto;border:1px solid #e6e9ee;border-radius:8px;padding:6px;background:#fbfcfd}
details{border-bottom:1px solid #eceff3;padding:4px 2px}
summary{cursor:pointer;font-weight:700;padding:5px 2px}
.row{display:flex;gap:8px;align-items:center;padding:5px 4px}
.row input[type=checkbox]{width:18px;height:18px;flex:0 0 auto}
.row span{flex:1;font-size:15px}
.row select{width:104px;flex:0 0 auto}
.actions{display:flex;gap:8px;flex-wrap:wrap;margin-top:10px}
.msg{min-height:20px;margin-top:10px;font-size:14px;color:#0a7a32}
.err{color:#c1121f}
pre{font-size:13px;white-space:pre-wrap;background:#f7f8fa;border:1px solid #e6e9ee;border-radius:8px;padding:8px;max-height:220px;overflow:auto;direction:ltr;text-align:left}
.hint{font-size:13px;color:#66707b}
.step{display:none}
.step.open{display:block}
.cnt{font-size:13px;color:#66707b;margin-top:6px}
/* sidebar layout (settings page) */
.layout{display:flex;gap:12px;align-items:flex-start}
.side{flex:0 0 190px;background:#fff;border:1px solid #e3e6ea;border-radius:10px;padding:8px}
.side button{display:block;width:100%;text-align:right;background:none;color:#1b1f24;padding:10px;margin-bottom:4px;border-radius:6px;font-size:15px;cursor:pointer}
.side button.on{background:#2f6fed;color:#fff}
.side hr{border:0;border-top:1px solid #eceff3;margin:8px 2px}
.side .danger{background:#e63946;color:#fff;text-align:center}
.content{flex:1;min-width:0}
@media (max-width:620px){.layout{flex-direction:column}.side{flex:0 0 auto;width:100%;display:flex;gap:6px;flex-wrap:wrap}.side button{margin:0;width:auto}}
)CSS";

void handleStyleCss() {
  (*g_srv).send_P(200, "text/css; charset=utf-8", STYLE_CSS);
}

// ──────────────────────────────────────────────
// Page 3 – internal development / troubleshooting page.
// Never linked from any other page; reachable only by typing /dev.
// ──────────────────────────────────────────────

const char DEV_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="he"><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>פנימי – פיתוח</title>
<link rel="stylesheet" href="/style.css">
</head><body>
<header><b>⚙ עמוד פנימי – פיתוח ותחזוקה</b><span id="ver" class="hint"></span></header>
<main>

<section>
 <h2>סטטוס חי</h2>
 <pre id="raw">…</pre>
 <div class="hint" id="otainfo"></div>
</section>

<section>
 <h2>נורית</h2>
 <div class="grid">
  <div><label>GPIO</label><input id="pin"></div>
  <div><label>פיקסלים</label><input id="count"></div>
  <div><label>בהירות</label><input id="bri"></div>
 </div>
 <div class="actions">
  <button onclick="t('primary')">דפוס ראשי</button>
  <button onclick="t('secondary')">דפוס משני</button>
  <button onclick="t('pixels')">פיקסלים</button>
  <button onclick="t('off')">כבה</button>
  <button onclick="saveDev()">שמירה</button>
 </div>
 <div class="msg" id="dmsg"></div>
</section>

<section>
 <h2>דימוי התרעה</h2>
 <div class="actions">
  <button onclick="sim('p')">הזרקת ראשית</button>
  <button onclick="sim('s')">הזרקת משנית</button>
  <button class="ghost" onclick="sim('c')">ניקוי</button>
 </div>
</section>

<section>
 <h2>עדכוני קושחה</h2>
 <label>מרווח בדיקה (שניות, 0 = כבוי)</label>
 <input id="upd_int">
 <div class="actions">
  <button onclick="saveDev()">שמירה</button>
  <button class="ghost" onclick="updcheck()">בדיקה עכשיו</button>
 </div>
 <div class="msg" id="umsg"></div>
</section>

<section>
 <h2>לוג חי</h2>
 <label>רמת תיעוד (נשמרת במכשיר)</label>
 <select id="loglvl" onchange="saveDev()">
  <option value="0">ERROR</option>
  <option value="1">WARN</option>
  <option value="2">INFO</option>
  <option value="3">DEBUG</option>
 </select>
 <div class="actions">
  <button class="ghost" id="pauseBtn" onclick="togglePause()">השהיה</button>
  <button class="ghost" onclick="clearLog()">ניקוי</button>
  <a class="ghost" href="/logs.txt" download="alert-lamp.log">הורדה</a>
 </div>
 <pre id="logview" style="max-height:340px"></pre>
 <div class="hint" id="logstat"></div>
 <div class="msg" id="gmsg"></div>
</section>

<section>
 <h2>פעולות</h2>
 <div class="actions">
  <button class="ghost" onclick="restart()">הפעלה מחדש</button>
  <button class="danger" onclick="doReset()">איפוס מוחלט</button>
 </div>
</section>

</main>
<script>
const $=s=>document.querySelector(s);
const jget=async u=>(await fetch(u,{cache:'no-store'})).json();
function msg(el,t,err){el.textContent=t||'';el.className='msg'+(err?' err':'');}
function jurl(d){return new URLSearchParams(d);}

async function refresh(){
  try{
    const st=await jget('/status');
    $('#ver').textContent='v'+st.version;
    $('#raw').textContent=JSON.stringify(st,null,1);
    if(!($('#pin').matches(':focus')||$('#count').matches(':focus')||$('#bri').matches(':focus')||$('#upd_int').matches(':focus')||$('#loglvl').matches(':focus'))){
      $('#pin').value=st.led_pin;$('#count').value=st.led_count;$('#bri').value=st.led_bri;
      $('#upd_int').value=st.update_interval;
      if(typeof st.log_level==='number')$('#loglvl').value=st.log_level;
    }
    const o=st.ota||{};
    if(o.updating)$('#otainfo').textContent='מתקין גרסה '+o.latest+'…';
    else if(o.last_error)$('#otainfo').textContent='עדכון: שגיאה – '+o.last_error;
    else if(o.latest)$('#otainfo').textContent='עדכון: נוכחי '+o.current+' · אחרון='+o.latest+(o.latest!==o.current?' (זמין)':' (מעודכן)');
  }catch(e){}
}
async function t(m){try{await fetch('/test?m='+m+'&pin='+$('#pin').value+'&count='+$('#count').value+'&bri='+$('#bri').value);}catch(e){}}
async function sim(m){try{await fetch('/sim',{method:'POST',body:jurl({m})});}catch(e){}}
async function saveDev(){
  try{
    const r=await fetch('/savedev',{method:'POST',body:jurl({pin:$('#pin').value,count:$('#count').value,bri:$('#bri').value,upd_int:$('#upd_int').value,loglevel:$('#loglvl').value})});
    const t=r.ok?'נשמר':'השמירה נכשלה';
    msg($('#dmsg'),t,!r.ok);msg($('#umsg'),t,!r.ok);msg($('#gmsg'),t,!r.ok);
  }catch(e){msg($('#dmsg'),'שגיאה בשמירה','err');}
}

// ── live log: 1 s short-poll of /logs.json?since=<lastSeq> ──
let lastSeq=0,logPaused=false;
function logLineText(l){return '['+l.t+'ms] '+l.lv+' '+(l.tag?l.tag+': ':'')+l.msg;}
async function pollLog(){
  if(logPaused)return;
  try{
    const d=await jget('/logs.json?since='+lastSeq);
    if(typeof d.seq==='number')lastSeq=d.seq;
    const v=$('#logview');
    const atBottom=v.scrollTop+v.clientHeight>=v.scrollHeight-4;
    if(d.dropped>0){
      const dr=document.createElement('div');
      dr.textContent='… '+d.dropped+' שורות נמחקו מהמאגר …';
      v.appendChild(dr);
    }
    (d.lines||[]).forEach(l=>{
      const div=document.createElement('div');
      div.textContent=logLineText(l);
      v.appendChild(div);
    });
    while(v.childNodes.length>300)v.removeChild(v.firstChild);
    if(atBottom)v.scrollTop=v.scrollHeight;
    $('#logstat').textContent='שורות: '+v.childNodes.length+' · מספר אחרון: '+lastSeq;
  }catch(e){}
}
function togglePause(){
  logPaused=!logPaused;
  $('#pauseBtn').textContent=logPaused?'המשך':'השהיה';
  if(!logPaused)pollLog();
}
async function clearLog(){
  try{await fetch('/logclear',{method:'POST'});}catch(e){}
  $('#logview').textContent='';
  lastSeq=0;
  $('#logstat').textContent='';
}
async function updcheck(){
  msg($('#umsg'),'בודק…');
  try{
    await fetch('/updcheck',{method:'POST'});
    for(let i=0;i<30;i++){
      await new Promise(r=>setTimeout(r,1000));
      const st=await jget('/status');
      const o=st.ota||{};
      if(o.checks>0&&o.checked_ms_ago<5000){
        if(o.updating){msg($('#umsg'),'מתקין גרסה '+o.latest+'…');return;}
        if(o.last_error){msg($('#umsg'),'שגיאה: '+o.last_error,'err');return;}
        msg($('#umsg'),o.latest&&(o.latest!==o.current)?('זמין גרסה '+o.latest):('מעודכן: '+o.current));
        refresh();return;
      }
    }
    msg($('#umsg'),'הבדיקה נמשכת זמן מה','err');
  }catch(e){msg($('#umsg'),'הבדיקה לא יצאה לפועל','err');}
}
async function restart(){
  if(!confirm('להפעיל מחדש?'))return;
  try{await fetch('/restart',{method:'POST'});}catch(e){}
}
async function doReset(){
  if(!confirm('לאפס את המכשיר? כל ההגדרות יימחקו.'))return;
  try{await fetch('/reset',{method:'POST'});}catch(e){}
}
refresh();setInterval(refresh,3000);
pollLog();setInterval(pollLog,1000);
</script>
</body></html>)HTML";

void sendAsset(const char* type, const char* body) {
  (*g_srv).sendHeader("Cache-Control", "no-cache");  // never mix assets of two firmware versions
  (*g_srv).send_P(200, type, body);
}
void handleUi() { sendAsset("text/html; charset=utf-8", UI_HTML); }
void handleAppCss() { sendAsset("text/css; charset=utf-8", UI_CSS); }
void handleAppJs() { sendAsset("application/javascript; charset=utf-8", UI_JS); }

void handleDev() {
  (*g_srv).send_P(200, "text/html; charset=utf-8", DEV_HTML);
}

}  // namespace

// ──────────────────────────────────────────────
// portal
// ──────────────────────────────────────────────
// Routes answered in every mode, on whichever server is active.
static void registerRoutes(WebServer& s) {
  s.on("/", HTTP_GET, handleUi);
  s.on("/settings", HTTP_GET, handleUi);  // old bookmark
  s.on("/app.css", HTTP_GET, handleAppCss);
  s.on("/app.js", HTTP_GET, handleAppJs);
  s.on("/areas.json", HTTP_GET, handleAreas);
  s.on("/scan.json", HTTP_GET, handleScan);
  s.on("/status", HTTP_GET, handleStatus);
  s.on("/saveareas", HTTP_POST, handleSaveAreas);
  s.on("/savenet", HTTP_POST, handleSaveNet);
  s.on("/saveled", HTTP_POST, handleSaveLed);
  s.on("/reset", HTTP_POST, handleReset);
  s.on("/updcheck", HTTP_POST, handleUpdCheck);
  s.on("/test", handleTest);
  // internal page
  s.on("/dev", HTTP_GET, handleDev);
  s.on("/style.css", HTTP_GET, handleStyleCss);
  s.on("/savedev", HTTP_POST, handleSaveDev);
  s.on("/logs.json", HTTP_GET, handleLogsJson);
  s.on("/logs.txt", HTTP_GET, handleLogsTxt);
  s.on("/logclear", HTTP_POST, handleLogClear);
  s.on("/sim", HTTP_POST, handleSim);
  s.on("/restart", HTTP_POST, handleRestart);
}

namespace portal {

void begin() {
  if (runtimeOn) { runtimeWeb.stop(); runtimeOn = false; }
  g_srv = &web;  // handlers dispatch on the portal server while the AP is up
  LOGI(TAG, "starting configuration access point…");
  WiFi.mode(WIFI_AP_STA);  // STA stays available for /scan and /connect
  WiFi.softAPConfig(apIP, apIP, IPAddress(255, 255, 255, 0));
  WiFi.softAP(AP_SSID);

  dns.start(53, "*", apIP);

  static bool routesDone = false;  // may be opened several times per boot
  if (!routesDone) {
    registerRoutes(web);
    web.on("/connect", HTTP_POST, handleConnect);  // needs the AP to stay up meanwhile
    web.on("/save", HTTP_POST, handleSave);        // first setup only
    web.onNotFound(handleNotFound);                // captive-portal redirect
    routesDone = true;
  }
  web.begin();

  running = true;
  LOGI(TAG, "AP '" + String(AP_SSID) + "' up, http://192.168.4.1/");
}

void tick() {
  if (!running) return;
  g_srv = &web;  // handlers dispatch on the portal server while the AP is up
  dns.processNextRequest();
  web.handleClient();
  static uint32_t idleSince = 0;
  dropIdleClient(web, idleSince);
}

bool active() { return running; }

void beginRuntime() {
  if (runtimeOn) return;
  if (running) {
    dns.stop();
    web.stop();
    running = false;
    LOGI(TAG, "configuration portal closed");
  }

  g_srv = &runtimeWeb;  // handlers now dispatch on the running server

  static bool routesDone = false;
  if (!routesDone) {
    registerRoutes(runtimeWeb);
    routesDone = true;
  }

  runtimeWeb.begin();
  runtimeOn = true;
  LOGI(TAG_WEB, "status page: http://alertlamp.local/ (or http://" +
                    WiFi.localIP().toString() + "/)");
}

void runtimeTick() {
  if (!runtimeOn) return;
  g_srv = &runtimeWeb;  // handlers dispatch on the runtime server while running
  static uint32_t lastHandle = 0;
  if (millis() - lastHandle > 100) {
    lastHandle = millis();
    runtimeWeb.handleClient();
  }
  static uint32_t idleSince = 0;
  dropIdleClient(runtimeWeb, idleSince);
}

}  // namespace portal
