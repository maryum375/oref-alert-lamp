#pragma once

#include <Arduino.h>

// ──────────────────────────────────────────────
// Captive-portal configuration interface.
// Runs as AP (+STA so the area list / WiFi scan / connect test still work).
//
// Pages: one UI (web_ui.h) with status, areas and settings tabs plus first setup,
// served in portal AND normal mode; /dev is an internal page, never linked.
// Route table: registerRoutes() in portal.cpp. Portal only: /connect, /save.
// ──────────────────────────────────────────────
namespace portal {

void begin();
void tick();
bool active();

// The same UI, available while the lamp is running on WiFi:
//   http://alertlamp.local  (mDNS) or http://<ip>/
void beginRuntime();
void runtimeTick();

}  // namespace portal
