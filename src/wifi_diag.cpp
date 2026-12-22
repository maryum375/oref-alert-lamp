#include "wifi_diag.h"

#include <WiFi.h>
#include <esp_event.h>
#include <esp_wifi.h>

#include "log.h"

namespace {

const char* TAG = "wifi";

// Event kinds kept in the history.
enum : uint8_t { EV_DISC = 'd', EV_CONN = 'c', EV_BEACON = 'b', EV_AP = 'a' };

struct Event {
  uint32_t at;        // millis()
  uint8_t kind;
  uint8_t reason;     // disconnects only
  int8_t rssi;        // disconnects: RSSI the chip reported; AP changes: RSSI now
  uint8_t channel;    // associations and AP changes
  uint8_t bssid[6];
};

const int HISTORY = 20;
Event history[HISTORY];
int histNext = 0;     // ring index of the next write
int histCount = 0;
uint32_t histTotal = 0;
portMUX_TYPE histLock = portMUX_INITIALIZER_UNLOCKED;

// Counters. Written from the network event task, read from loop().
// Reason 8 (ASSOC_LEAVE) is the lamp leaving on purpose: the core disconnects
// before every reconnect attempt, so those are counted apart and kept out of
// the history, where they would bury the reason the link actually dropped.
volatile uint32_t disconnects = 0;   // reason != ASSOC_LEAVE
volatile uint32_t leaves = 0;        // reason == ASSOC_LEAVE
volatile uint32_t connects = 0;
volatile uint32_t beaconTimeouts = 0;
volatile uint32_t lastDisconnectAt = 0;   // millis(); 0 = never
volatile uint8_t lastReason = 0;

uint32_t loggedDisconnects = 0, loggedConnects = 0, loggedBeaconTimeouts = 0;
uint32_t loggedHistTotal = 0;
uint32_t apChanges = 0;
uint8_t apBssid[6] = {0};
bool haveAp = false;
int apChannel = 0;

void push(uint8_t kind, uint8_t reason, int8_t rssi, uint8_t channel, const uint8_t* bssid) {
  Event e;
  e.at = millis();
  e.kind = kind;
  e.reason = reason;
  e.rssi = rssi;
  e.channel = channel;
  if (bssid) memcpy(e.bssid, bssid, 6); else memset(e.bssid, 0, 6);
  portENTER_CRITICAL(&histLock);
  history[histNext] = e;
  histNext = (histNext + 1) % HISTORY;
  if (histCount < HISTORY) histCount++;
  histTotal++;
  portEXIT_CRITICAL(&histLock);
}

void onArduinoEvent(arduino_event_id_t event, arduino_event_info_t info) {
  if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    const wifi_event_sta_disconnected_t& d = info.wifi_sta_disconnected;
    if (d.reason == WIFI_REASON_ASSOC_LEAVE) {
      leaves = leaves + 1;
      return;
    }
    lastReason = d.reason;
    uint32_t now = millis();
    lastDisconnectAt = now ? now : 1;
    disconnects = disconnects + 1;
    push(EV_DISC, d.reason, d.rssi, 0, d.bssid);
  } else if (event == ARDUINO_EVENT_WIFI_STA_CONNECTED) {
    const wifi_event_sta_connected_t& c = info.wifi_sta_connected;
    connects = connects + 1;
    push(EV_CONN, 0, 0, c.channel, c.bssid);
  }
}

void onBeaconTimeout(void*, esp_event_base_t, int32_t, void*) {
  beaconTimeouts = beaconTimeouts + 1;
  push(EV_BEACON, 0, 0, 0, nullptr);
}

String macStr(const uint8_t* m) {
  char b[18];
  snprintf(b, sizeof b, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
  return String(b);
}

const char* reasonName(uint8_t r) {
  return r ? WiFi.disconnectReasonName((wifi_err_reason_t)r) : "";
}

const char* kindName(uint8_t k) {
  switch (k) {
    case EV_DISC: return "disconnect";
    case EV_CONN: return "associated";
    case EV_BEACON: return "beacon_timeout";
    case EV_AP: return "ap_change";
    default: return "?";
  }
}

String describe(const Event& e) {
  String s = kindName(e.kind);
  if (e.kind == EV_DISC) s += " reason " + String(e.reason) + " (" + reasonName(e.reason) + ") rssi " + String(e.rssi);
  if (e.kind == EV_CONN || e.kind == EV_AP) s += " ch " + String(e.channel);
  if (e.kind == EV_AP) s += " rssi " + String(e.rssi);
  if (e.kind != EV_BEACON) s += " ap " + macStr(e.bssid);
  return s;
}

}  // namespace

namespace wifidiag {

void begin() {
  WiFi.onEvent(onArduinoEvent);
  esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_BEACON_TIMEOUT, onBeaconTimeout, nullptr);
}

void tick() {
  // Access point / channel changes are seen here, on the main task.
  if (WiFi.status() == WL_CONNECTED) {
    uint8_t* b = WiFi.BSSID();
    int ch = WiFi.channel();
    if (b && (!haveAp || memcmp(b, apBssid, 6) != 0 || ch != apChannel)) {
      if (haveAp) {
        apChanges++;
        push(EV_AP, 0, (int8_t)WiFi.RSSI(), (uint8_t)ch, b);
      }
      memcpy(apBssid, b, 6);
      apChannel = ch;
      haveAp = true;
      LOGI(TAG, "access point " + macStr(apBssid) + " channel " + String(ch) + " rssi " +
                    String(WiFi.RSSI()));
    }
  }

  // Log every history entry added since the last call, oldest first.
  Event fresh[HISTORY];
  int n = 0;
  portENTER_CRITICAL(&histLock);
  uint32_t total = histTotal;
  uint32_t missed = total - loggedHistTotal;
  if (missed > (uint32_t)histCount) missed = histCount;
  for (uint32_t i = 0; i < missed; i++)
    fresh[n++] = history[(histNext - (int)missed + (int)i + HISTORY) % HISTORY];
  portEXIT_CRITICAL(&histLock);
  if (total - loggedHistTotal > (uint32_t)n)
    LOGW(TAG, String(total - loggedHistTotal - n) + " events overflowed the history");
  loggedHistTotal = total;
  for (int i = 0; i < n; i++) {
    if (fresh[i].kind == EV_DISC || fresh[i].kind == EV_BEACON) LOGW(TAG, describe(fresh[i]));
    else LOGI(TAG, describe(fresh[i]));
  }
}

void fill(JsonObject out) {
  out["bssid"] = haveAp ? macStr(apBssid) : String("");
  out["channel"] = apChannel;
  out["ap_changes"] = apChanges;
  out["disconnects"] = (uint32_t)disconnects;
  out["leaves"] = (uint32_t)leaves;
  out["connects"] = (uint32_t)connects;
  out["beacon_timeouts"] = (uint32_t)beaconTimeouts;
  uint8_t r = lastReason;
  out["last_reason"] = r;
  out["last_reason_name"] = reasonName(r);
  uint32_t at = lastDisconnectAt;
  out["last_disconnect_ms_ago"] = at ? (uint32_t)(millis() - at) : 0;

  Event copy[HISTORY];
  int n;
  portENTER_CRITICAL(&histLock);
  n = histCount;
  for (int i = 0; i < n; i++) copy[i] = history[(histNext - n + i + HISTORY) % HISTORY];
  portEXIT_CRITICAL(&histLock);
  uint32_t now = millis();
  JsonArray ev = out["events"].to<JsonArray>();  // oldest first
  for (int i = 0; i < n; i++) {
    JsonObject e = ev.add<JsonObject>();
    e["ago_ms"] = (uint32_t)(now - copy[i].at);
    e["kind"] = kindName(copy[i].kind);
    if (copy[i].kind == EV_DISC) {
      e["reason"] = copy[i].reason;
      e["reason_name"] = reasonName(copy[i].reason);
    }
    if (copy[i].kind == EV_DISC || copy[i].kind == EV_AP) e["rssi"] = copy[i].rssi;
    if (copy[i].kind == EV_CONN || copy[i].kind == EV_AP) e["channel"] = copy[i].channel;
    if (copy[i].kind != EV_BEACON) e["bssid"] = macStr(copy[i].bssid);
  }
}

}  // namespace wifidiag
