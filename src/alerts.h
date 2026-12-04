#pragma once

#include <Arduino.h>

#include "led.h"

// ──────────────────────────────────────────────
// Pikud HaOref (Home Front Command) alert poller.
// Endpoint: https://www.oref.org.il/WarningMessages/alert/alerts.json
// (unofficial, geo-restricted to Israeli IPs, requires Referer +
//  X-Requested-With headers, answers with a UTF-8 BOM and possibly an
//  empty body / "{}" / "[]" when everything is calm.)
// ──────────────────────────────────────────────
namespace alerts {

void begin();
void tick();   // call every loop() while WiFi is connected

// Test hooks: push a synthetic payload through the real parsing/matching path.
void simulatePrimary();
void simulateSecondary();
void clearSimulation();
bool simulating();

bool primaryActive();    // a configured main area is under alert
bool secondaryActive();  // a configured secondary area is under alert
bool preWarningActive(); // cat 14 – "alerts expected shortly"

// Fresh, valid data from Pikud HaOref within the last 25 s.
bool dataOk();

// What the lamp should show in normal operation: an alert wins, then
// missing data (steady orange), else off.
LedMode lampMode();

String status();  // diagnostics as JSON (used by the portal /status route)

}  // namespace alerts
