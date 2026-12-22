#include "wifi_diag.h"

#include <WiFi.h>
#include <esp_event.h>
#include <esp_wifi.h>

#include "log.h"

namespace {

const char* TAG = "wifi";

// Written from the network event task, read from loop(): plain 32-bit stores
// are atomic on this chip, and the handlers only count.
volatile uint32_t disconnects = 0;
volatile uint32_t connects = 0;
volatile uint32_t beaconTimeouts = 0;
volatile uint32_t lastDisconnectAt = 0;   // millis(); 0 = never
volatile uint8_t lastReason = 0;

uint32_t loggedDisconnects = 0;
uint32_t loggedConnects = 0;
uint32_t loggedBeaconTimeouts = 0;
uint32_t apChanges = 0;
String apBssid;
int apChannel = 0;

void onArduinoEvent(arduino_event_id_t event, arduino_event_info_t info) {
  if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    lastReason = info.wifi_sta_disconnected.reason;
    uint32_t now = millis();
    lastDisconnectAt = now ? now : 1;
    disconnects = disconnects + 1;
  } else if (event == ARDUINO_EVENT_WIFI_STA_CONNECTED) {
    connects = connects + 1;
  }
}

void onBeaconTimeout(void*, esp_event_base_t, int32_t, void*) {
  beaconTimeouts = beaconTimeouts + 1;
}

String reasonText(uint8_t r) {
  return String(r) + " (" + WiFi.disconnectReasonName((wifi_err_reason_t)r) + ")";
}

}  // namespace

namespace wifidiag {

void begin() {
  WiFi.onEvent(onArduinoEvent);
  esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_BEACON_TIMEOUT, onBeaconTimeout, nullptr);
}

void tick() {
  uint32_t d = disconnects, c = connects, b = beaconTimeouts;
  if (d != loggedDisconnects) {
    LOGW(TAG, "disconnected x" + String(d - loggedDisconnects) + ", last reason " +
                  reasonText(lastReason) + " (total " + String(d) + ")");
    loggedDisconnects = d;
  }
  if (b != loggedBeaconTimeouts) {
    LOGW(TAG, "beacon timeout x" + String(b - loggedBeaconTimeouts) + " (total " + String(b) + ")");
    loggedBeaconTimeouts = b;
  }
  if (c != loggedConnects) {
    LOGI(TAG, "associated x" + String(c - loggedConnects) + " (total " + String(c) + ")");
    loggedConnects = c;
  }
  if (WiFi.status() == WL_CONNECTED) {
    String bssid = WiFi.BSSIDstr();
    int ch = WiFi.channel();
    if (bssid != apBssid || ch != apChannel) {
      if (apBssid.length()) apChanges++;
      LOGI(TAG, "access point " + bssid + " channel " + String(ch) + " rssi " +
                    String(WiFi.RSSI()) + (apBssid.length() ? " (was " + apBssid + " ch " +
                    String(apChannel) + ")" : ""));
      apBssid = bssid;
      apChannel = ch;
    }
  }
}

void fill(JsonObject out) {
  out["bssid"] = apBssid;
  out["channel"] = apChannel;
  out["ap_changes"] = apChanges;
  out["disconnects"] = (uint32_t)disconnects;
  out["connects"] = (uint32_t)connects;
  out["beacon_timeouts"] = (uint32_t)beaconTimeouts;
  uint8_t r = lastReason;
  out["last_reason"] = r;
  out["last_reason_name"] = r ? WiFi.disconnectReasonName((wifi_err_reason_t)r) : "";
  uint32_t at = lastDisconnectAt;
  out["last_disconnect_ms_ago"] = at ? (uint32_t)(millis() - at) : 0;
}

}  // namespace wifidiag
