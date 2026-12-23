#include "alerts.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include "areas_data.h"
#include "log.h"
#include "settings.h"

namespace {

const char* ALERTS_URL = "https://www.oref.org.il/warningMessages/alert/Alerts.json";
const char* REFERER    = "https://www.oref.org.il/";

const char* TAG = "alerts";
const char* TAG_SIM = "sim";

const uint32_t POLL_MS = 3000;     // oref's own app samples every 2 s
const uint32_t HTTP_TIMEOUT_MS = 3500;
const uint32_t HOLD_MS = 10000;    // keep the lamp lit this long after the last hit,
                                   // so one empty/failed poll cannot flicker it off

uint32_t lastPollAt = 0;
const uint32_t SIM_MS = 12000;
bool simActive = false;            // real polling is paused while a simulation runs
uint32_t simStartedAt = 0;         // elapsed-time based: survives millis() wrap
String lastPrimaryArea;            // last configured area that actually matched
String lastSecondaryArea;
uint32_t lastPrimaryAt = 0;
uint32_t lastSecondaryAt = 0;
bool havePrimary = false;
bool haveSecondary = false;
bool preWarning = false;

// diagnostics
uint32_t pollCount = 0;
uint32_t failCount = 0;
int lastCode = 0;
uint32_t lastLatency = 0;
uint32_t lastPayloadBytes = 0;
uint32_t lastSuccessAt = 0;
bool everOk = false;               // at least one valid answer since boot
const uint32_t DATA_STALE_MS = 25000;  // older than this = "no data" (a simulation pauses 12 s)
bool lastParseOk = true;

bool stillHolding(bool have, uint32_t at, uint32_t now) {
  if (!have) return false;
  return (uint32_t)(now - at) < HOLD_MS;
}

int readCat(JsonObject alert) {
  JsonVariant cv = alert["cat"];
  if (cv.is<int>() || cv.is<float>()) return cv.as<int>();
  if (cv.is<const char*>()) return String(cv.as<const char*>()).toInt();
  return -1;
}

void processAlert(JsonObject alert, bool& p, bool& s, bool& pre);
void processPayload(String payload);

// One TLS connection, kept open between polls (oref answers keep-alive).
// A new handshake every 3 s cost ~350 ms of radio time per poll.
WiFiClientSecure tlsClient;
HTTPClient http;
bool httpReady = false;
uint32_t tlsConnects = 0;   // new connections opened (the rest of the polls reused one)

// GET once. `reused` = the request went out on a connection that was already open.
int request(bool& reused) {
  if (!httpReady) {
    tlsClient.setInsecure();  // TODO: pin the oref root CA instead of skipping verification
    tlsClient.setHandshakeTimeout(10);  // the default is 120 s
    http.setReuse(true);
    http.setUserAgent(
        "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
        "(KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36");
    http.setTimeout(HTTP_TIMEOUT_MS);
    // oref has changed the path casing before and answers 302 for the old one.
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    httpReady = true;
  }
  reused = tlsClient.connected();
  if (!reused) tlsConnects++;
  String url = String(ALERTS_URL) + "?t=" + String(millis());  // cache buster
  http.begin(tlsClient, url);
  http.addHeader("Referer", REFERER);
  http.addHeader("X-Requested-With", "XMLHttpRequest");
  http.addHeader("Accept", "application/json, text/plain, */*");
  http.addHeader("Cache-Control", "no-cache");
  return http.GET();
}

void poll() {
  pollCount++;

  uint32_t t0 = millis();
  bool reused = false;
  int code = request(reused);
  if (code < 0 && reused) {
    // The server or the network may have dropped the idle connection without
    // our side noticing. That is not a failed poll yet: retry on a new one.
    http.end();
    tlsClient.stop();
    LOGD(TAG, "kept-open connection failed (" + http.errorToString(code) + "), reconnecting");
    code = request(reused);
  }
  lastCode = code;
  lastLatency = millis() - t0;

  if (code != HTTP_CODE_OK) {
    failCount++;
    LOGW(TAG, "poll failed: HTTP " + String(code) + " (" + http.errorToString(code) +
              ") after " + String(lastLatency) + " ms, keeping previous state");
    http.end();
    tlsClient.stop();  // start the next poll on a fresh connection
    return;  // keep previous state
  }

  String payload = http.getString();
  http.end();  // keeps the connection open unless the server asked to close it

  lastPayloadBytes = payload.length();
  lastParseOk = false;
  processPayload(payload);
  if (lastParseOk) { lastSuccessAt = millis(); everOk = true; }
  LOGD(TAG, "poll ok: " + String(lastPayloadBytes) + " bytes in " + String(lastLatency) +
                " ms");
}

void processAlert(JsonObject alert, bool& p, bool& s, bool& pre) {
  int cat = readCat(alert);
  // `cat` here is the matrix_id of oref's alertCategories.json, NOT the history id.
  if (cat >= 100) return;              // 101+ = drills
  bool isPre = false;
  if (cat == 10) {                     // shared by "event ended" and "alerts expected"
    String title = alert["title"].as<String>();
    if (title.indexOf("הסתיים") >= 0 || title.indexOf("ניתן לצאת") >= 0) return;
    isPre = true;                      // unrecognised updates warn rather than stay dark
  }

  JsonArray data = alert["data"].as<JsonArray>();
  if (data.isNull()) return;

  for (JsonVariant v : data) {
    String area = v.as<String>();
    area.trim();
    if (!area.length()) continue;

    char lv = g_settings.levelOf(area);
    if (lv == 'p') {
      if (isPre) pre = true; else p = true;
      lastPrimaryArea = area;
    } else if (lv == 's') {
      if (isPre) pre = true; else s = true;
      lastSecondaryArea = area;
    }
  }
}

// Shared by the real poller and the serial test hooks: everything from the
// raw body to the alert state, so tests exercise the identical code path.
void processPayload(String payload) {
  // Strip the UTF-8 BOM oref prepends, plus surrounding whitespace.
  payload.replace(String("\xEF\xBB\xBF"), "");
  payload.trim();

  bool p = false, s = false, pre = false;

  if (payload.length() == 0 || payload == "{}" || payload == "[]") {
    lastParseOk = true;  // calm
  } else {
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, payload);
    if (err) {
      lastParseOk = false;
      failCount++;
      // keep the previous state: a malformed body must not clear a real alert
      LOGE(TAG, String("payload is not valid JSON (") + err.c_str() +
                    ") – keeping previous state");
      return;
    }
    lastParseOk = true;

    // oref normally sends an array; special messages arrive as a single object.
    if (doc.is<JsonArray>()) {
      for (JsonObject alert : doc.as<JsonArray>()) {
        if (!alert.isNull()) processAlert(alert, p, s, pre);
      }
    } else if (doc.is<JsonObject>()) {
      processAlert(doc.as<JsonObject>(), p, s, pre);
    }
  }

  bool wasP = alerts::primaryActive(), wasS = alerts::secondaryActive(),
       wasPre = alerts::preWarningActive();

  uint32_t now = millis();
  if (p) { havePrimary = true; lastPrimaryAt = now; }
  if (s) { haveSecondary = true; lastSecondaryAt = now; }
  preWarning = pre;

  // one line per state transition (not per poll)
  if (!wasP && alerts::primaryActive())
    LOGI(TAG, "PRIMARY alert matched: '" + lastPrimaryArea + "'");
  else if (wasP && !alerts::primaryActive())
    LOGI(TAG, "PRIMARY alert cleared");
  if (!wasS && alerts::secondaryActive())
    LOGI(TAG, "SECONDARY alert matched: '" + lastSecondaryArea + "'");
  else if (wasS && !alerts::secondaryActive())
    LOGI(TAG, "SECONDARY alert cleared");
  if (!wasPre && alerts::preWarningActive()) LOGI(TAG, "pre-warning started");
  else if (wasPre && !alerts::preWarningActive()) LOGI(TAG, "pre-warning cleared");
}

}  // namespace

namespace alerts {

void begin() {
  lastPollAt = millis() - POLL_MS;  // poll immediately on start
}

void tick() {
  if (simulating()) return;  // a test payload is in charge right now
  if (WiFi.status() != WL_CONNECTED) return;
  if (!g_settings.hasAreas()) return;

  uint32_t now = millis();
  // Drop expired holds so they cannot reappear when millis() wraps (49.7 days).
  if (!stillHolding(havePrimary, lastPrimaryAt, now)) havePrimary = false;
  if (!stillHolding(haveSecondary, lastSecondaryAt, now)) haveSecondary = false;
  if ((uint32_t)(now - lastPollAt) < POLL_MS) return;
  lastPollAt = now;
  poll();
}

bool primaryActive() {
  return stillHolding(havePrimary, lastPrimaryAt, millis());
}

bool secondaryActive() {
  return stillHolding(haveSecondary, lastSecondaryAt, millis());
}

bool preWarningActive() { return preWarning; }

// ── serial test hooks ────────────────────────
bool simulating() {
  if (simActive && (uint32_t)(millis() - simStartedAt) >= SIM_MS) simActive = false;
  return simActive;
}

// first area that really resolves to the level, so regions are exercised too
static String sampleArea(char level) {
  const std::vector<String>& own = level == 'p' ? g_settings.primary : g_settings.secondary;
  for (const String& a : own) if (!cfg::nationwideLevel(a)) return a;
  for (int i = 0; i < AREAS_COUNT; i++) {
    String a = AREAS[i].label;
    if (cfg::nationwideLevel(a)) continue;  // would always match and prove nothing
    if (a.indexOf('"') < 0 && g_settings.levelOf(a) == level) return a;
  }
  return "";
}

void simulatePrimary() {
  String area = sampleArea('p');
  if (!area.length()) {
    LOGW(TAG_SIM, "no PRIMARY area configured – nothing to match");
    return;
  }
  simActive = true; simStartedAt = millis();
  LOGI(TAG_SIM, "injecting primary alert for '" + area + "'");
  processPayload("[{\"id\":\"sim\",\"cat\":\"1\",\"title\":\"TEST\",\"data\":[\"" + area +
                 "\"],\"desc\":\"\"}]");
}

void simulateSecondary() {
  String area = sampleArea('s');
  if (!area.length()) {
    LOGW(TAG_SIM, "no SECONDARY area configured – nothing to match");
    return;
  }
  simActive = true; simStartedAt = millis();
  LOGI(TAG_SIM, "injecting secondary alert for '" + area + "'");
  processPayload("[{\"id\":\"sim\",\"cat\":\"1\",\"title\":\"TEST\",\"data\":[\"" + area +
                 "\"],\"desc\":\"\"}]");
}

void clearSimulation() {
  simActive = false;
  havePrimary = false;
  haveSecondary = false;
  preWarning = false;
  lastPrimaryArea = "";
  lastSecondaryArea = "";
  LOGI(TAG_SIM, "cleared");
}

bool dataOk() { return everOk && (uint32_t)(millis() - lastSuccessAt) < DATA_STALE_MS; }

LedMode lampMode() {
  if (primaryActive()) return LedMode::ALERT_PRIMARY;
  if (secondaryActive() || preWarningActive()) return LedMode::ALERT_SECONDARY;
  if (!dataOk()) return LedMode::NO_DATA;  // includes: no areas selected, so nothing is polled
  return LedMode::OFF;
}

String status() {
  JsonDocument doc;
  doc["polls"] = pollCount;
  doc["fails"] = failCount;
  doc["http"] = lastCode;
  doc["latency_ms"] = lastLatency;
  doc["payload_bytes"] = lastPayloadBytes;
  doc["tls_connects"] = tlsConnects;
  doc["parse_ok"] = lastParseOk;
  doc["last_success_ms_ago"] = lastSuccessAt ? (millis() - lastSuccessAt) : 0;
  doc["ever_ok"] = everOk;
  doc["data_ok"] = dataOk();
  doc["primary"] = primaryActive();
  doc["secondary"] = secondaryActive();
  doc["prewarning"] = preWarningActive();
  doc["sim"] = simulating();
  doc["primary_area"] = lastPrimaryArea;
  doc["secondary_area"] = lastSecondaryArea;
  String out;
  serializeJson(doc, out);
  return out;
}

}  // namespace alerts
