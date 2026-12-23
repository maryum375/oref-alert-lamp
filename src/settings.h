#pragma once

#include <Arduino.h>
#include <vector>

// ──────────────────────────────────────────────
// Device configuration, persisted in NVS.
// ──────────────────────────────────────────────
struct Settings {
  String ssid;
  String pass;

  // Hebrew area labels, byte-identical to alerts.json -> data[]
  std::vector<String> primary;    // main areas   → urgent pattern
  std::vector<String> secondary;  // extra areas  → calmer pattern

  // Whole regions (district names from areas_data), and single areas switched
  // off inside a selected region. An explicit area choice beats its region.
  std::vector<String> regionP;
  std::vector<String> regionS;
  std::vector<String> excluded;

  int ledPin   = 8;     // GPIO8 = onboard addressable RGB on ESP32-C6-DevKitC-1
  int ledCount = 1;
  int ledBri   = 40;    // percent, clamped by a power budget for long strips

  int updateIntervalSec = 1800;  // GitHub release check interval (s); 0 = never. Set on /dev

  // Log capture filter for the /dev page ring buffer (serial always gets
  // everything): 0 = ERROR, 1 = WARN, 2 = INFO (default), 3 = DEBUG.
  int logLevel = 2;

  // Wi-Fi modem sleep (the core default, much lower idle draw). /dev can turn it
  // off to test whether it causes lost packets; on keeps battery use possible.
  bool wifiSleep = true;

  bool hasWifi() const { return ssid.length() > 0; }
  bool hasAreas() const {
    return !primary.empty() || !secondary.empty() || !regionP.empty() || !regionS.empty();
  }
  bool isComplete() const { return hasWifi() && hasAreas(); }

  // 'p' primary, 's' secondary, 0 = not selected. Nationwide labels always
  // match, whatever is selected or excluded.
  char levelOf(const String& area) const;
};

extern Settings g_settings;

namespace cfg {
void load();            // read everything from NVS
bool save();            // write everything to NVS; false = something did not fit / failed
void clearWifi();       // forget WiFi credentials only
void factoryReset();    // wipe the whole namespace
char nationwideLevel(const String& area);  // 'p' / 's', 0 = an ordinary area
String dump();          // one-line summary for the serial log (never prints the password)
}  // namespace cfg
